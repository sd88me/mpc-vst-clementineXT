#!/usr/bin/env python3
"""Generate src/params_gen.h: the SDK build's parameter table, in params.lock order (index = VST parameter number).

Source of truth: vst/params.json (the 261 engine parameters, behaviour flags) + params.lock (all 334 released keys in order; the last 73
are the 1.x wrapper's popup flags "<key>__open", kept as inert reserved slots). Keys the lock does not know are APPENDED here, after the
lock's last key, and must be added to params.lock by hand (`tools/freeze_params.py --write` is for the 1.x release only): the build fails
until the lock matches, so the order can never change by accident.

    python3 tools/gen_sdk_params.py [--check]
"""
import json, os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KB_CHARS = "1234567890QWERTYUIOPASDFGHJKLZXCVBNM-"   # character keys of the naming keyboard, then space, delete, shift, cancel, save
FLAGS = {"mom": "kMomentary", "text": "kText", "local": "kLocal", "res": "kReserved", "noauto": "kNoAuto", "graph": "kGraph"}
N_POPUPS = sum(1 for k in open(os.path.join(ROOT, "params.lock")).read().split() if k.endswith("__open"))
# Parameters added by the SDK build, after the 1.x ones. (key, name, min, max, default, flags)
APPENDED = [
    ("ui_open", "Open List", 0, N_POPUPS, 0, "local noauto"),     # the drawn pick-lists: which one is open (0 = none), k + 1 = the k-th popup flag of the lock
    ("sound_q", "Program", 0, 127, 0, "noauto"),                   # a Q-Link tick is one sound of the current bank half (the 0..255 'program' skipped every other one)
    ("fav_save", "+FAV", 0, 1, 0, "mom local noauto"),             # opens the naming keyboard on the current sound
    ("fav_delete", "Delete FAV", 0, 1, 0, "mom local noauto"),
    ("fav_text", "Favourites", 0, 0, 0, "text local noauto"),     # "n / 64 SAVED"
    ("fav_name", "Name Entry", 0, 1023, 0, "text local noauto"),   # the name being typed (the value only changes so the host re-reads the text)
    ("kb_open", "Keyboard", 0, 1, 0, "local noauto"),
] + [("kb_" + ("dash" if c == "-" else c.lower()), "Key " + c, 0, 1, 0, "mom local noauto") for c in KB_CHARS] + [
    (k, n, 0, 1, 0, "mom local noauto") for k, n in (("kb_space", "Key Space"), ("kb_bksp", "Key Delete"), ("kb_shift", "Key Shift"),
                                                    ("kb_cancel", "Key Cancel"), ("kb_save", "Key Save"))] + [
    ("rand_sound", "Random Sound", 0, 1, 0, "mom noauto"),          # a random bank and a random sound in it
]
APPENDED += [("bank_page_prev", "Bank Page <", 0, 1, 0, "mom noauto"), ("bank_page_next", "Bank Page >", 0, 1, 0, "mom noauto"),
             ("bank_page_text", "Bank Page", 0, 1023, 0, "text noauto")]   # the bank tiles' pager (12 A/B banks a page)
# The envelope pictures of the ENV tab: one hidden parameter per column (height) and per marker cell (stage number, held, loop); the plugin
# computes them from the envelope's values, the skin shows each as a film strip. Column 0 = blank.
GRAPH_COLS = 80
APPENDED += [("%s_%02d" % (k, i), "%s %d" % (n, i + 1), 0, hi, 0, "local noauto graph") for k, n, hi in
             (("wg", "Wave Graph", 80), ("wm", "Wave Mark", 19), ("fg", "Free Graph", 64), ("fm", "Free Mark", 19)) for i in range(GRAPH_COLS)]
# Names shown to the host that differ from 1.x. Ids never change. "Sound" was a text read-out that could not be automated: the automatable
# parameter is the sound number, so that is what carries the name now.
RENAME = {"program": "Sound", "patch_name": "Sound Name", "patch_text": "Sound Text", "bank_text": "Bank Text", "bank": "Bank"}

def c(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'

def row(key, name, kind, lo, hi, de, flags, choices):
    fl = " | ".join(FLAGS[f] for f in flags.split()) or "0"
    ch = "{" + ", ".join(c(x) for x in choices) + "}"
    return '    {%s, %s, ParamSpec::%s, %d, %d, %d, %s, %s},' % (c(key), c(name[:24]), kind, lo, hi, de, fl, ch)

def main():
    ps = json.load(open(os.path.join(ROOT, "vst/params.json")))["params"]
    byk = {p["key"]: p for p in ps}
    lock = open(os.path.join(ROOT, "params.lock")).read().split()
    app = [a[0] for a in APPENDED]
    n1 = len(lock) - sum(1 for k in lock if k in app)
    if [k for k in lock if k not in app] != [k for k in lock[:n1]] or lock[n1:] != [k for k in app if k in lock[n1:]]:
        sys.exit("params.lock: appended keys must come last, in the generator's order")
    engine_lock = [k for k in lock[:n1] if not k.endswith("__open")]
    popups = [k for k in lock[:n1] if k.endswith("__open")]
    if engine_lock != [p["key"] for p in ps]:
        sys.exit("FROZEN ORDER BROKEN: params.lock's engine keys differ from vst/params.json (run tools/freeze_params.py)")
    if lock[:len(engine_lock)] != engine_lock or lock[len(engine_lock):n1] != popups:
        sys.exit("params.lock: popup flags must follow the engine keys")
    missing = [k for k in app if k not in lock]
    if missing:
        sys.exit("append these keys to params.lock (in this order), then run again: %s" % " ".join(missing))
    rows = []
    for k in lock:
        if k in app:
            a = APPENDED[app.index(k)]
            rows.append(row(a[0], a[1], "Int", a[2], a[3], a[4], a[5], []))
        elif k.endswith("__open"):
            rows.append(row(k, "Open", "Int", 0, 1, 0, "res local noauto", []))
        else:
            p = byk[k]
            name = RENAME.get(k, p.get("name", k))
            fl = []
            if p.get("momentary"): fl.append("mom")
            if p.get("display") == "string": fl.append("text")
            if p.get("momentary") or p.get("display") == "string" or p.get("step_of"): fl.append("noauto")
            lo, hi = p.get("min", 0), p.get("max", 0)
            hi = 47 if k == "bank" else hi
            if k == "bank":
                hi = 47   # the bank stepper counts the XT's banks: the built-in sounds, then A and B of every file (24 files at most)
            if p.get("display") == "string" and not p.get("momentary"):
                lo, hi = 0, 1023   # a read-out's value is a counter the plugin bumps when its text changes, so the host re-reads the text
            if "options" in p:
                rows.append(row(k, name, "Choice", 0, len(p["options"]) - 1, p["default"], " ".join(fl), p["options"]))
            else:
                rows.append(row(k, name, "Int", lo, hi, p["default"], " ".join(fl), []))
    steps = {p["key"]: (p["step_of"], p["step_delta"]) for p in ps if "step_of" in p}
    out = ["/* generated by tools/gen_sdk_params.py from vst/params.json + params.lock: do not edit */",
           "#pragma once", "#include <string>", "#include <vector>", "",
           "enum ParamFlags { kMomentary = 1, kText = 2, kLocal = 4, kReserved = 8, kNoAuto = 16, kGraph = 32 };",
           "static const int kFavNameMax = 16;   // characters of a favourite's name (the engine's patch name); the skin prints it next to the keyboard",
           "static const int kGraphCols = %d, kWaveLevels = 80, kFreeLevels = 64;   // the envelope pictures (the skin reads these)" % GRAPH_COLS,
           'static const char kKbChars[] = "%s";   // the character keys from kb_1; then space, delete, shift, cancel, save' % KB_CHARS,
           "struct ParamSpec {", "    enum Kind { Int, Choice };",
           "    const char* key; const char* name; Kind kind;", "    int min, max, def; int flags; std::vector<std::string> choices;", "};", "",
           "// Built once and never freed: no static destructor runs when the MPC unloads the library.",
           "static const std::vector<ParamSpec>& paramSpecs() {", "    static const std::vector<ParamSpec>& t = *new std::vector<ParamSpec>{"]
    out += rows + ["    };", "    return t;", "}", "",
                   "struct StepSpec { const char* trigger; const char* target; int delta; };   // program_next etc.",
                   "static const StepSpec kSteps[] = {"]
    out += ['    {%s, %s, %d},' % (c(k), c(t), d) for k, (t, d) in steps.items()] + ["};", "",
            "static const int kNumEngineParams = %d;   // 1.x engine keys; the 1.x popup flags follow, then the SDK additions" % len(ps),
            ""]
    new = "\n".join(out)
    path = os.path.join(ROOT, "src/params_gen.h")
    if "--check" in sys.argv:
        sys.exit(0 if os.path.exists(path) and open(path).read() == new else "src/params_gen.h is out of date")
    open(path, "w").write(new)
    print("src/params_gen.h: %d params (%d engine, %d popup, %d appended)" % (len(rows), len(ps), len(popups), len(app)))

if __name__ == "__main__":
    main()
