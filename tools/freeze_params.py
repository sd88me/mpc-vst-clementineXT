#!/usr/bin/env python3
"""Parameter identity of the released build (clementine-xt 0.9.7).

The released wrapper build exposes 334 VST parameters: the 261 engine parameters of vst/params.json (frozen in vst/params.lock)
followed by 73 popup "<key>__open" flags that the wrapper appended for the layout's pick-lists. A saved project refers to
them by index, so the SDK build keeps all 334 in this order (the flags become inert, hidden, non-automatable) and appends
anything new after them.

  freeze_params.py --write   write ./params.lock from vst/params.json + the popup flags (needs vst/build/params.h from
                             `python3 <mpc-vst-plugins>/tools/gen_vst.py vst/vst.json --params-h` on the release)
  freeze_params.py           check: the lock starts with the engine keys in the same order
"""
import json, os, re, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def engine_keys():
    return [p["key"] for p in json.load(open(os.path.join(HERE, "vst/params.json")))["params"]]

def popup_keys():
    out = []
    body = open(os.path.join(HERE, "vst/build/params.h")).read().split("PARAMS[] = {")[1].split("};")[0]
    for line in body.splitlines():
        m = re.match(r'\s*\{"([^"]+)", "', line)
        if m: out.append(m.group(1))
    return out[len(engine_keys()):]

def lock():
    return open(os.path.join(HERE, "params.lock")).read().split()

def main():
    eng = engine_keys()
    if "--write" in sys.argv:
        keys = eng + popup_keys()
        assert all(k.endswith("__open") for k in keys[len(eng):]) and len(keys) == len(set(keys)), "unexpected popup keys"
        open(os.path.join(HERE, "params.lock"), "w").write("\n".join(keys) + "\n")
        print("params.lock: %d keys (%d engine + %d popup flags)" % (len(keys), len(eng), len(keys) - len(eng)))
        return
    lk = lock()
    if lk[:len(eng)] != eng:
        i = next(i for i, (a, b) in enumerate(zip(lk, eng)) if a != b)
        sys.exit("FROZEN ORDER BROKEN at %d: lock %r, params.json %r" % (i, lk[i], eng[i]))
    print("ok: %d locked, %d engine keys in the same order" % (len(lk), len(eng)))

if __name__ == "__main__":
    main()
