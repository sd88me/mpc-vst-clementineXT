// Offline host test for the SDK front end (src/ClementinePlugin.cpp) with the real engine, under ASan/UBSan (tests/run.sh).
// A fake VST2 host drives it block by block: identity and parameter order, sound, value / choice / momentary / step params, the 1:1 sound
// Q-Link, automation of the sound, a state round trip into a second instance, projects saved by the released 0.9.7 build
// (tests/legacy/*.chunk, made by that build's own engine), favourites with the naming keyboard, RANDOM, and a random-parameter fuzz run.
// Prints OK at the end, or the failed checks, and exits 1.
#include "mpc_vst2_abi.h"
#include "params_gen.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>
#include <sys/stat.h>
#include "patch.h"
#include "syx.h"

extern "C" AEffect* VSTPluginMain(audioMasterCallback);
extern "C" void clem_dbg_settle(AEffect*);
extern "C" int clem_dbg_engine(AEffect*, const char*, char*, int);
extern "C" void clem_dbg_engine_set(AEffect*, const char*, const char*);
extern "C" int clem_dbg_fav_count(AEffect*);
extern "C" int clem_dbg_kb_open(AEffect*);
extern "C" int clem_dbg_kb_name(AEffect*, char*, int);
extern "C" int clem_dbg_fav_name(AEffect*, int, char*, int);

static int g_fail = 0;
static int g_automate = 0, g_display = 0;
static VstIntPtr host(AEffect*, VstInt32 op, VstInt32, VstIntPtr, void*, float)
{
    if (op == audioMasterVersion) return 2400;
    if (op == audioMasterAutomate) g_automate++;
    if (op == audioMasterUpdateDisplay) g_display++;
    return 0;
}
#define CHECK(c, ...) do { if (c) { std::printf("  ok   "); } else { std::printf("  FAIL "); g_fail++; } std::printf(__VA_ARGS__); std::printf("\n"); } while (0)

static int idx(const char* key)
{
    const auto& t = paramSpecs();
    for (size_t i = 0; i < t.size(); ++i) if (!std::strcmp(t[i].key, key)) return (int)i;
    std::printf("  FAIL no parameter %s\n", key); g_fail++;
    return 0;
}

struct Fake
{
    AEffect* e;
    float* out[2];
    float bufL[128], bufR[128];
    Fake() { e = VSTPluginMain(host); out[0] = bufL; out[1] = bufR; e->dispatcher(e, effSetSampleRate, 0, 0, nullptr, 44100.0f); e->dispatcher(e, effSetBlockSize, 0, 128, nullptr, 0); e->dispatcher(e, effMainsChanged, 0, 1, nullptr, 0); }
    ~Fake() { e->dispatcher(e, effClose, 0, 0, nullptr, 0); }
    // render one block; returns its peak (NaN/inf -> -1)
    float block(const uint8_t* midi = nullptr, int nmidi = 0)
    {
        alignas(VstEvents) char evbuf[sizeof(VstEvents) + sizeof(VstEvent*) * 4];
        VstMidiEvent me[4];
        if (nmidi > 0)
        {
            VstEvents* ev = (VstEvents*)evbuf; ev->numEvents = nmidi; ev->reserved = 0;
            for (int i = 0; i < nmidi; ++i) { std::memset(&me[i], 0, sizeof me[i]); me[i].type = kVstMidiType; me[i].byteSize = sizeof(VstMidiEvent); std::memcpy(me[i].midiData, midi + 3 * i, 3); ev->events[i] = (VstEvent*)&me[i]; }
            e->dispatcher(e, effProcessEvents, 0, 0, ev, 0);
        }
        float* ins[2] = {nullptr, nullptr};
        e->processReplacing(e, ins, out, 128);
        float pk = 0;
        for (int i = 0; i < 128; ++i) { if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i])) return -1; pk = std::fmax(pk, std::fmax(std::fabs(bufL[i]), std::fabs(bufR[i]))); }
        return pk;
    }
    void settle() { for (int i = 0; i < 4; ++i) { block(); std::this_thread::sleep_for(std::chrono::milliseconds(3)); } clem_dbg_settle(e); block(); clem_dbg_settle(e); }
    void setPlain(int i, double plain) { const auto& s = paramSpecs()[(size_t)i]; double span = s.kind == ParamSpec::Choice ? s.max : (s.max - s.min); e->setParameter(e, i, span > 0 ? (float)((plain - s.min) / span) : 0.0f); }
    int getPlain(int i) { const auto& s = paramSpecs()[(size_t)i]; double span = s.kind == ParamSpec::Choice ? s.max : (s.max - s.min); return (int)std::lround(s.min + e->getParameter(e, i) * span); }
    std::string eng(const char* k) { char b[2048] = ""; clem_dbg_engine(e, k, b, sizeof b); return b; }
    void tap(int i) { e->setParameter(e, i, 1.0f); settle(); std::this_thread::sleep_for(std::chrono::milliseconds(270)); settle(); }
    std::string param_text(int i) { char b[64] = ""; e->dispatcher(e, effGetParamDisplay, i, 0, b, 0); return b; }
    std::vector<uint8_t> chunk() { void* p = nullptr; VstIntPtr n = e->dispatcher(e, effGetChunk, 0, 0, &p, 0); return std::vector<uint8_t>((uint8_t*)p, (uint8_t*)p + n); }
    int load(const void* d, size_t n) { return (int)e->dispatcher(e, effSetChunk, 0, (VstIntPtr)n, const_cast<void*>(d), 0); }
    float notes(int note = 48, int blocks = 40) { uint8_t on[3] = {0x90, (uint8_t)note, 100}; float pk = block(on, 1); for (int i = 0; i < blocks; ++i) pk = std::fmax(pk, block()); uint8_t off[3] = {0x80, (uint8_t)note, 0}; block(off, 1); return pk; }
};

static std::string slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }

int main(int argc, char** argv)
{
    const std::string legacyDir = argc > 1 ? argv[1] : "tests/legacy";
    char tmpl[] = "/tmp/clemtestXXXXXX";
    if (!mkdtemp(tmpl)) return 2;
    setenv("MPC_PLUGIN_FOLDER", tmpl, 1);
    const std::string scratch = tmpl;

    std::printf("identity and parameter order\n");
    {
        Fake f;
        CHECK(f.e->uniqueID == (VstInt32)(('C' << 24) | ('l' << 16) | ('m' << 8) | 'T'), "uid ClmT");
        CHECK(f.e->numParams == (VstInt32)paramSpecs().size(), "%d parameters", f.e->numParams);
        std::vector<std::string> lock; { std::ifstream l("params.lock"); std::string s; while (l >> s) lock.push_back(s); }
        bool same = lock.size() == paramSpecs().size();
        for (size_t i = 0; same && i < lock.size(); ++i) same = lock[i] == paramSpecs()[i].key;
        CHECK(same, "params.lock == the plugin's table, in order (%zu keys)", lock.size());
        CHECK(lock.size() > 334 && lock[0] == "osc1_oct" && lock[260] == "patch_text" && lock[261] == "play1__open" && lock[333] == "mdelay_src__open", "the 1.x 334 keys are in place; the SDK ones follow");
        char nm[64] = ""; f.e->dispatcher(f.e, effGetEffectName, 0, 0, nm, 0);
        CHECK(!std::strcmp(nm, "Clementine-XT"), "name %s", nm);
        CHECK(f.e->dispatcher(f.e, effCanBeAutomated, idx("program"), 0, nullptr, 0) == 1, "the sound number can be automated");
        CHECK(f.e->dispatcher(f.e, effCanBeAutomated, idx("patch_name"), 0, nullptr, 0) == 0, "the name read-out cannot (it was 'Sound')");
        CHECK(f.e->dispatcher(f.e, effCanBeAutomated, idx("kb_a"), 0, nullptr, 0) == 0, "keyboard keys are not automation lanes");
        f.e->dispatcher(f.e, effGetParamName, idx("program"), 0, nm, 0);
        CHECK(!std::strcmp(nm, "Sound"), "program is shown as '%s'", nm);
    }

    std::printf("sound\n");
    {
        Fake f;
        float pk = f.notes();
        CHECK(pk > 0.01f && pk < 1.5f, "the default sound plays (peak %.3f)", pk);
        bool ok = true; int quiet = 0;
        for (int p = 0; p < 12; ++p) { f.setPlain(idx("program"), p); f.settle(); float q = f.notes(48 + p, 60); if (!(q >= 0)) ok = false; if (q < 0.005f) quiet++; }
        CHECK(ok && quiet == 0, "all 12 built-in sounds play, finite (%d silent)", quiet);
    }

    std::printf("values, choices, momentaries, steps\n");
    {
        Fake f;
        f.setPlain(idx("osc1_detune"), 90); f.settle();
        CHECK(f.eng("osc1_detune") == "90", "osc1_detune reaches the engine (%s)", f.eng("osc1_detune").c_str());
        f.setPlain(idx("f1_type"), 3); f.settle();
        CHECK(f.eng("f1_type") == "3", "a choice param reaches the engine (%s)", f.eng("f1_type").c_str());
        const int n0 = std::atoi(f.eng("program").c_str());
        f.e->setParameter(f.e, idx("program_next"), 1.0f); f.settle();
        CHECK(std::atoi(f.eng("program").c_str()) == n0 + 1, "program_next steps the sound (%s)", f.eng("program").c_str());
        CHECK(f.getPlain(idx("program_next")) == 0, "the trigger falls back to 0");
        std::this_thread::sleep_for(std::chrono::milliseconds(270));
        f.e->setParameter(f.e, idx("program_prev"), 1.0f); f.settle();
        CHECK(std::atoi(f.eng("program").c_str()) == n0, "program_prev steps back");
        CHECK(f.getPlain(idx("program")) == n0, "and the Sound parameter follows (%d)", f.getPlain(idx("program")));
        std::string t = f.param_text(idx("patch_text"));
        CHECK(!t.empty(), "the sound text read-out has text '%s'", t.c_str());
        const std::string t0 = t;
        f.setPlain(idx("program"), 5); f.settle();
        CHECK(f.param_text(idx("patch_text")) != t0, "and it changes with the sound ('%s')", f.param_text(idx("patch_text")).c_str());
        CHECK(f.param_text(idx("bank_text")).size() > 2, "bank text '%s'", f.param_text(idx("bank_text")).c_str());
        // a reserved 1.x popup flag and the pick-list opener never reach the engine or change the sound
        const std::string st = f.eng("state");
        f.e->setParameter(f.e, idx("play1__open"), 1.0f); f.e->setParameter(f.e, idx("ui_open"), 0.5f); f.settle();
        CHECK(f.eng("state") == st, "popup flags and ui_open leave the sound alone");
    }

    std::printf("A and B banks, as on the XT (a bank file is two banks of 128)\n");
    {
        // two bank files of 256 sounds: sound names "<file> A001".."B128"; the plugin folder is the test's scratch folder
        mkdir((scratch + "/ROMS").c_str(), 0755);
        for (const char* nm : {"First", "Second"})
        {
            std::string path = scratch + "/ROMS/" + nm + ".syx";
            FILE* fp = std::fopen(path.c_str(), "wb");
            for (int bb = 0; bb < 2; ++bb) for (int n = 0; n < 128; ++n)
            {
                patch_t p; patch_init(&p);
                char name[32]; std::snprintf(name, sizeof name, "%s %c%03d", nm, bb ? 'B' : 'A', n + 1);
                patch_set_name(&p, name);
                uint8_t out[265]; int len = syx_write_single(&p, 0, bb, n, out);
                std::fwrite(out, 1, (size_t)len, fp);
            }
            std::fclose(fp);
        }
        Fake f;
        f.settle();
        const int bank = idx("bank");
        CHECK(std::atoi(f.eng("nbanks").c_str()) == 5, "two files make 5 banks: built-in, First A/B, Second A/B (%s)", f.eng("nbanks").c_str());
        CHECK(f.eng("bank_text").find("First A") != std::string::npos, "the display names the bank half '%s'", f.eng("bank_text").c_str());
        CHECK(f.param_text(idx("patch_text")).find("A001") != std::string::npos || f.eng("patch_text").find("First A001") != std::string::npos, "sound 1 of bank A (%s)", f.eng("patch_text").c_str());
        f.setPlain(idx("sound_q"), 9); f.settle();
        CHECK(f.eng("patch_text").find("A010") != std::string::npos, "the Program Q-Link picks within the half (%s)", f.eng("patch_text").c_str());
        f.setPlain(bank, 2); f.settle();
        CHECK(f.eng("bank_text").find("First B") != std::string::npos && std::atoi(f.eng("program").c_str()) == 128 + 9, "bank 2 is First B, same sound number (%s, program %s)", f.eng("bank_text").c_str(), f.eng("program").c_str());
        CHECK(f.eng("patch_text").find("B010") != std::string::npos, "its sound reads '%s'", f.eng("patch_text").c_str());
        f.setPlain(bank, 3); f.settle();
        CHECK(f.eng("bank_text").find("Second A") != std::string::npos, "bank 3 is the next file's A");
        f.e->setParameter(f.e, idx("sound_q"), 0.0f); f.settle();
        CHECK(std::atoi(f.eng("program").c_str()) == 0 && f.eng("patch_text").find("Second A001") != std::string::npos, "and sound 1 of it (%s)", f.eng("patch_text").c_str());
        // tiles: 12 bank tiles a page list A and B of each file; a tap browses, a sound tile selects
        f.setPlain(idx("bank_slot_1"), 1); f.settle(); std::this_thread::sleep_for(std::chrono::milliseconds(350)); f.settle();
        CHECK(f.param_text(idx("bank_slot_3")).find("First B") != std::string::npos, "tile 3 is '%s'", f.param_text(idx("bank_slot_3")).c_str());
        CHECK(f.param_text(idx("bank_slot_5")).find("Second B") != std::string::npos && f.param_text(idx("bank_slot_6")).empty(), "tile 5 is '%s', tile 6 is empty", f.param_text(idx("bank_slot_5")).c_str());
        f.tap(idx("bank_slot_3"));
        CHECK(f.param_text(idx("patch_slot_1")).find("001") != std::string::npos && f.eng("patch_slot_1").find("First B001") != std::string::npos, "browsing First B lists B001 first (%s)", f.eng("patch_slot_1").c_str());
        f.tap(idx("patch_slot_1"));
        CHECK(f.eng("bank_text").find("First B") != std::string::npos && std::atoi(f.eng("program").c_str()) == 128, "tapping a sound there selects it (%s, program %s)", f.eng("bank_text").c_str(), f.eng("program").c_str());
        CHECK(f.eng("patch_page_text") == "PAGE 1/5", "five pages of 28 cover a half (%s)", f.eng("patch_page_text").c_str());
        CHECK(f.eng("bank_page_text") == "BANKS 1/1", "one page of bank tiles (%s)", f.eng("bank_page_text").c_str());
        // RANDOM stays inside a half
        bool inrange = true;
        for (int i = 0; i < 8; ++i) { f.tap(idx("rand_sound")); int b = std::atoi(f.eng("bank").c_str()), p = std::atoi(f.eng("program").c_str()); int half = b > 0 ? (b - 1) % 2 : 0; if (p >> 7 != half) inrange = false; }
        CHECK(inrange, "RANDOM picks a bank and a sound in that bank's half");
        std::remove((scratch + "/ROMS/First.syx").c_str()); std::remove((scratch + "/ROMS/Second.syx").c_str());
    }

    std::printf("tiles\n");
    {
        Fake f;
        f.settle();
        CHECK(f.getPlain(idx("bank_slot_1")) == 1 && f.getPlain(idx("bank_slot_2")) == 0, "the selected bank's tile is lit");
        CHECK(f.param_text(idx("bank_slot_1")).size() > 2, "its text is the bank name '%s'", f.param_text(idx("bank_slot_1")).c_str());
        f.setPlain(idx("program"), 0); f.settle();
        CHECK(f.getPlain(idx("patch_slot_1")) == 1, "the current sound's tile is lit");
        f.e->setParameter(f.e, idx("patch_slot_5"), 1.0f); f.settle();
        std::this_thread::sleep_for(std::chrono::milliseconds(350)); f.settle();
        CHECK(std::atoi(f.eng("program").c_str()) == 2, "tapping sound tile 5 (the engine lays tiles out in two columns) picks sound 3 (program %s)", f.eng("program").c_str());
        CHECK(f.getPlain(idx("patch_slot_5")) == 1 && f.getPlain(idx("patch_slot_1")) == 0, "and the lit tile moves");
        CHECK(f.param_text(idx("patch_slot_5")).find("003") != std::string::npos, "tile 5's text '%s'", f.param_text(idx("patch_slot_5")).c_str());
    }

    std::printf("the Program Q-Link reaches every sound (the 1.x one skipped the odd ones)\n");
    {
        Fake f;
        const int q = idx("sound_q");
        int bad = 0;
        for (int k = 0; k < 128; ++k) { f.e->setParameter(f.e, q, (float)k / 127.0f); f.settle(); if (std::atoi(f.eng("program").c_str()) != k) { if (bad++ < 4) std::printf("    k=%d engine=%s\n", k, f.eng("program").c_str()); } }
        CHECK(bad == 0, "sound_q 0..127 selects programs 0..127, one each (%d wrong)", bad);
        f.setPlain(idx("program"), 201); f.settle();
        CHECK(f.getPlain(q) == 73, "automating Sound = 201 moves the Program Q-Link to %d", f.getPlain(q));
        f.e->setParameter(f.e, q, 5.0f / 127.0f); f.settle();
        CHECK(std::atoi(f.eng("program").c_str()) == 133, "and a Q-Link tick then stays in that half (program %s)", f.eng("program").c_str());
        bool all = true;
        for (int p = 0; p < 256; p += 3) { f.setPlain(idx("program"), p); f.settle(); if (std::atoi(f.eng("program").c_str()) != p) { if (all) std::printf("    p=%d engine=%s\n", p, f.eng("program").c_str()); all = false; } }
        CHECK(all, "automating the Sound parameter selects any of the 256 programs");
    }

    std::printf("state round trip\n");
    {
        Fake a;
        a.setPlain(idx("program"), 3); a.setPlain(idx("f1_cutoff"), 33); a.setPlain(idx("osc2_detune"), 100); a.setPlain(idx("fx_type"), 2); a.settle();
        const std::string sa = a.eng("state");
        std::vector<uint8_t> c = a.chunk();
        CHECK(c.size() > 100 && !std::memcmp(c.data(), "MPCP", 4), "the chunk is an SDK chunk (%zu bytes)", c.size());
        Fake b;
        CHECK(b.load(c.data(), c.size()) == 1, "it loads into a second instance");
        b.settle();
        CHECK(b.eng("state") == sa, "same sound");
        CHECK(b.getPlain(idx("f1_cutoff")) == 33 && b.getPlain(idx("osc2_detune")) == 100, "same parameter values");
        CHECK(b.notes(48, 40) > 0.005f, "and it plays");
    }

    std::printf("projects saved by the released 0.9.7 build\n");
    {
        const char* files[] = {"preset0.chunk", "preset3_edited.chunk", "preset11_edited.chunk"};
        for (const char* fn : files)
        {
            std::string txt = slurp(legacyDir + "/" + fn);
            while (!txt.empty() && (txt.back() == '\n' || txt.back() == '\r')) txt.pop_back();
            Fake f;
            std::vector<char> z(txt.begin(), txt.end()); z.push_back(0);   // NUL-terminated, as the wrapper wrote it
            CHECK(f.load(z.data(), z.size()) == 1, "%s loads", fn);
            f.settle();
            CHECK(f.eng("state") == txt, "%s: the sound is restored exactly", fn);
            float pk = f.notes(48, 60);
            CHECK(pk > 0.005f, "%s: it plays (peak %.3f)", fn, pk);
            f.settle();
            std::vector<uint8_t> c = f.chunk();
            Fake g;
            CHECK(g.load(c.data(), c.size()) == 1, "%s: re-saved as an SDK chunk, it loads again", fn);
            g.settle();
            CHECK(g.eng("state") == txt, "%s: and is the same sound", fn);
        }
        Fake f; std::string st = f.eng("state");
        char junk[] = "{\"not\":\"ours\"}";
        CHECK(f.load(junk, sizeof junk) == 0, "an unknown chunk is refused");
        CHECK(f.eng("state") == st, "and changes nothing");
        std::string shortP = "P3 0102";
        CHECK(f.load(shortP.c_str(), shortP.size() + 1) == 1, "a truncated 1.x chunk does not crash");
        f.settle(); f.notes();
    }

    std::printf("favourites and the naming keyboard\n");
    {
        Fake f;
        const int favSave = idx("fav_save"), kbOpen = idx("kb_open");
        f.setPlain(idx("program"), 4); f.setPlain(idx("f1_cutoff"), 41); f.settle();
        const std::string sound = f.eng("state");
        f.tap(favSave);
        CHECK(clem_dbg_kb_open(f.e) == 1 && f.getPlain(kbOpen) == 1, "+FAV opens the keyboard");
        char nm[64]; clem_dbg_kb_name(f.e, nm, sizeof nm);
        CHECK(std::strlen(nm) > 0, "it starts with the sound's own name '%s'", nm);
        for (int i = 0; i < 20; ++i) f.tap(idx("kb_bksp"));
        clem_dbg_kb_name(f.e, nm, sizeof nm);
        CHECK(nm[0] == 0, "delete clears the name");
        const char* word = "ZETA 9";
        for (const char* c = word; *c; ++c)
        {
            if (*c == ' ') { f.tap(idx("kb_space")); continue; }
            char key[16]; std::snprintf(key, sizeof key, "kb_%c", *c >= 'A' && *c <= 'Z' ? *c - 'A' + 'a' : *c);
            f.tap(idx(key));
        }
        clem_dbg_kb_name(f.e, nm, sizeof nm);
        CHECK(!std::strcmp(nm, "Zeta 9"), "typed name '%s' (capitals at the start and after a space)", nm);
        char txt[64] = ""; f.e->dispatcher(f.e, effGetParamDisplay, idx("fav_name"), 0, txt, 0);
        CHECK(!std::strcmp(txt, "Zeta 9_"), "the name entry shows '%s'", txt);
        f.tap(idx("kb_save"));
        CHECK(clem_dbg_kb_open(f.e) == 0 && clem_dbg_fav_count(f.e) == 1, "SAVE stores it and closes the keyboard");
        clem_dbg_fav_name(f.e, 0, nm, sizeof nm);
        CHECK(!std::strcmp(nm, "Zeta 9"), "slot 1 is called '%s'", nm);
        f.e->dispatcher(f.e, effGetProgramNameIndexed, 1, 0, nm, 0);
        CHECK(!std::strcmp(nm, "1 Zeta 9"), "the PRESET menu lists '%s'", nm);
        CHECK(slurp(scratch + "/favourites.dat").size() == 8 + 64 * 257, "favourites.dat written (%zu bytes)", slurp(scratch + "/favourites.dat").size());
        // pick another sound, then the favourite
        f.setPlain(idx("program"), 9); f.setPlain(idx("f1_cutoff"), 90); f.settle();
        CHECK(f.eng("state") != sound, "(another sound is loaded)");
        std::this_thread::sleep_for(std::chrono::milliseconds(2100));   // the host re-pick right after a load is ignored for 2 s; this is not one
        f.e->dispatcher(f.e, effSetProgram, 0, 1, nullptr, 0); f.settle();
        CHECK(f.getPlain(idx("f1_cutoff")) == 41, "picking favourite 1 brings back the edited sound (cutoff %d)", f.getPlain(idx("f1_cutoff")));
        std::string pn = f.param_text(idx("patch_name"));
        CHECK(pn == "Zeta 9", "and its name '%s'", pn.c_str());
        // a second instance in the same folder sees the file
        Fake g;
        g.e->dispatcher(g.e, effGetProgramNameIndexed, 1, 0, nm, 0);
        CHECK(!std::strcmp(nm, "1 Zeta 9"), "a new instance lists '%s' too", nm);
        // delete: the favourite picked from the PRESET menu
        f.setPlain(idx("program"), 2); f.settle();
        f.e->dispatcher(f.e, effSetProgram, 0, 1, nullptr, 0); f.settle();
        f.tap(idx("fav_delete"));
        CHECK(clem_dbg_fav_count(f.e) == 0, "delete removes it");
        f.e->dispatcher(f.e, effGetProgramNameIndexed, 1, 0, nm, 0);
        CHECK(!std::strcmp(nm, "1 --"), "and the menu shows '%s'", nm);
        // cancel keeps nothing
        f.tap(favSave); f.tap(idx("kb_cancel"));
        CHECK(clem_dbg_kb_open(f.e) == 0 && clem_dbg_fav_count(f.e) == 0, "CANCEL saves nothing");
        // 17th character is refused; fill all 64 slots, the 65th is refused
        f.tap(favSave); for (int i = 0; i < 20; ++i) f.tap(idx("kb_bksp"));
        for (int i = 0; i < 20; ++i) { f.e->setParameter(f.e, idx("kb_x"), 1.0f); f.settle(); std::this_thread::sleep_for(std::chrono::milliseconds(260)); }
        clem_dbg_kb_name(f.e, nm, sizeof nm);
        CHECK(std::strlen(nm) == 16, "a name stops at 16 characters (%zu)", std::strlen(nm));
        f.tap(idx("kb_cancel"));
    }
    std::remove((scratch + "/favourites.dat").c_str());

    std::printf("envelope pictures\n");
    {
        Fake f;
        auto col = [&](const char* pre, int i) { char k[16]; std::snprintf(k, sizeof k, "%s_%02d", pre, i); return f.getPlain(idx(k)); };
        const int t[8] = {8, 30, 42, 24, 36, 50, 32, 32}, l[8] = {127, 60, 96, 48, 70, 0, 64, 0};
        for (int i = 0; i < 8; ++i) { char k[16]; std::snprintf(k, sizeof k, "wenv_t%d", i + 1); f.setPlain(idx(k), t[i]); std::snprintf(k, sizeof k, "wenv_l%d", i + 1); f.setPlain(idx(k), l[i]); }
        f.setPlain(idx("wenv_on_loop_end"), 3); f.setPlain(idx("wenv_off_loop_end"), 5); f.setPlain(idx("wenv_on_loop"), 1); f.setPlain(idx("wenv_on_loop_start"), 1);
        f.settle();
        auto summary = [&](std::string& stages, int& held, int& loops, int& used, int& peak) {
            stages.clear(); held = loops = used = peak = 0;
            for (int i = 0; i < kGraphCols; ++i) { int m = col("wm", i), c = col("wg", i); if (c) used++; peak = std::max(peak, c);
                if (m == 1 || m == 19) held++; if (m >= 10) loops++; if ((m >= 2 && m <= 9) || (m >= 11 && m <= 18)) stages += (char)('0' + (m >= 11 ? m - 10 : m - 1)); }
        };
        std::string st; int held, loops, used, peak; summary(st, held, loops, used, peak);
        CHECK(st == "123456", "stages 1-4 (held after 4), release 5-6; 7 and 8 are not drawn ('%s')", st.c_str());
        CHECK(held > 3 && loops > 5 && used == kGraphCols && peak == kWaveLevels, "held %d, loop %d, columns %d, peak %d", held, loops, used, peak);
        const int before = col("wg", 1);
        f.setPlain(idx("wenv_l1"), 20); f.settle();
        CHECK(col("wg", 1) < before, "a lower Level 1 lowers its column (%d -> %d)", before, col("wg", 1));
        f.setPlain(idx("wenv_on_loop"), 0); f.settle(); summary(st, held, loops, used, peak);
        CHECK(loops == 0, "no loop bar with the loop off (%d)", loops);
        bool freeOk = true; for (int i = 0; i < kGraphCols; ++i) if (col("fg", i) < 1) freeOk = false;
        CHECK(freeOk, "the free envelope fills its picture");
        f.e->setParameter(f.e, idx("wg_00"), 1.0f); f.settle();
        CHECK(col("wg", 0) < kWaveLevels, "a host write to a column is overwritten");
        std::vector<uint8_t> c = f.chunk(); Fake g; g.load(c.data(), c.size()); g.settle();
        bool same = true; for (int i = 0; i < kGraphCols; ++i) { char k[16]; std::snprintf(k, sizeof k, "wg_%02d", i); if (g.getPlain(idx(k)) != col("wg", i)) same = false; }
        CHECK(same, "a reloaded project shows the same picture");
        // sample values for the skin preview
        f.setPlain(idx("wenv_on_loop"), 1); f.setPlain(idx("wenv_l1"), 127); f.settle();
        FILE* js = std::fopen("build/t/graph_sample.json", "w");
        if (js) { std::fprintf(js, "{"); bool first = true; for (const char* pre : {"wg", "wm", "fg", "fm"}) for (int i = 0; i < kGraphCols; ++i) { std::fprintf(js, "%s\"%s_%02d\": %d", first ? "" : ",", pre, i, col(pre, i)); first = false; } std::fprintf(js, "}"); std::fclose(js); }
    }

    std::printf("RANDOM\n");
    {
        Fake f;
        int changed = 0, played = 0; std::string last = f.eng("state");
        for (int i = 0; i < 12; ++i)
        {
            f.tap(idx("rand_sound"));
            std::string s = f.eng("state");
            if (s != last) changed++;
            last = s;
            if (f.notes(48, 40) > 0.003f) played++;
        }
        CHECK(changed >= 9, "RANDOM picks a different sound (%d of 12)", changed);
        CHECK(played >= 9, "and the sounds play (%d of 12)", played);
        CHECK(f.getPlain(idx("rand_sound")) == 0, "the button falls back to 0");
    }

    std::printf("fuzz: random parameter writes, MIDI and chunks\n");
    {
        Fake f;
        std::mt19937 rng(1234);
        const int n = f.e->numParams;
        int bad = 0;
        for (int i = 0; i < 3000; ++i)
        {
            const int p = (int)(rng() % (unsigned)n);
            const char* k = paramSpecs()[(size_t)p].key;
            if (!std::strncmp(k, "kb_", 3) || !std::strncmp(k, "fav_", 4)) continue;   // slow file / keyboard paths: covered above
            f.e->setParameter(f.e, p, (rng() % 1000) / 999.0f);
            uint8_t m[6] = {0x90, (uint8_t)(36 + rng() % 48), 100, 0x80, (uint8_t)(36 + rng() % 48), 0};
            if (f.block(m, (rng() & 3) == 0 ? 2 : 0) < 0) bad++;
            if ((i % 400) == 399) { clem_dbg_settle(f.e); std::vector<uint8_t> c = f.chunk(); Fake g; g.load(c.data(), c.size()); if (g.block() < 0) bad++; }
        }
        clem_dbg_settle(f.e);
        CHECK(bad == 0, "no NaN or inf in 3000 random writes (%d)", bad);
    }

    std::remove((scratch + "/favourites.dat").c_str());
    std::printf(g_fail ? "FAILED: %d checks\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
