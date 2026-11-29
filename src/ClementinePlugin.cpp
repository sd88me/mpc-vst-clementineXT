// Clementine-XT 2: the MPC plugin front end (framework/mpc_plugin.h) around the unchanged 1.x engine (src/engine.c and friends, compiled
// as C++ through the one-line wrappers src/c_*.cpp; the engine's own mpc_engine_t API is driven directly).
//
// Parameters: 387, generated in params.lock order (tools/gen_sdk_params.py), so every index of the released 0.9.7 build is the same
// (the 261 engine parameters, then the 73 popup flags of the 1.x wrapper as inert slots). The SDK additions come last: the pick-list
// opener, a 1:1 sound Q-Link, the favourite and naming-keyboard controls, and RANDOM.
//
// Threads. The audio thread renders (engine lock) and applies plain value changes; it never reads a file. The worker thread (every ~5 ms)
// does everything that touches files or many values: bank changes (the engine reads the .syx / ROM), favourites (favourites.dat), the
// naming keyboard, RANDOM, reading the engine's values back after a sound changes, and the host display calls.
//
// State. A project saves every parameter by id plus, as extra state, the engine's own state text "P<program> <512 hex digits>" (the
// whole sound). The 1.x build saved only that text as its chunk: effSetChunk is wrapped below so such a project still loads.
#include "mpc_plugin.h"
#include "params_gen.h"
#include "engine.h"
#include "patch.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <random>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

// A beta installs next to the release with its own identity: ./build-sdk.sh beta.
#ifndef CLEM_NAME
#define CLEM_NAME "Clementine-XT"
#endif
#ifndef CLEM_UID
#define CLEM_UID 'C', 'l', 'm', 'T'
#endif
#define CLEM_FOURCC(...) MPC_FOURCC(__VA_ARGS__)   // expands CLEM_UID before MPC_FOURCC counts its arguments
const uint32_t kUid = CLEM_FOURCC(CLEM_UID);

mpc::PluginInfo makeInfo()
{
    mpc::PluginInfo i;
    i.name = CLEM_NAME;
    i.vendor = "sd88me";
    i.uniqueId = kUid;
    i.version = 2000;
    i.isInstrument = true;
    i.numInputs = 0;
    i.numOutputs = 2;
    return i;
}

long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// A tiny lock between the audio thread (render, value writes), the worker (files, read-back) and the host's UI thread (text, state).
struct EngineLock
{
    std::atomic_flag f = ATOMIC_FLAG_INIT;
    bool tryLock() { return !f.test_and_set(std::memory_order_acquire); }
    void lock() { while (f.test_and_set(std::memory_order_acquire)) std::this_thread::yield(); }
    void unlock() { f.clear(std::memory_order_release); }
};

enum Role
{
    RValue,        // a sound parameter of the engine: written as its key and a number
    RProgram,      // the sound number 0..255 (automatable; absolute)
    RBank,         // the bank stepper (reads a file: worker)
    RVerb,         // an engine verb on a momentary (patch_slot_N, patch_page_*): audio thread
    RBankSlot,     // bank_slot_N: reads a file (worker)
    RStep,         // program_prev/next, bank_prev/next
    RText,         // a read-out: its text is the engine's, its value a counter
    RReserved,     // a 1.x popup flag: inert
    RUiOpen, RSoundQ,
    RFavSave, RFavDelete, RFavText, RFavName,
    RKbOpen, RKbKey, RRand,
    RGraph         // a column of an envelope picture: computed here, a host write is overwritten at the next block
};

constexpr int kFavSlots = 64;
constexpr int kNameMax = kFavNameMax;   // generated (16): the engine's patch name
static_assert(kFavNameMax == PATCH_NAME_LEN, "favourite names are the engine's patch names");
constexpr int kPresetNames = 12;   // the built-in bank has 12 sounds (src/presets.h PRESET_COUNT)

} // namespace

class ClementinePlugin : public mpc::Plugin
{
public:
    ClementinePlugin() : mpc::Plugin(makeInfo())
    {
        const auto& t = paramSpecs();
        const int n = (int)t.size();
        role_.assign((size_t)n, RValue);
        cur_ = new std::atomic<int>[(size_t)n];
        hostAt_ = new std::atomic<long long>[(size_t)n];
        dirty_ = new std::atomic<bool>[(size_t)n];
        req_ = new std::atomic<int>[(size_t)n];
        drop_ = new std::atomic<bool>[(size_t)n];
        tile_.assign((size_t)n, false);
        lastFire_.assign((size_t)n, 0);
        textCache_.assign((size_t)n, std::string());
        textLive_.assign((size_t)n, false);
        for (int i = 0; i < n; ++i)
        {
            const ParamSpec& s = t[(size_t)i];
            mpc::Param p = s.kind == ParamSpec::Choice ? mpc::choiceParam(s.key, s.name, s.choices, s.def)
                                                        : mpc::intParam(s.key, s.name, s.min, s.max, s.def);
            if (s.flags & kNoAuto) p.automatable = false;
            addParam(p);
            keyIdx_[s.key] = i;
            cur_[i].store(s.def);
            hostAt_[i].store(0);
            dirty_[i].store(false);
            req_[i].store(s.def);
            drop_[i].store(false);
        }
        classify();
        findGraphParams();
        graphNote_ = new std::atomic<bool>[4 * kGraphCols];
        for (int i = 0; i < 4 * kGraphCols; ++i) graphNote_[i].store(false);

        // Programs = the MPC's PRESET menu: 0 is "the current sound" (picking it does nothing), 1..64 are favourite slots.
        addProgram("Current sound", {});
        for (int i = 0; i < kFavSlots; ++i) addProgram("--", {});

        folder_ = mpc::detail::computePluginFolder();
        favPath_ = folder_ + "/favourites.dat";
        loadFavourites();

        E_ = mpc_engine();
        inst_ = E_->create(folder_.c_str());   // <folder>/ROMS holds the user's ROM and sound banks; the engine creates it when missing
        if (inst_) { nbanks_ = std::max(1, engInt("nbanks", 1)); syncFromEngine(false); }
        requestResync();   // the first worker pass reads everything back, including the tiles
        worker_ = std::thread(&ClementinePlugin::workerMain, this);
    }

    ~ClementinePlugin() override
    {
        quit_.store(true);
        if (worker_.joinable()) worker_.join();
        if (inst_) E_->destroy(inst_);
        delete[] cur_;
        delete[] hostAt_;
        delete[] dirty_;
        delete[] req_;
        delete[] drop_;
        delete[] graphNote_;
    }

    void prepare(double, int) override {}

    // Audio thread, after a state load, a program pick and on resume.
    void reset() override
    {
        if (!inst_) return;
        const int prog = currentProgram();
        if (prog != lastProgram_)
        {
            lastProgram_ = prog;
            if (prog > 0 && nowMs() >= ignoreProgUntil_.load()) loadFavourite(prog - 1);
        }
        if (stateReady_.exchange(false))
        {
            std::string st;
            { std::lock_guard<std::mutex> g(stateMx_); st = pendingState_; }
            if (!st.empty())
            {
                lock_.lock();
                E_->set_param(inst_, "state", st.c_str());
                if (pushStored_.exchange(false))
                {   // a project saved by this build: the parameter values it stored are the sound (the state text can lag a block behind a
                    // value that was set just before the save), so they go on top: the sound number first (it loads the bank's sound), then every value
                    engSet("program", getInt(iProgram_));
                    for (int i = 0; i < numParams(); ++i) if (role_[(size_t)i] == RValue) engSet(paramSpecs()[(size_t)i].key, getInt(i));
                }
                syncFromEngineLocked(false);   // the stored values follow the engine in this block, not a worker pass later
                lock_.unlock();
                publishGraphs();
                for (int i = 0; i < numParams(); ++i) dirty_[i].store(false);   // the loaded values are the sound: nothing to write
                soundReq_.store(-1);   // and a sound asked for just before the load must not replace it
                { std::lock_guard<std::mutex> g(jobMx_); jobs_.clear(); }   // nor a bank change
                requestResync();
            }
        }
    }

    void parameterChanged(int index, float plain) override
    {
        if (loading_.load() || !inst_) return;
        const Role r = role_[(size_t)index];
        const int v = (int)std::lround(plain);
        switch (r)
        {
            case RGraph: case RReserved: case RUiOpen: case RText: case RFavText: case RFavName: case RKbOpen: return;
            case RValue:
                if (v == cur_[index].load()) return;   // the host echoing a value the engine already has
                req_[index].store(v);
                break;
            case RProgram:
                hostAt_[index].store(nowMs(), std::memory_order_relaxed);
                soundReq_.store(v);   // the request is captured here: a read-back must not be able to change what the host asked for
                store(iSoundQ_, (float)(v & 127));   // and the Program Q-Link follows at once, so the two never disagree about what was asked
                return;
            case RBank:
                if (v == cur_[index].load()) return;
                pushJob({JBank, v, -1});
                hostAt_[index].store(nowMs());
                return;
            case RSoundQ:
                hostAt_[index].store(nowMs(), std::memory_order_relaxed);
                {
                    const int req = (cur_[iProgram_].load() >> 7) * 128 + v;   // one tick, one sound, in the half (A or B) the bank is on
                    soundReq_.store(req);
                    store(iProgram_, (float)req);   // Sound follows at once
                }
                return;
            default:   // momentary verbs: act on the rising edge, once per tap (a tap on a lit toggle arrives twice, ~130 ms apart)
            {
                if (plain < 0.5f) return;
                hostAt_[index].store(nowMs());   // (syncTiles leaves a tile the host just touched alone)
                if (!tile_[(size_t)index]) drop_[index].store(true);   // the button falls back to 0 at the audio thread's next block
                const long long now = nowMs();
                if (now - lastFire_[(size_t)index] < 250) return;   // the second report of one tap
                lastFire_[(size_t)index] = now;
                switch (r)
                {
                    case RBankSlot: pushJob({JBankSlot, keyNumber(index), index}); break;
                    case RFavSave: pushJob({JFavSave, 0, index}); break;
                    case RFavDelete: pushJob({JFavDelete, 0, index}); break;
                    case RRand: pushJob({JRand, 0, index}); break;
                    case RKbKey: pushJob({JKey, index - kbFirst_, index}); break;
                    case RStep: case RVerb: break;   // audio thread (below)
                    default: break;
                }
                if (r == RBankSlot || r == RFavSave || r == RFavDelete || r == RRand || r == RKbKey)
                    return;   // a job (the audio thread: keyboard and favourites; the worker: files)
                break;
            }
        }
        hostAt_[index].store(nowMs(), std::memory_order_relaxed);
        dirty_[index].store(true, std::memory_order_release);
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (!inst_) return false;
        const Role r = role_[(size_t)index];
        (void)plain;
        if (r == RFavName) { std::lock_guard<std::mutex> g(favMx_); out = kbName_ + "_"; return true; }
        if (r == RFavText)
        {
            int n = 0;
            { std::lock_guard<std::mutex> g(favMx_); for (const Fav& f : favs_) n += f.used ? 1 : 0; }
            out = std::to_string(n) + " / " + std::to_string(kFavSlots) + " SAVED";
            return true;
        }
        if (r == RText || (paramSpecs()[(size_t)index].flags & kText)) { out = engineText(index); return true; }
        return false;
    }

    void saveExtraState(std::vector<uint8_t>& out) override
    {
        if (!inst_) return;
        char buf[2048];
        lock_.lock();
        const int n = E_->get_param(inst_, "state", buf, sizeof buf);
        lock_.unlock();
        if (n > 0 && n < (int)sizeof buf) out.assign(buf, buf + n);
    }

    void loadExtraState(const uint8_t* data, size_t size) override
    {
        setPendingState(std::string(reinterpret_cast<const char*>(data), strnlen(reinterpret_cast<const char*>(data), size)));
    }

    // A project saved by the released 1.x build: its chunk is the engine's state text, NUL-terminated. Called from the wrapped effSetChunk.
    bool loadLegacy(const char* data, size_t size)
    {
        if (!data || size < 4 || data[0] != 'P') return false;
        setPendingState(std::string(data, strnlen(data, size)));
        stateLoadPending_.store(true);   // (the framework's own flag: reset() runs at the next block)
        return true;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        if (!inst_)
        {
            std::fill(outL, outL + ctx.numFrames, 0.0f);
            if (outR) std::fill(outR, outR + ctx.numFrames, 0.0f);
            return;
        }
        audioHousekeeping();
        applyDirty();
        publishGraphs();
        if (ctx.transport.valid && ctx.transport.tempoValid && std::fabs(ctx.transport.bpm - lastBpm_) > 0.01)
        {
            lastBpm_ = ctx.transport.bpm;
            char b[32]; std::snprintf(b, sizeof b, "%.3f", lastBpm_);
            lock_.lock(); E_->set_param(inst_, "lfo_bpm", b); lock_.unlock();
        }
        // The engine renders 128-frame blocks of interleaved int16 (44.1 kHz): hand them out across host blocks. MIDI lands on the next
        // 128-frame boundary (<= 2.9 ms), as it did in 1.x.
        int mi = 0;
        for (int frame = 0; frame < ctx.numFrames; ++frame)
        {
            if (pcmPos_ >= kBlock)
            {
                lock_.lock();
                while (mi < ctx.numMidiEvents && ctx.midi[mi].sampleOffset <= frame)
                {
                    const mpc::MidiEvent& e = ctx.midi[mi++];
                    E_->midi(inst_, e.data, e.size);
                }
                E_->render(inst_, pcm_, kBlock);
                lock_.unlock();
                pcmPos_ = 0;
                midiSeen_.store(true, std::memory_order_relaxed);
            }
            outL[frame] = pcm_[2 * pcmPos_] * (1.0f / 32768.0f);
            if (outR) outR[frame] = pcm_[2 * pcmPos_ + 1] * (1.0f / 32768.0f);
            ++pcmPos_;
        }
        if (mi < ctx.numMidiEvents)   // not yet due at a block boundary: apply now, heard from the next block
        {
            lock_.lock();
            while (mi < ctx.numMidiEvents) { const mpc::MidiEvent& e = ctx.midi[mi++]; E_->midi(inst_, e.data, e.size); }
            lock_.unlock();
        }
    }

    // ---- offline test hooks (tests/host_test.cpp) -------------------------------------------------------------------------------
    std::string dbgEngine(const char* key)
    {
        char buf[2048] = "";
        lock_.lock(); E_->get_param(inst_, key, buf, sizeof buf); lock_.unlock();
        return buf;
    }
    void dbgEngineSet(const char* key, const char* val) { lock_.lock(); E_->set_param(inst_, key, val); lock_.unlock(); requestResync(); }
    void dbgSettle()   // one synchronous worker pass (the test has no real time)
    {
        audioHousekeeping();
        publishGraphs();
        runJobs(false);
        syncPass();
    }
    std::string dbgKeyboardName() { std::lock_guard<std::mutex> g(favMx_); return kbName_; }
    int dbgFavCount() { std::lock_guard<std::mutex> g(favMx_); int n = 0; for (const Fav& f : favs_) n += f.used; return n; }
    bool dbgKeyboardOpen() const { return kbOpen_.load(); }
    std::string dbgFavName(int slot) { std::lock_guard<std::mutex> g(favMx_); char nm[PATCH_NAME_LEN + 1]; patch_get_name(&favs_[(size_t)slot].p, nm); return nm; }

    std::mutex loadMx_;                      // held by the wrapped effSetChunk; the worker's read-back waits for it and skips while a state is pending
    std::atomic<bool> pushStored_{false};   // set by the wrapped effSetChunk after an SDK chunk: reset() writes its values to the engine
    std::atomic<bool> loading_{false};   // set around an SDK chunk load (wrapped effSetChunk): the restored values are not edits

private:
    static constexpr int kBlock = 128;

    // ---- parameters ----------------------------------------------------------------------------------------------------------
    std::vector<Role> role_;
    std::unordered_map<std::string, int> keyIdx_;
    std::atomic<int>* cur_ = nullptr;             // the value the engine has (host-visible)
    std::atomic<long long>* hostAt_ = nullptr;    // when the host last moved it
    std::atomic<bool>* dirty_ = nullptr;
    std::atomic<bool>* drop_ = nullptr;           // a momentary the host set: the audio thread lets it fall back to 0 at its next block
    std::atomic<int>* req_ = nullptr;             // the value the host asked for, until the audio thread has written it
    std::vector<long long> lastFire_;
    std::vector<bool> tile_;                      // a tile's value is its lit state (syncTiles), not a button that falls back
    std::vector<std::string> textCache_;
    std::vector<bool> textLive_;
    int iProgram_ = -1, iBank_ = -1, iSoundQ_ = -1, iFavName_ = -1, iKbOpen_ = -1, iFavText_ = -1;
    int kbFirst_ = -1;

    int find(const char* key) const { auto it = keyIdx_.find(key); return it == keyIdx_.end() ? -1 : it->second; }
    static bool startsWith(const char* s, const char* p) { return !std::strncmp(s, p, std::strlen(p)); }
    int keyNumber(int index) const   // the N of bank_slot_N
    {
        const char* k = paramSpecs()[(size_t)index].key;
        const char* us = std::strrchr(k, '_');
        return us ? std::atoi(us + 1) : 0;
    }

    void classify()
    {
        const auto& t = paramSpecs();
        for (int i = 0; i < (int)t.size(); ++i)
        {
            const ParamSpec& s = t[(size_t)i];
            const char* k = s.key;
            Role r = RValue;
            if (s.flags & kReserved) r = RReserved;
            else if (s.flags & kGraph) r = RGraph;
            else if (!std::strcmp(k, "ui_open")) r = RUiOpen;
            else if (!std::strcmp(k, "sound_q")) { r = RSoundQ; iSoundQ_ = i; }
            else if (!std::strcmp(k, "fav_save")) r = RFavSave;
            else if (!std::strcmp(k, "fav_delete")) r = RFavDelete;
            else if (!std::strcmp(k, "fav_text")) { r = RFavText; iFavText_ = i; }
            else if (!std::strcmp(k, "fav_name")) { r = RFavName; iFavName_ = i; }
            else if (!std::strcmp(k, "kb_open")) { r = RKbOpen; iKbOpen_ = i; }
            else if (startsWith(k, "kb_")) { r = RKbKey; if (kbFirst_ < 0) kbFirst_ = i; }
            else if (!std::strcmp(k, "rand_sound")) r = RRand;
            else if (!std::strcmp(k, "program")) { r = RProgram; iProgram_ = i; }
            else if (!std::strcmp(k, "bank")) { r = RBank; iBank_ = i; }
            else if (startsWith(k, "bank_slot_")) r = RBankSlot;
            else if (startsWith(k, "patch_slot_") || startsWith(k, "patch_page_") || startsWith(k, "bank_page_")) r = RVerb;
            else if (isStepTrigger(k)) r = RStep;
            else if ((s.flags & kText) && !(s.flags & kMomentary)) r = RText;
            role_[(size_t)i] = r;
            tile_[(size_t)i] = r == RBankSlot || (r == RVerb && startsWith(k, "patch_slot_"));
        }
    }
    static bool isStepTrigger(const char* k)
    {
        for (const StepSpec& s : kSteps) if (!std::strcmp(s.trigger, k)) return true;
        return false;
    }

    // Set a parameter's value without calling parameterChanged (so it is not written back to the engine).
    void store(int i, float plain) { values_[(size_t)i]->store(param(i).toNormalised(plain), std::memory_order_relaxed); }

    int engInt(const char* key, int fallback)
    {
        char buf[64] = "";
        if (E_->get_param(inst_, key, buf, sizeof buf) <= 0 || !buf[0]) return fallback;
        return std::atoi(buf);
    }
    std::string engineText(int index)
    {
        char buf[256] = "";
        lock_.lock();
        E_->get_param(inst_, paramSpecs()[(size_t)index].key, buf, sizeof buf);
        lock_.unlock();
        return buf;
    }
    void engSet(const char* key, int v)
    {
        char b[16]; std::snprintf(b, sizeof b, "%d", v);
        E_->set_param(inst_, key, b);
    }

    // ---- audio thread: value writes -------------------------------------------------------------------------------------------
    void applyDirty()
    {
        bool any = soundReq_.load(std::memory_order_relaxed) >= 0;
        const int n = numParams();
        for (int i = 0; i < n && !any; ++i) any = dirty_[i].load(std::memory_order_relaxed);
        if (!any) return;
        lock_.lock();   // (not tryLock: render() waits for this lock too, and a request must not be left pending a block)
        bool resync = false;
        unsigned changed = 0;
        int soundTarget = soundReq_.exchange(-1);
        // The step triggers move the sound or the bank from where the engine is now.
        for (int i = 0; i < n; ++i)
        {
            if (role_[(size_t)i] != RStep || !dirty_[i].exchange(false, std::memory_order_acq_rel)) continue;
            const char* key = paramSpecs()[(size_t)i].key;
            for (const StepSpec& st : kSteps)
            {
                if (std::strcmp(st.trigger, key)) continue;
                store(i, 0.0f);
                if (!std::strcmp(st.target, "program")) soundTarget = std::max(0, std::min(255, (soundTarget >= 0 ? soundTarget : engInt("program", 0)) + st.delta));
                else   // the bank stepper reads a file: the worker does it
                    pushJob({JBank, std::max(0, std::min(nbanks_ - 1, engInt("bank", 0) + st.delta)), -1});
            }
        }
        // A new sound replaces every value, so it goes first: edits made in the same block (or after it) are applied on top.
        if (soundTarget >= 0)
        {
            soundTarget = std::max(0, std::min(255, soundTarget));
            engSet("program", soundTarget);
            resync = true;
            changed |= reconcileSound(soundTarget);
        }
        for (int i = 0; i < n; ++i)
        {
            if (!dirty_[i].exchange(false, std::memory_order_acq_rel)) continue;
            const Role r = role_[(size_t)i];
            const char* key = paramSpecs()[(size_t)i].key;
            switch (r)
            {
                case RValue:
                {
                    const int v = req_[i].load();
                    engSet(key, v);
                    cur_[i].store(v);
                    store(i, (float)v);   // what the host asked for (a read-back may have shown the old value in between)
                    if (isPatchChanging(key)) resync = true;
                    break;
                }
                case RVerb:
                    E_->set_param(inst_, key, "1");   // a tap on a patch tile or page button
                    if (!startsWith(key, "patch_slot_")) store(i, 0.0f);   // (a sound tile shows whether it is the current sound: syncTiles)
                    resync = true;
                    break;
                default: break;
            }
        }
        if (resync) syncFromEngineLocked(false);   // a new sound replaces every value: they are read back here, in the block that applied it
        lock_.unlock();
        notifySound(changed);
        if (resync) requestResync();
    }
    // The three parameters that name the sound (Sound, and the Program Q-Link's two) agree with the engine's program. Called with the engine
    // lock held. What the engine has is recorded in cur_; a displayed value is moved unless a newer host request is still waiting.
    // Returns a mask of the parameters whose displayed value changed (bit 0 Sound, 1 Program), for notifySound().
    unsigned reconcileSound(int prog)
    {
        const int idxs[2] = {iProgram_, iSoundQ_};
        const int vals[2] = {prog, prog & 127};
        unsigned mask = 0;
        for (int k = 0; k < 2; ++k)
        {
            cur_[idxs[k]].store(vals[k]);
            if (soundReq_.load() >= 0 || getInt(idxs[k]) == vals[k]) continue;   // a newer request is waiting: it will reconcile
            store(idxs[k], (float)vals[k]);
            mask |= 1u << k;
        }
        return mask;
    }
    void notifySound(unsigned mask)   // after the lock is released
    {
        if (mask & 1) notifyHostParameterChanged(iProgram_);
        if (mask & 2) notifyHostParameterChanged(iSoundQ_);
        if (mask) displayDirty_.store(true);
    }
    // Writes that change other values or the displayed names: after them the parameters are read back.
    static bool isPatchChanging(const char* key)
    {
        return !std::strcmp(key, "wavetable") || !std::strcmp(key, "arp_on") || !std::strncmp(key, "play", 4);
    }

    // ---- the envelope pictures (ENV tab) --------------------------------------------------------------------------------------
    // kGraphCols columns show the envelope's shape from its stage times and levels: the key-down stages 0..sus, a flat "held" part (the sound
    // rests there while the key is down, unless it loops), then the release stages up to the end stage, as the engine runs them (engine.c
    // xenv_step). A segment's width grows with its time (compressed, so short ones stay visible); unused stages are not drawn.
    // Marker cells: 0 blank, 1 held, 2..9 stage number 1..8, 10 loop, 11..18 number + loop, 19 held + loop.
    struct Env { int n; int t[8], l[8]; int sus, relEnd; bool onLoop, offLoop; int onStart, offStart; };
    static void drawEnv(const Env& e, int zeroLevel, int levels, uint8_t* col, uint8_t* mark)
    {
        struct Seg { int stage; int to; float w; bool hold; };
        Seg seg[12]; int ns = 0;
        const int sus = std::min(e.sus, e.n - 1);
        for (int i = 0; i <= sus; ++i) seg[ns++] = {i, e.l[i], 24.0f + e.t[i], false};
        seg[ns++] = {-1, e.l[sus], 90.0f, true};
        const int first = std::min(sus + 1, e.n - 1), last = std::max(first, std::min(e.relEnd, e.n - 1));
        const int relFrom = ns;
        for (int i = first; i <= last; ++i) seg[ns++] = {i, e.l[i], 24.0f + e.t[i], false};
        float total = 0; for (int k = 0; k < ns; ++k) total += seg[k].w;
        const int spare = kGraphCols - 2 * ns;   // two columns each, the rest shared by width
        float acc = 0; int done = 0, x = 0, from = zeroLevel;
        for (int k = 0; k < ns; ++k)
        {
            acc += seg[k].w;
            const int upto = (int)std::lround(spare * acc / total);
            const int n = 2 + upto - done; done = upto;
            const bool rel = k >= relFrom;
            const bool loop = seg[k].stage >= 0 && (!rel ? e.onLoop && seg[k].stage >= e.onStart : e.offLoop && seg[k].stage >= e.offStart);
            for (int c = 0; c < n && x < kGraphCols; ++c, ++x)
            {
                const float v = from + (seg[k].to - from) * (float)(c + 1) / n;
                col[x] = (uint8_t)(1 + (int)std::lround(v / 127.0f * (levels - 1)));
                int m = seg[k].hold ? 1 : (c == n / 2 ? 2 + seg[k].stage : 0);
                if (loop) m = m == 0 ? 10 : m == 1 ? 19 : m + 9;
                mark[x] = (uint8_t)m;
            }
            from = seg[k].to;
        }
        for (; x < kGraphCols; ++x) { col[x] = 0; mark[x] = 0; }
    }
    int val(int i) const { return i >= 0 ? getInt(i) : 0; }
    void publishGraphs()   // audio thread (and the state load in reset): cheap, only changed columns are stored
    {
        uint8_t g[4][kGraphCols];
        Env w{}; w.n = 8;
        for (int i = 0; i < 8; ++i) { w.t[i] = val(iWt_[i]); w.l[i] = val(iWl_[i]); }
        w.onLoop = val(iW_[0]) != 0; w.onStart = val(iW_[1]); w.sus = val(iW_[2]);
        w.offLoop = val(iW_[3]) != 0; w.offStart = val(iW_[4]); w.relEnd = val(iW_[5]);
        drawEnv(w, 0, kWaveLevels, g[0], g[1]);
        Env f{}; f.n = 4; f.sus = 2; f.relEnd = 3;
        for (int i = 0; i < 4; ++i) { f.t[i] = val(iFt_[i]); f.l[i] = val(iFl_[i]); }
        drawEnv(f, 64, kFreeLevels, g[2], g[3]);
        for (int i = 0; i < 4 * kGraphCols; ++i)
        {
            const int v = g[i / kGraphCols][i % kGraphCols];
            if (getInt(iGraph_ + i) == v) continue;
            store(iGraph_ + i, (float)v);
            graphNote_[i].store(true);
        }
    }
    void findGraphParams()
    {
        char k[24];
        for (int i = 0; i < 8; ++i) { std::snprintf(k, sizeof k, "wenv_t%d", i + 1); iWt_[i] = find(k); std::snprintf(k, sizeof k, "wenv_l%d", i + 1); iWl_[i] = find(k); }
        const char* wk[6] = {"wenv_on_loop", "wenv_on_loop_start", "wenv_on_loop_end", "wenv_off_loop", "wenv_off_loop_start", "wenv_off_loop_end"};
        for (int i = 0; i < 6; ++i) iW_[i] = find(wk[i]);
        const char* ft[4] = {"fre_t1", "fre_t2", "fre_t3", "fre_rt"};
        const char* fl[4] = {"fre_l1", "fre_l2", "fre_l3", "fre_rl"};
        for (int i = 0; i < 4; ++i) { iFt_[i] = find(ft[i]); iFl_[i] = find(fl[i]); }
        iGraph_ = find("wg_00");
    }
    int iGraph_ = -1, iWt_[8] = {}, iWl_[8] = {}, iW_[6] = {}, iFt_[4] = {}, iFl_[4] = {};
    std::atomic<bool>* graphNote_ = nullptr;

    // ---- jobs for the worker -------------------------------------------------------------------------------------------------
    enum JobKind { JBank, JBankSlot, JFavSave, JFavDelete, JRand, JKey };
    struct Job { JobKind kind; int a; int param; unsigned gen = 0; };   // gen: the project load it was asked for after
    std::atomic<unsigned> loadGen_{0};
    bool stale(unsigned gen) const { return stateReady_.load() || gen != loadGen_.load(); }   // a project loaded since: do not touch its sound (engine lock held)
    static bool cheapJob(JobKind k) { return k == JFavSave || k == JFavDelete || k == JKey; }   // run by the audio thread; the rest read files: the worker
    std::mutex jobMx_;
    std::vector<Job> jobs_;
    void pushJob(Job j)
    {
        std::lock_guard<std::mutex> g(jobMx_);
        j.gen = loadGen_.load();
        if (jobs_.size() < 256) jobs_.push_back(j);
    }
    std::atomic<int> soundReq_{-1};   // the sound number the host asked for, until the audio thread has applied it
    std::atomic<bool> resync_{false}, displayDirty_{false}, favDirty_{false}, kbDirty_{false}, kbNotify_{false};
    void requestResync() { resync_.store(true); }

    void runJobs(bool cheap)
    {
        std::vector<Job> todo;
        {
            std::unique_lock<std::mutex> g(jobMx_, std::try_to_lock);   // (the audio thread never waits)
            if (!g.owns_lock() && !cheap) g.lock();
            if (!g.owns_lock()) return;
            std::vector<Job> keep;
            for (const Job& j : jobs_) (cheapJob(j.kind) == cheap ? todo : keep).push_back(j);
            jobs_.swap(keep);
        }
        for (const Job& j : todo)
        {
            switch (j.kind)
            {
                case JBank:
                {   // an absolute bank: keep the last of a run (a drag sends many), load it, keep the sound number
                    bool later = false;
                    for (const Job& k : todo) if (&k > &j && k.kind == JBank) later = true;
                    if (later) break;
                    lock_.lock(); if (!stale(j.gen)) engSet("bank", std::max(0, std::min(nbanks_ - 1, j.a))); lock_.unlock();
                    requestResync();
                    break;
                }
                case JBankSlot:
                {
                    char k[24]; std::snprintf(k, sizeof k, "bank_slot_%d", j.a);
                    lock_.lock(); if (!stale(j.gen)) E_->set_param(inst_, k, "1"); lock_.unlock();
                    requestResync();
                    break;
                }
                case JRand: randomSound(j.gen); break;
                case JFavSave: openKeyboard(); break;
                case JFavDelete: deleteFavourite(); break;
                case JKey: keyboardKey(j.a); break;
            }
        }
    }
    // Audio thread, before the value writes: buttons the host pressed fall back, the keyboard and favourite actions run, and what they changed
    // (the keyboard's state, the name counter) is stored here, so a value never changes at a random moment later.
    void audioHousekeeping()
    {
        const int n = numParams();
        for (int i = 0; i < n; ++i) if (drop_[i].load(std::memory_order_relaxed) && drop_[i].exchange(false)) store(i, 0.0f);
        runJobs(true);
        publishKeyboard();
    }
    void publishKeyboard()
    {
        if (!kbDirty_.exchange(false)) return;
        store(iKbOpen_, kbOpen_.load() ? 1.0f : 0.0f);
        nameCounter_ = (nameCounter_ + 1) % 1024;
        store(iFavName_, (float)nameCounter_);
        kbNotify_.store(true);
    }

    // ---- RANDOM: a random bank and a random sound in it -----------------------------------------------------------------------
    std::mt19937 rng_{(unsigned)std::chrono::steady_clock::now().time_since_epoch().count()};
    void randomSound(unsigned gen)
    {
        lock_.lock();
        if (stale(gen)) { lock_.unlock(); return; }
        const int n = std::max(1, engInt("nbanks", 1));
        nbanks_ = n;
        int b = (int)(rng_() % (unsigned)n);
        const int cb = engInt("bank", 0);
        if (n > 1 && b == cb) b = (b + 1 + (int)(rng_() % (unsigned)(n - 1))) % n;
        engSet("bank", b);
        const int half = b > 0 ? (b - 1) % 2 : 0;   // bank b: 0 = built-in sounds, then A and B of each file
        const int p = half * 128 + (int)(rng_() % (unsigned)(b == 0 ? kPresetNames : 128));   // the built-in bank has 12 sounds
        engSet("program", p);
        lock_.unlock();
        requestResync();
    }

    // ---- favourites: a whole sound (256 bytes, with the user's edits and its name) per slot -----------------------------------
    struct Fav { bool used = false; patch_t p; Fav() { std::memset(&p, 0, sizeof p); } };
    // file: "CLF1" | u32 slots | per slot: u8 used, 256 sound bytes
    std::mutex favMx_;
    std::vector<Fav> favs_;
    std::string favPath_, folder_;
    std::string kbName_;
    bool kbShift_ = false;
    patch_t kbPatch_ = {};
    std::atomic<bool> kbOpen_{false};
    int lastProgram_ = 0;
    std::atomic<long long> ignoreProgUntil_{0};
    int nameCounter_ = 0;

    void loadFavourites()
    {
        favs_.assign(kFavSlots, Fav());
        FILE* f = std::fopen(favPath_.c_str(), "rb");
        if (f)
        {
            char magic[4]; uint32_t n = 0;
            if (std::fread(magic, 1, 4, f) == 4 && !std::memcmp(magic, "CLF1", 4) && std::fread(&n, 4, 1, f) == 1)
                for (uint32_t i = 0; i < n && i < (uint32_t)kFavSlots; ++i)
                {
                    uint8_t used = 0;
                    if (std::fread(&used, 1, 1, f) != 1 || std::fread(favs_[i].p.d, 1, PATCH_SIZE, f) != PATCH_SIZE) break;
                    favs_[i].used = used != 0;
                }
            std::fclose(f);
        }
        for (int i = 0; i < kFavSlots; ++i) nameProgram(i);
    }
    void writeFavourites()   // worker thread: a snapshot under the lock, then the file (temp + rename)
    {
        std::vector<Fav> snap;
        { std::lock_guard<std::mutex> g(favMx_); snap = favs_; }
        const std::string tmp = favPath_ + ".tmp";
        FILE* f = std::fopen(tmp.c_str(), "wb");
        if (!f) return;
        const uint32_t n = kFavSlots;
        std::fwrite("CLF1", 1, 4, f);
        std::fwrite(&n, 4, 1, f);
        for (const Fav& v : snap) { const uint8_t u = v.used; std::fwrite(&u, 1, 1, f); std::fwrite(v.p.d, 1, PATCH_SIZE, f); }
        std::fclose(f);
        std::rename(tmp.c_str(), favPath_.c_str());
    }
    void nameProgram(int i)   // favMx_ held (or construction)
    {
        std::string nm = "--";
        if (favs_[(size_t)i].used)
        {
            char b[PATCH_NAME_LEN + 1]; patch_get_name(&favs_[(size_t)i].p, b);
            nm = b;
            while (!nm.empty() && nm.back() == ' ') nm.pop_back();
            if (nm.empty()) nm = "Favourite";
        }
        programs_[(size_t)i + 1].name = std::to_string(i + 1) + " " + nm;
    }

    static std::string stateText(int program, const patch_t& p)
    {
        std::string s = "P" + std::to_string(program) + " ";
        char h[3];
        for (int i = 0; i < PATCH_SIZE; ++i) { std::snprintf(h, sizeof h, "%02x", p.d[i]); s += h; }
        return s;
    }
    static bool parseState(const char* text, int& program, patch_t& p)
    {
        if (text[0] != 'P') return false;
        program = std::atoi(text + 1);
        const char* h = std::strchr(text, ' ');
        if (!h || std::strlen(h + 1) < 2 * PATCH_SIZE) return false;
        for (int i = 0; i < PATCH_SIZE; ++i) { unsigned v = 0; std::sscanf(h + 1 + 2 * i, "%2x", &v); p.d[i] = (uint8_t)v; }
        return true;
    }

    void loadFavourite(int slot)   // audio thread (reset): a favourite is picked in the PRESET menu
    {
        if (slot < 0 || slot >= kFavSlots) return;
        Fav f;
        { std::lock_guard<std::mutex> g(favMx_); f = favs_[(size_t)slot]; }
        if (!f.used) return;
        lock_.lock();
        const int prog = engInt("program", 0);
        const std::string st = stateText(prog, f.p);
        E_->set_param(inst_, "state", st.c_str());
        lock_.unlock();
        for (int i = 0; i < numParams(); ++i) dirty_[i].store(false);
        requestResync();
    }

    // +FAV: the sound as it is now (with the user's edits) waits in kbPatch_ while its name is typed on the drawn keyboard.
    void openKeyboard()
    {
        char buf[2048] = "";
        int prog = 0;
        lock_.lock(); E_->get_param(inst_, "state", buf, sizeof buf); lock_.unlock();
        {
            std::lock_guard<std::mutex> g(favMx_);
            if (!parseState(buf, prog, kbPatch_)) return;
            char nm[PATCH_NAME_LEN + 1]; patch_get_name(&kbPatch_, nm);
            kbName_ = nm;
            while (!kbName_.empty() && kbName_.back() == ' ') kbName_.pop_back();
            kbShift_ = false;
        }
        kbOpen_.store(true);
        kbDirty_.store(true);
    }
    void closeKeyboard() { if (kbOpen_.exchange(false)) kbDirty_.store(true); }

    void keyboardKey(int k)   // k = 0 .. 40: the characters, then space, delete, shift, cancel, save
    {
        if (!kbOpen_.load()) { kbDirty_.store(true); return; }   // a keyboard shown by a restored kb_open = 1 with nothing behind it: any key closes it
        const int nchars = (int)sizeof kKbChars - 1;
        if (k == nchars + 3) { closeKeyboard(); return; }
        if (k == nchars + 4) { saveTyped(); return; }
        {
            std::lock_guard<std::mutex> g(favMx_);
            if (k <= nchars)
            {
                if ((int)kbName_.size() < kNameMax)
                {
                    char c = k < nchars ? kKbChars[k] : ' ';
                    const bool cap = kbName_.empty() || kbName_.back() == ' ';
                    if (c >= 'A' && c <= 'Z')
                    {
                        if (cap == kbShift_) c = (char)(c - 'A' + 'a');   // a capital at the start and after a space; SHIFT flips the next letter
                        kbShift_ = false;
                    }
                    kbName_ += c;
                }
            }
            else if (k == nchars + 1) { if (!kbName_.empty()) kbName_.pop_back(); }
            else if (k == nchars + 2) kbShift_ = !kbShift_;
        }
        kbDirty_.store(true);
    }

    void saveTyped()
    {
        int slot = -1;
        {
            std::lock_guard<std::mutex> g(favMx_);
            std::string name = kbName_;
            while (!name.empty() && name.back() == ' ') name.pop_back();
            if (name.empty()) name = "Favourite";
            for (int i = 0; i < kFavSlots && slot < 0; ++i) if (!favs_[(size_t)i].used) slot = i;
            if (slot >= 0)
            {
                Fav& f = favs_[(size_t)slot];
                f.used = true;
                f.p = kbPatch_;
                patch_set_name(&f.p, name.c_str());
                nameProgram(slot);
            }
        }
        closeKeyboard();
        if (slot >= 0) { favDirty_.store(true); displayDirty_.store(true); }
    }

    void deleteFavourite()   // the favourite loaded now (picked from the PRESET menu)
    {
        const int prog = currentProgram();
        if (prog <= 0 || prog > kFavSlots) return;
        bool had;
        {
            std::lock_guard<std::mutex> g(favMx_);
            had = favs_[(size_t)prog - 1].used;
            if (had) { favs_[(size_t)prog - 1] = Fav(); nameProgram(prog - 1); }
        }
        if (had) { favDirty_.store(true); displayDirty_.store(true); }
    }

    // ---- the worker -----------------------------------------------------------------------------------------------------------
    std::thread worker_;
    std::atomic<bool> quit_{false};
    EngineLock lock_;
    std::mutex stateMx_;
    std::string pendingState_;
    std::atomic<bool> stateReady_{false};
    int nbanks_ = 1;
    double lastBpm_ = 0.0;
    int sweep_ = 0;
    std::atomic<bool> midiSeen_{false};

    void setPendingState(const std::string& s)
    {
        { std::lock_guard<std::mutex> g(stateMx_); pendingState_ = s; }
        loadGen_.fetch_add(1);
        ignoreProgUntil_.store(nowMs() + 2000);   // the host re-picks the saved program after a project load: the project's sound wins
        kbOpen_.store(false);   // (no keyboard is open after a load; a restored kb_open = 1 is closed by the first key tap, see keyboardKey)
        stateReady_.store(true);
    }

    void workerMain()
    {
        while (!quit_.load(std::memory_order_relaxed))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            runJobs(false);
            syncPass();
        }
    }

    void syncPass()
    {
        if (!inst_) return;
        if (favDirty_.exchange(false)) writeFavourites();
        for (int i = 0; i < 4 * kGraphCols; ++i) if (graphNote_[i].exchange(false)) notifyHostParameterChanged(iGraph_ + i);
        if (kbNotify_.exchange(false))   // the keyboard opened or closed, or the typed name changed (the values were stored by the audio thread)
        {
            notifyHostParameterChanged(iKbOpen_);
            notifyHostParameterChanged(iFavName_);
            displayDirty_.store(true);
        }
        {
            std::lock_guard<std::mutex> loadGuard(loadMx_);
            if (loading_.load() || stateReady_.load()) return;   // a project is loading: the restored values are not to be overwritten by a read-back
            const bool full = resync_.exchange(false);
            if (full)
            {
                nbanks_ = std::max(1, engInt("nbanks", 1));
                syncFromEngine(true);
                syncTiles();
                refreshTexts(true);
                displayDirty_.store(true);   // the host call is made here, never on the audio thread
            }
            else
            {
                sweepValues();       // values the engine changed by itself (MIDI CC, program change)
                if ((++sweep_ & 15) == 0) { syncTiles(); refreshTexts(false); }
            }
        }
        if (displayDirty_.exchange(false)) requestDisplayUpdate();
    }

    // Read every value back from the engine without marking it dirty. fresh: skip values the host moved within the last 300 ms (a knob under
    // the finger), so a read-back never pulls it away mid-drag.
    void syncFromEngine(bool fresh)
    {
        lock_.lock();
        syncFromEngineLocked(fresh);
        lock_.unlock();
    }
    void syncFromEngineLocked(bool fresh)   // the engine lock is held (the audio thread does this in the block that changed the sound)
    {
        const long long now = nowMs();
        char buf[64];
        const auto& t = paramSpecs();
        for (int i = 0; i < (int)t.size(); ++i)
        {
            const Role r = role_[(size_t)i];
            if (r != RValue && r != RBank) continue;   // (the sound is reconciled below)
            if (fresh && now - hostAt_[i].load(std::memory_order_relaxed) < 300) continue;
            buf[0] = 0;
            if (E_->get_param(inst_, t[(size_t)i].key, buf, sizeof buf) <= 0 || !buf[0]) continue;
            const int v = std::atoi(buf);
            store(i, (float)v);
            cur_[i].store(v);
        }
        buf[0] = 0;
        E_->get_param(inst_, "program", buf, sizeof buf);
        const int prog = std::atoi(buf);   // the engine's own number (the loop above skips a value the host just moved)
        reconcileSound(prog);   // (a full read-back is followed by one display update, not by per-parameter notifications)
    }

    // Round-robin over the value parameters (24 per pass): a value the engine changed itself is stored and told to the host.
    void sweepValues()
    {
        const auto& t = paramSpecs();
        const int n = (int)t.size();
        const long long now = nowMs();
        char buf[64];
        int done = 0;
        for (int step = 0; step < n && done < 24; ++step)
        {
            sweepAt_ = (sweepAt_ + 1) % n;
            const int i = sweepAt_;
            const Role r = role_[(size_t)i];
            if (r != RValue && r != RProgram && r != RBank) continue;
            ++done;
            if (r == RProgram)
            {
                lock_.lock();
                buf[0] = 0;
                const int got = E_->get_param(inst_, "program", buf, sizeof buf);
                const int v = std::atoi(buf);
                const bool moved = got > 0 && buf[0] && v != cur_[i].load();
                const unsigned mask = moved ? reconcileSound(v) : 0;
                lock_.unlock();
                notifySound(mask);
                continue;
            }
            if (now - hostAt_[i].load(std::memory_order_relaxed) < 300 || dirty_[i].load()) continue;
            lock_.lock();
            buf[0] = 0;
            const int got = E_->get_param(inst_, t[(size_t)i].key, buf, sizeof buf);
            const int v = std::atoi(buf);
            const bool changed = got > 0 && buf[0] && v != cur_[i].load();
            if (changed) { cur_[i].store(v); store(i, (float)v); }   // the engine moved it (MIDI CC): record it under the same lock the writers hold
            lock_.unlock();
            if (changed) notifyHostParameterChanged(i);
        }
    }
    int sweepAt_ = 0;

    // A tile's lit state is the engine's "<tile>_on" (the selected bank, the current sound): nothing reads it by itself, so it is copied into
    // the tile's value here. A tile the host touched in the last 300 ms is left alone (its own tap shows first).
    void syncTiles()
    {
        const auto& t = paramSpecs();
        const long long now = nowMs();
        char key[48], buf[16];
        for (int i = 0; i < (int)t.size(); ++i)
        {
            const Role r = role_[(size_t)i];
            if (r != RBankSlot && !(r == RVerb && startsWith(t[(size_t)i].key, "patch_slot_"))) continue;
            std::snprintf(key, sizeof key, "%s_on", t[(size_t)i].key);
            lock_.lock();
            buf[0] = 0;
            const int got = E_->get_param(inst_, key, buf, sizeof buf);
            lock_.unlock();
            if (got <= 0 || !buf[0]) continue;
            const int on = std::atoi(buf) ? 1 : 0;
            if (on == getInt(i) || now - hostAt_[i].load(std::memory_order_relaxed) < 300) continue;
            store(i, (float)on);
            notifyHostParameterChanged(i);
        }
    }

    // A read-out's value is a counter: bump it when its text changed, so the host asks for the text again.
    void refreshTexts(bool force)
    {
        const auto& t = paramSpecs();
        bool slotsChanged = false;
        for (int i = 0; i < (int)t.size(); ++i)
        {
            const ParamSpec& s = t[(size_t)i];
            if (!(s.flags & kText) || role_[(size_t)i] == RFavText || role_[(size_t)i] == RFavName) continue;
            const std::string txt = engineText(i);
            if (txt == textCache_[(size_t)i] && textLive_[(size_t)i]) continue;
            textCache_[(size_t)i] = txt;
            textLive_[(size_t)i] = true;
            if (s.flags & kMomentary) { slotsChanged = true; continue; }   // a tile with a name: the display update below re-reads it
            store(i, (float)((getInt(i) + 1) % 1024));
            notifyHostParameterChanged(i);
        }
        if (slotsChanged || force) displayDirty_.store(true);
    }

    // ---- audio buffer ---------------------------------------------------------------------------------------------------------
    int16_t pcm_[kBlock * 2] = {};
    int pcmPos_ = kBlock;
    const mpc_engine_t* E_ = nullptr;
    void* inst_ = nullptr;
};

// The same entry as MPC_PLUGIN_ENTRY, plus a wrapped effSetChunk: an "MPCP" chunk loads with engine writes held back (the engine state in
// its extra part is the truth); a 1.x chunk ("P<program> <hex>") goes to the engine as the released build did.
namespace {
VstIntPtr (*g_origDispatcher)(AEffect*, VstInt32, VstInt32, VstIntPtr, void*, float) = nullptr;

VstIntPtr clemDispatcher(AEffect* e, VstInt32 opcode, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    if (opcode == effSetChunk && e->object && ptr && value > 0)
    {
        ClementinePlugin* p = static_cast<ClementinePlugin*>(e->object);
        if (value >= 4 && std::memcmp(ptr, "MPCP", 4) == 0)
        {
            std::lock_guard<std::mutex> g(p->loadMx_);
            p->loading_.store(true);
            const VstIntPtr r = g_origDispatcher(e, opcode, index, value, ptr, opt);
            p->loading_.store(false);
            if (r) p->pushStored_.store(true);
            return r;
        }
        return p->loadLegacy(static_cast<const char*>(ptr), (size_t)value) ? 1 : 0;
    }
    return g_origDispatcher(e, opcode, index, value, ptr, opt);
}
} // namespace

#ifdef CLEM_TEST   // offline test hooks (tests/host_test.cpp); absent from the release build
extern "C" MPC_EXPORT void clem_dbg_settle(AEffect* e) { static_cast<ClementinePlugin*>(e->object)->dbgSettle(); }
extern "C" MPC_EXPORT int clem_dbg_engine(AEffect* e, const char* key, char* out, int n)
{
    std::string s = static_cast<ClementinePlugin*>(e->object)->dbgEngine(key);
    std::snprintf(out, (size_t)n, "%s", s.c_str());
    return (int)s.size();
}
extern "C" MPC_EXPORT void clem_dbg_engine_set(AEffect* e, const char* key, const char* v) { static_cast<ClementinePlugin*>(e->object)->dbgEngineSet(key, v); }
extern "C" MPC_EXPORT int clem_dbg_fav_count(AEffect* e) { return static_cast<ClementinePlugin*>(e->object)->dbgFavCount(); }
extern "C" MPC_EXPORT int clem_dbg_kb_open(AEffect* e) { return static_cast<ClementinePlugin*>(e->object)->dbgKeyboardOpen() ? 1 : 0; }
extern "C" MPC_EXPORT int clem_dbg_kb_name(AEffect* e, char* out, int n)
{
    std::string s = static_cast<ClementinePlugin*>(e->object)->dbgKeyboardName();
    std::snprintf(out, (size_t)n, "%s", s.c_str());
    return (int)s.size();
}
extern "C" MPC_EXPORT int clem_dbg_fav_name(AEffect* e, int slot, char* out, int n)
{
    std::string s = static_cast<ClementinePlugin*>(e->object)->dbgFavName(slot);
    std::snprintf(out, (size_t)n, "%s", s.c_str());
    return (int)s.size();
}
#endif

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    if (host != nullptr && host(nullptr, audioMasterVersion, 0, 0, nullptr, 0.0f) == 0) return nullptr;   // host is VST1 only
    AEffect* e = mpc::detail::createEffect(new ClementinePlugin(), host);
    if (e && !g_origDispatcher) g_origDispatcher = e->dispatcher;
    if (e) e->dispatcher = clemDispatcher;
    return e;
}
