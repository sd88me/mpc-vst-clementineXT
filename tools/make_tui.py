#!/usr/bin/env python3
"""Clementine-XT 2's native MPC skin: skins/TUI.json + skins/Q-Links.json + the PNGs they use (docs/SDK-PORTING.md; the structure of
Xenia's and Welle's tools/make_tui.py: the two are the same synth family, so the widgets, display and keyboard code is Xenia's).

The pages are the 1.x pages (vst/layout.conf: the same panels, controls and names) drawn here at the MPC's 1280 x 628 on the 1.x orange
chassis with native widgets over the art. Changes from 1.x: PLAY is one olive LCD (bank | sound, the four Play sources and values) with the
Play knobs under it, RANDOM and the favourite keys; SOUNDS has the bank and sound tiles with the same display on top; Q-Links are blocks of
four (one outlined block per printed row of controls, at most four blocks per sub-tab, more blocks -> sub-tabs with the same art).
Popups become drawn pick-lists on ONE ui_open parameter (value k + 1 = the k-th popup flag of params.lock).
    python3 tools/make_tui.py              # -> skins/   (build-sdk.sh copies it to Plugin Skins/)
    python3 tools/make_tui.py --preview    # also docs/skin-preview/<tab>.png, composed offline (Titillium at the MPC's text scale)"""
import hashlib, json, os, re, shutil, sys
import knob_art as K
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.environ.get("CLEM_SKIN_OUT", os.path.join(ROOT, "skins"))
PREVIEW = os.path.join(ROOT, "docs", "skin-preview")
LIB = os.path.join(ROOT, "tools", "fonts")
TIT = os.path.join(LIB, "TitilliumWeb-SemiBold.ttf")
TIT_B = os.path.join(LIB, "TitilliumWeb-Bold.ttf")
LOGO = os.path.join(ROOT, "skin-src", "logo-plate.png")
LOCK = [l.strip() for l in open(os.path.join(ROOT, "params.lock")) if l.strip()]
PARAMS = {p["key"]: p for p in json.load(open(os.path.join(ROOT, "vst", "params.json")))["params"]}
POPUPS = [k[:-len("__open")] for k in LOCK if k.endswith("__open")]
UI_INDEX = LOCK.index("ui_open")
UI_STEPS = len(POPUPS) + 1                           # 0 closed, k + 1 = pick-list k
TUI_PX = 0.66                                        # a Label draws its text at about 0.66 x its height (Crate Digger, on the device)
GESTURE = "Instant"
THEME = "classic"


def PI(key):
    return LOCK.index(key)


def P(key):
    return "Parameter %d" % PI(key)


def T(classic, shadow=None):
    return classic


# ---- colours: the 1.x skin's (vst/layout.header.conf, sampled from the released pages) -------------------------------------
INK = (23, 63, 53)            # captions: the dark green print on the orange
BG = (236, 118, 0)
PANEL = (246, 136, 14)       # a touch lighter than the page: the 1.x panel was darker (216, 109, 10) and read as brown
EDGE = (66, 81, 160)
BLUE = (29, 62, 175)          # panel titles
BLUE_HI = (59, 100, 220)
LCD = (159, 174, 98)          # the olive LCD
LCD_CELL = (149, 165, 90)
LCD_EDGE = (121, 127, 87)
LCD_INK = (31, 36, 20)
BEZEL = (184, 40, 29)
BEZEL_DK = (122, 24, 16)
DARK = (31, 36, 20)
WHITE = (255, 255, 255)
XT_INK = (22, 26, 8)
TEAL = (46, 176, 184)


def definitions():
    def knob_def(strip, size, frames=101):
        return component([
            entry("focus", "Focus", FOCUS, "-6 -6 %d %d" % (size + 12, size + 12), visible="WhenFocussed"),
            entry("knob", "Knob", {"version": 3, "knobType": "FilmStrip", "filmStrip": strip, "numFrames": frames, "invert": False,
                                   "dragOrientation": "Vertical", "handleName": "Data"}, "0 0 %d %d" % (size, size)),
        ], actions=[act("Mouse Down", "Q-Link"), act("Double Click", "Show Overlay", "knob overlay"), act("Enter Pressed", "Show Overlay", "knob overlay")])
    knob_overlay = component([entry("overlay", "KnobOverlay", Obj(
        ("version", 2), ("version", 1),
        ("actions", [{"version": 1, "onAction": "Focus Lost", "handler": "Focus Lost", "handleName": "Focus Lost", "additionalData": ""}]),
        ("overlayType", "Knob With Header"), ("scaleType", "Linear"), ("polarityType", "Unipolar"),
        ("showMinusSign", True), ("handleName", "Data")), "0 0 1280 800", focus="Yes")], ignore=True)
    out = [{"key": "knob overlay", "value": knob_overlay}]
    for s in KNOB_SIZES:
        out.append({"key": "xknob%d" % s, "value": knob_def("knob_%d.png" % s, s)})
    # LCD fields: an invisible value slider over the live bank / sound name, so the data wheel, a Q-Link or a drag steps it
    for w, h in sorted(FIELDS):
        ts = {"version": 1, "font": {"version": 1, "name": "Roboto", "style": "Regular", "height": 20.0}, "colour": "00000000",
              "justification": "horizontallyCentred verticallyCentred", "case": "Original"}
        out.append({"key": "lcdfield%dx%d" % (w, h), "value": component([
            entry("focus", "Focus", FOCUS, "0 0 %d %d" % (w, h), visible="WhenFocussed"),
            entry("field", "Knob", {"version": 4, "knobType": "ValueSlider", "textStyle": ts, "dragOrientation": "Horizontal",
                                    "handleName": "Data"}, "0 0 %d %d" % (w, h)),
        ], actions=[act("Mouse Down", "Q-Link")])})
    return out


KNOB_SIZES = (64, 76, 80, 88, 96, 104)
R_SIZE = {23: 64, 24: 64, 28: 76, 30: 80}
BIG = 104                      # Play 1-4 on PLAY
FOCUS = {"version": 1, "backgroundColour": "00000000", "outlineColour": "ff1676b2", "backgroundInset": 4.0, "outlineThickness": 2.0}
FIELDS = set()                                         # (w, h) of every LCD field drawn (display_row)
FIELD_KEY = {"bank_text": "bank", "patch_text": "sound_q"}   # the value a name's field steps (sound_q: one tick, one sound)
class Obj:
    def __init__(self, *pairs):
        self.pairs = list(pairs)


def dump(v, ind=0):
    sp = "  " * ind
    pairs = v.pairs if hasattr(v, "pairs") else list(v.items()) if isinstance(v, dict) else None
    if pairs is not None:
        if not pairs:
            return "{}"
        return "{\n%s\n%s}" % (",\n".join("%s  %s: %s" % (sp, dump(k), dump(x, ind + 1)) for k, x in pairs), sp)
    if isinstance(v, list):
        return "[]" if not v else "[\n%s\n%s]" % (",\n".join(sp + "  " + dump(x, ind + 1) for x in v), sp)
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, (int, float)):
        return repr(v) if isinstance(v, float) else str(v)
    return '"%s"' % str(v).replace("\\", "\\\\").replace('"', '\\"')


def bounds(b, focus="No", ind=None):
    d = {"version": 2 if ind else 1, "acceptsHWFocus": focus, "showWhenDataModelInvalid": "Show", "whenVisible": "Always",
         "boundsType": "Absolute", "bounds": b}
    if ind:
        d["additionalInvalidatingHandles"] = ind
    return d


def entry(name, typ, data, b, remap=None, focus="No", ind=None, visible=None):
    e = {"version": 2, "componentData": {"version": 1, "name": name, "type": typ, "data": data},
         "handle remapping": {"version": 1, "map": [{"key": "Data", "value": remap}] if remap else []},
         "bounds": bounds(b, focus, ind)}
    if visible:
        e["bounds"]["whenVisible"] = visible
    return e


def bg(colour="0", image=""):
    return {"version": 1, "focussed": {"version": 1, "colour": colour, "image": image}, "unfocussed": {"version": 1, "colour": colour, "image": image}}


def component(children, actions=None, ignore=False, background=None):
    return {"version": 2, "actions": actions or [], "backgroundData": background or bg(), "ignoreMousePresses": ignore,
            "disableCoarseDataWheel": False, "componentsData": children}


def act(on, handler, extra=""):
    return {"version": 1, "onAction": on, "handler": handler, "handleName": "Data", "additionalData": extra}


def text_style(h, colour, just="horizontallyCentred verticallyCentred", style="SemiBold"):
    return {"version": 1, "font": {"version": 1, "name": "Titillium Web", "style": style, "height": float(h)}, "colour": colour,
            "justification": just, "case": "Original"}


def label(b, key, h=20, colour=None, just="horizontallyCentred verticallyCentred", style="SemiBold"):
    colour = colour or T("ff26160a", "ffdcdcd6")   # value print on the panel: dark on orange, light grey on black
    return entry("label", "Label", {"version": 1, "textStyle": text_style(h, colour, just, style), "type": "Value", "handleName": "Data"}, b, P(key))


_fonts = {}


def F(size, path=None):
    path = path or os.path.join(LIB, "LiberationSans-Bold.ttf")
    if (size, path) not in _fonts:
        _fonts[(size, path)] = ImageFont.truetype(path, size)
    return _fonts[(size, path)]


def save(im, name):
    if THEME == "shadow":
        name = "dk_" + name    # the Shadow pass's own copy of every image it makes
    im.save(os.path.join(OUT, name))
    return name


def lcd_box(d, x0, y0, x1, y1, r=3):
    """The 1.x olive LCD field: a darker edge, the cell colour, a fine dot grid."""
    d.rounded_rectangle((x0, y0, x1, y1), r, fill=LCD_EDGE)
    d.rounded_rectangle((x0 + 2, y0 + 2, x1 - 2, y1 - 2), r, fill=LCD)
    for y in range(int(y0) + 5, int(y1) - 3, 3):
        for x in range(int(x0) + 5, int(x1) - 3, 3):
            d.point((x, y), fill=LCD_CELL)


def popup_box(d, cx, cy, w, h):
    lcd_box(d, cx - w // 2, cy - h // 2, cx + w // 2, cy + h // 2)
    ax = cx + w // 2 - 20
    d.polygon([(ax - 8, cy - 4), (ax + 8, cy - 4), (ax, cy + 5)], fill=LCD_INK)


def key_image(w, h, caption, lit, size=17):
    """A blue Xenia key (PANIC, INIT PATCH, +FAV ...): lit = the brighter blue."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 2, w - 1, h - 1), 4, fill=(18, 18, 18))
    d.rounded_rectangle((0, 0, w - 1, h - 3), 4, fill=(110, 110, 110) if lit else (78, 78, 78))
    d.line((4, 1, w - 5, 1), fill=(130, 130, 130) if lit else (104, 104, 104))
    d.text((w // 2, h // 2 - 1), caption, font=F(size), fill=WHITE, anchor="mm")
    return im


def toggle_image(lit):
    """The 1.x switch: a dark pill, the blue dot on the right when on, a grey one on the left when off."""
    w, h = 56, 30
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, w - 1, h - 1), h // 2, fill=DARK, outline=(12, 14, 8), width=2)
    cx = w - h // 2 if lit else h // 2
    d.ellipse((cx - 10, h // 2 - 10, cx + 10, h // 2 + 10), fill=BLUE_HI if lit else (108, 100, 112))
    return im


def arrow_image(w, h, direction, lit):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    cx, cy, s = w // 2, h // 2, 10
    tip, base = cx + direction * s * 0.7, cx - direction * s * 0.7
    d.polygon([(tip, cy), (base, cy - s), (base, cy + s)], fill=WHITE if lit else LCD)
    return im


def list_key(w, h, caption, lit, size=15):
    """A pick-list row: an olive cell, lit = the current choice (blue, white text)."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    if lit:
        d.rounded_rectangle((0, 0, w - 1, h - 1), 3, fill=LCD_INK, outline=LCD, width=2)   # LCD inverse: the current choice
    else:
        d.rounded_rectangle((0, 0, w - 1, h - 1), 3, fill=LCD, outline=LCD_EDGE, width=1)
    f = F(size, TIT_B)
    while f.getlength(caption) > w - 10 and size > 10:
        size -= 1
        f = F(size, TIT_B)
    d.text((w // 2, h // 2), caption, font=f, fill=(198, 222, 86) if lit else LCD_INK, anchor="mm")
    return im


CLEAR = "clear.png"


class Page:
    def __init__(self, name, fn, sub=0):
        self.name, self.fn, self.sub = name, fn, sub
        self.kids, self.groups, self.qrows = [], [], []

    def tab(self, bgfile):
        kids = [entry("bg", "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": bgfile}, "0 0 1280 628")] + self.kids
        return {"version": 1, "tabName": self.name, "fnKeyIndex": self.fn, "fnKeySubIndex": self.sub,
                "componentDefinition": component(kids, background=bg("ffe07400")), "qlinkBoundsData": self.groups}

    def qgroup(self, rect, keys):
        self.groups.append("%d %d %d %d" % (rect[0], rect[1], rect[2] - rect[0], rect[3] - rect[1]))
        self.qrows.append(keys)


def button(kids, key, b, on, off, bid=1, n=1, name=None):
    kids.append(entry(name or key, "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": bid, "numButtonsInGroup": n,
                                              "handleName": "Data", "gestureBehaviour": GESTURE}, b, remap=P(key)))


def round_key_image(w, h, caption, lit, r, size):
    """An XT panel key: a round cap in the knob colour, a small red LED up to its right (lit while held), the caption printed under it."""
    S = 4
    im = Image.new("RGBA", (w * S, h * S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    cx, cy = w * S // 2, (r + 9) * S       # room above the cap for the LED (up and right of it)
    d.ellipse((cx - r * S + 2 * S, cy - r * S + 4 * S, cx + r * S + 2 * S, cy + r * S + 4 * S), fill=(60, 20, 0, 110))   # shadow
    d.ellipse((cx - r * S, cy - r * S, cx + r * S, cy + r * S), fill=(22, 22, 22, 255))                                  # skirt
    for i in range(r * S - 3 * S, 0, -S):        # the cap: lit from the upper left like the knobs
        t = i / (r * S)
        g = int(58 + (1 - t) * 44) - (8 if lit else 0)
        o = int((1 - t) * 0.35 * r * S)
        d.ellipse((cx - i - o, cy - i - o, cx + i - o, cy + i - o), fill=(g, g, g, 255))
    lx, ly, lr = cx + int(r * 0.95 * S), cy - int(r * 0.95 * S), 5 * S
    if lit:
        glow = Image.new("RGBA", im.size, (0, 0, 0, 0))
        ImageDraw.Draw(glow).ellipse((lx - 3 * lr, ly - 3 * lr, lx + 3 * lr, ly + 3 * lr), fill=(255, 60, 30, 150))
        im.alpha_composite(glow.filter(ImageFilter.GaussianBlur(4 * S)))
        d = ImageDraw.Draw(im)
    d.ellipse((lx - lr - S, ly - lr - S, lx + lr + S, ly + lr + S), fill=(40, 14, 8, 255))
    d.ellipse((lx - lr, ly - lr, lx + lr, ly + lr), fill=(255, 64, 40, 255) if lit else (120, 30, 22, 255))
    d.ellipse((lx - lr // 2 - S, ly - lr // 2 - S, lx, ly), fill=(255, 190, 170, 255) if lit else (160, 70, 60, 255))
    im = im.resize((w, h), Image.LANCZOS)
    lines = caption.split("\n")
    for i, ln in enumerate(lines):         # one caption line, or two (SHADOW / EDITION) stacked under the cap
        ImageDraw.Draw(im).text((w // 2, h - size // 2 - 2 - (len(lines) - 1 - i) * (size + 1)), ln, font=F(size),
                                fill=T(INK, (220, 220, 214)) + (255,), anchor="mm")
    return im


def key_button(kids, key, cx, cy, caption, w=108, h=84, r=22, size=15):
    """A momentary XT panel key centred on (cx, cy): cap, LED and caption in one image (on = held)."""
    tag = "rkey_%s_%dx%d" % (key, w, h)
    on = save(round_key_image(w, h, caption, True, r, size), tag + "_on.png")
    off = save(round_key_image(w, h, caption, False, r, size), tag + "_off.png")
    button(kids, key, "%d %d %d %d" % (cx - w // 2, cy - h // 2, w, h), on, off)


PICK_DEFS = {}


def pick_panel(key, opts):
    """A drawn pick-list for the choice `key`: a panel with one radio Button per option (text baked in) and a close key, shown only
    while ui_open == its popup index + 1. Shared per option list. Centred on the page; columns grow to fit the height."""
    n = POPUPS.index(key)
    hdr, gap = 46, 4
    ch = 44 if len(opts) <= 24 else 40 if len(opts) <= 40 else 34
    rows_max = (600 - hdr - 16) // (ch + gap)
    cols = 1 if len(opts) <= 8 else max(2, -(-len(opts) // rows_max))
    cols = max(cols, 3) if len(opts) > 12 else cols
    rows = -(-len(opts) // cols)
    cw = 260 if cols == 1 else min(236, (1240 - 16) // cols - gap)
    pw, ph = cols * (cw + gap) + gap + 12, hdr + rows * (ch + gap) + gap + 10
    ck = T("list", "dklist") + "_%d_%s" % (len(opts), hashlib.md5("|".join(opts).encode()).hexdigest()[:8])
    if ck not in PICK_DEFS:
        im = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        d.rounded_rectangle((0, 0, pw - 1, ph - 1), 8, fill=T((96, 100, 176), (60, 104, 122)))     # the lens glass of the skin: a thin rim,
        d.rounded_rectangle((2, 2, pw - 3, ph - 3), 7, fill=T((160, 166, 240), (142, 198, 214)))  # periwinkle (Classic) / cyan (Shadow)
        d.text((16, hdr // 2 + 1), "SELECT", font=F(19, os.path.join(LIB, "LiberationSans-BoldItalic.ttf")), fill=T((30, 32, 84), (16, 52, 66)), anchor="lm")
        kids = [entry("panel", "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": save(im, ck + "_bg.png")}, "0 0 %d %d" % (pw, ph))]
        size = 16 if cw >= 200 else 14
        for i, o in enumerate(opts):
            r, c = i % rows, i // rows                 # down the columns
            on = save(list_key(cw, ch, o, True, size), "%s_%d_on.png" % (ck, i))
            off = save(list_key(cw, ch, o, False, size), "%s_%d_off.png" % (ck, i))
            kids.append(entry("opt %d" % i, "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": i, "numButtonsInGroup": len(opts),
                                                        "handleName": "Data", "gestureBehaviour": GESTURE},
                              "%d %d %d %d" % (8 + gap + c * (cw + gap), hdr + r * (ch + gap), cw, ch)))
        xon = save(key_image(56, 34, "X", True, 18), "x_on.png")
        xoff = save(key_image(56, 34, "X", False, 18), "x_off.png")
        kids.append(entry("close", "Button", {"version": 2, "onImage": xon, "offImage": xoff, "buttonId": 0, "numButtonsInGroup": UI_STEPS,
                                              "handleName": "Data", "gestureBehaviour": GESTURE}, "%d 6 56 34" % (pw - 66), remap=P("ui_open")))
        PICK_DEFS[ck] = (pw, ph, component(kids))
    pw, ph, _ = PICK_DEFS[ck]
    x, y = (1280 - pw) // 2, max(4, (628 - ph) // 2)
    return entry("list " + key, ck, {"version": 1, "handleName": "Data"}, "%d %d %d %d" % (x, y, pw, ph), remap=P(key),
                 ind=["IndexedEnabling/%d/%d/Parameter %d" % (n + 1, UI_STEPS, UI_INDEX)])


KB_ROWS = [("1234567890", ["kb_bksp"]), ("QWERTYUIOP", []), ("ASDFGHJKL-", []), ("ZXCVBNM", ["kb_space"])]


def kb_cap(w, h, text, lit):
    """a key of the naming keyboard: an LCD-green cap with a dark rim; lit (held) = inverse"""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 3, w - 1, h - 1), 7, fill=(30, 26, 20, 255))
    if lit:
        d.rounded_rectangle((0, 3, w - 1, h - 1), 7, fill=LCD_INK + (255,), outline=LCD + (255,), width=2)
    else:
        d.rounded_rectangle((0, 0, w - 1, h - 5), 7, fill=LCD + (255,), outline=LCD_EDGE + (255,), width=2)
    f = F(26, TIT_B)
    while f.size > 12 and f.getlength(text) > w - 12:
        f = F(f.size - 1, TIT_B)
    d.text((w // 2, (h - 2) // 2 + (2 if lit else 0)), text, font=f, fill=(LCD if lit else LCD_INK) + (255,), anchor="mm")
    return im


def keyboard(kids):
    """The naming keyboard for +FAV (Vavra's / Profit-5's): a full-page panel, the name being typed, 42 keys; shown while kb_open = 1,
    over everything else on the page (added last)."""
    ind = ["IndexedEnabling/1/2/Parameter %d" % LOCK.index("kb_open")]
    im = Image.new("RGB", (1280, 628), T((255, 142, 10), (50, 51, 53)))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((20, 8, 1260, 620), 12, fill=T((48, 150, 168), (34, 108, 116)))
    d.text((52, 52), "FAVOURITE NAME", font=F(24, TIT_B), fill=(255, 255, 255), anchor="lm")
    d.rounded_rectangle((300, 24, 1232, 80), 7, fill=(40, 44, 30))
    display(d, 304, 28, 1228, 76)
    max_chars = int(re.search(r"kFavNameMax = (\d+)", open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../src/params_gen.h")).read()).group(1))   # the limit the plugin enforces
    d.text((1218, 52), "MAX %d CHARS" % max_chars, font=F(16, TIT_B), fill=(90, 100, 60), anchor="rm")
    kids.append(entry("kb panel", "Image", {"version": 2, "imageType": "Regular", "colour": "0", "image": save(im, "kb_panel.png")},
                      "0 0 1280 628", ind=ind))
    kids.append(entry("kb name", "Label", {"version": 1, "textStyle": text_style(42, "ff161a08", "left verticallyCentred", "Bold"),
                                           "type": "Value", "handleName": "Data"}, "316 24 900 56", P("fav_name"), ind=ind))
    kw, kh, gap, x0, y0 = 98, 84, 8, 64, 100

    def kbkey(k, cap, x, y, w):
        on = save(kb_cap(w, kh, cap, True), "kb_%s_%d_on.png" % (k, w))
        off = save(kb_cap(w, kh, cap, False), "kb_%s_%d_off.png" % (k, w))
        kids.append(entry(k, "Button", {"version": 2, "onImage": on, "offImage": off, "buttonId": 1, "numButtonsInGroup": 1,
                                        "handleName": "Data", "gestureBehaviour": GESTURE}, "%d %d %d %d" % (x, y, w, kh), remap=P(k), ind=ind))
    for r, (chars, extra) in enumerate(KB_ROWS):
        y = y0 + r * (kh + gap)
        x = x0 + r * 30
        for c in chars:
            kbkey("kb_" + ("dash" if c == "-" else c.lower()), c, x, y, kw)
            x += kw + gap
        for k in extra:
            kbkey(k, {"kb_bksp": "DELETE", "kb_space": "SPACE"}[k], x, y, 1216 - x)
    y = y0 + 4 * (kh + gap)
    kbkey("kb_shift", "SHIFT", x0, y, 220)
    kbkey("kb_cancel", "CANCEL", 640 - 130, y, 260)
    kbkey("kb_save", "SAVE", 1216 - 260, y, 260)


def stepper(d, kids, cx, cy, w, h, get, prev, nxt):
    """An LCD field with an arrow key either side (the header of PLAY and BANKS)."""
    aw = 40
    lcd_box(d, cx - w // 2 + aw, cy - h // 2, cx + w // 2 - aw, cy + h // 2)
    kids.append(label("%d %d %d %d" % (cx - w // 2 + aw + 12, cy - h // 2, w - 2 * aw - 24, h), get, 22, "ff161a08", "left verticallyCentred"))
    for k, bx, dr in ((prev, cx - w // 2, -1), (nxt, cx + w // 2 - aw, 1)):
        button(kids, k, "%d %d %d %d" % (bx, cy - h // 2, aw, h), save(arrow_image(aw, h, dr, True), "arrow_%d_on.png" % dr),
               save(arrow_image(aw, h, dr, False), "arrow_%d_off.png" % dr))


def display(d, x0, y0, x1, y1):
    """A large backlit LCD (static art): a dark glass edge, a top inner shadow, the 1.x olive with its dot grid."""
    for y in range(y0, y1 + 1):                                                   # backlit: brighter in the middle
        t = abs((y - y0) / max(1, y1 - y0) - 0.45) * 2
        d.line((x0, y, x1, y), fill=(int(198 - 40 * t), int(222 - 40 * t), int(86 - 34 * t)))
    for x in range(x0 + 4, x1 - 3, 12):                                           # the character cells of the 2 x 40 LCD
        d.line((x, y0 + 4, x, y1 - 4), fill=(176, 200, 66))
    for i, c in enumerate(((96, 112, 30), (126, 146, 44), (156, 178, 58))):       # the glass shadow under the frame
        d.line((x0 + 1, y0 + 1 + i, x1 - 1, y0 + 1 + i), fill=c)


def hit_zone(kids, key, x, y, w, h):
    """An invisible momentary touch zone over a printed arrow (a dark flash while held)."""
    on = "hit_%dx%d.png" % (w, h)
    if not os.path.exists(os.path.join(OUT, on)):
        im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        ImageDraw.Draw(im).rounded_rectangle((2, 2, w - 3, h - 3), 4, fill=LCD_INK + (60,))
        save(im, on)
    button(kids, key, "%d %d %d %d" % (x, y, w, h), on, CLEAR, name=key + " hit")


def display_row(d, kids, x0, x1, y0, y1, fields, size, aw=40):
    """One LCD row of fields [(x_end, get, prev, next)]: a rule between fields, ink arrows at both ends of a field with prev/next."""
    xs = x0
    for i, (xe, get, prev, nxt) in enumerate(fields):
        if i:
            d.line((xs, y0 + 6, xs, y1 - 6), fill=XT_INK, width=1)
        cy = (y0 + y1) // 2
        pad = aw if prev else 0
        if prev:
            for k, ax, dr in ((prev, xs, -1), (nxt, xe - aw, 1)):
                c, s = ax + aw // 2, 9
                d.polygon([(c + dr * s * 0.7, cy), (c - dr * s * 0.7, cy - s), (c - dr * s * 0.7, cy + s)], fill=XT_INK)
                hit_zone(kids, k, ax, y0, aw, y1 - y0)
        kids.append(label("%d %d %d %d" % (xs + pad + 10, y0, xe - xs - 2 * pad - 16, y1 - y0), get, size, "ff161a08", "left verticallyCentred"))
        if get in FIELD_KEY:   # the name steps its value: data wheel, Q-Link, drag
            fw, fh = xe - xs - 2 * pad, y1 - y0
            FIELDS.add((fw, fh))
            kids.append(entry(FIELD_KEY[get] + " field", "lcdfield%dx%d" % (fw, fh), {"version": 1, "handleName": "Data"},
                              "%d %d %d %d" % (xs + pad, y0, fw, fh), remap=P(FIELD_KEY[get]), focus="Yes"))
        xs = xe


def qlinks_for(pages):
    maps = []
    for p in pages:
        q = {"Q-Link %d" % n: -1 for n in range(1, 17)}
        # a sub-tab whose blocks are all columns (taller than wide) banks by columns: block g = Q-Links 13+g, 9+g, 5+g, 1+g
        shapes = [int(g.split()[3]) > int(g.split()[2]) for g in p.groups[:4]]
        column = bool(shapes) and all(shapes)
        for gi, keys in enumerate(p.qrows[:4]):
            for i, key in enumerate(keys):
                q["Q-Link %d" % ((13 + gi - 4 * i) if column else (13 - 4 * gi + i))] = PI(key)
        maps.append({"Tab": p.fn + 1, "SubTab": p.sub + 1, "Bank Direction": "Column" if column else "RowTopDown", "Q-Links": q})
    return {"version": 4, "info": {"version": 1, "type": "CompleteDescription"},
            "Screen Mode Q-Links": {"version": 4, "map": maps}, "Program Mode Q-Links": {"Q-Link %d" % n: -1 for n in range(1, 17)}}


def knob_strips():
    K.FILL = (226, 52, 44)
    K.TRACK, K.TRACK_HI, K.SHADOW = ((150, 70, 0), (255, 196, 110), (90, 40, 0))
    for s in KNOB_SIZES:
        save(K.knob_strip(s), "knob_%d.png" % s)


# ---- layout.conf ----------------------------------------------------------------------------------------------------------
def parse_layout():
    tabs, order, cur = {}, [], None
    for line in open(os.path.join(ROOT, "vst", "layout.conf")):
        line = line.strip()
        m = re.match(r"\[tab (.+)\]", line)
        if m:
            cur = tabs.setdefault(m.group(1), [])
            order.append(m.group(1))
            continue
        if not cur is None and line and not line.startswith("#") and not line.startswith("qlinks"):
            kind, rest = line.split(None, 1)
            cur.append((kind, {k: v.strip('"') for k, v in re.findall(r'(\w+)=("[^"]*"|\S+)', rest)}))
    return tabs, order


Y0 = 86                       # layout.conf y is a screen y; the page art starts below the MPC's header
CAP = 17                      # caption size baked into the art
ROW = 90                      # centre of the control row in a 148-high panel, from the panel's top
HFONT = os.path.join(LIB, "LiberationSans-BoldItalic.ttf")


def new_art():
    return Image.new("RGB", (1280, 628), BG)


def draw_frame(d, x, y, w, h, title):
    """The 1.x panel: a flat darker orange with a thin, soft blue line (about 1.3 px, antialiased) and a faint light line just inside it."""
    S = 4
    im = Image.new("RGBA", ((w + 6) * S, (h + 6) * S), (0, 0, 0, 0))
    g = ImageDraw.Draw(im)
    o = 3 * S
    g.rounded_rectangle((o, o, o + w * S, o + h * S), 9 * S, fill=PANEL + (255,))
    g.rounded_rectangle((o + S, o + S, o + w * S - S, o + h * S - S), 8 * S, outline=(255, 170, 70, 120), width=S)
    g.rounded_rectangle((o, o, o + w * S, o + h * S), 9 * S, outline=(66, 81, 160, 255), width=5)
    im = im.resize((w + 6, h + 6), Image.LANCZOS)
    d._image.paste(im, (x - 3, y - 3), im)
    d.text((x + 20, y + 21), title, font=F(21, HFONT), fill=BLUE, anchor="lm")


def paste_logo(art, x, y, w, h):
    lg = Image.open(LOGO).convert("RGBA").resize((w, h), Image.LANCZOS)
    base = art.convert("RGBA")
    base.alpha_composite(lg, (x, y))
    art.paste(base.convert("RGB"))


def caption(d, cx, cy, text):
    d.text((cx, cy), text, font=F(CAP, TIT_B), fill=INK, anchor="mm")


# Frames the 1.x pages left ragged (screen coordinates, as layout.conf): the LFO frames run the full width, ARP RESET gets half the bottom row.
FRAME_FIX = {("MODIFIERS", "MODIFIER %d" % n): (x, 92, 308, 462) for n, x in ((1, 10), (2, 326), (3, 642), (4, 958))}
FRAME_FIX.update({("MODIFIERS", "CONTROL DELAY"): (10, 560, 628, 148), ("LFO ARP", "LFO 1"): (10, 92, 1258, 148), ("LFO ARP", "LFO 2"): (10, 246, 1258, 148), ("LFO ARP", "ARP RESET"): (10, 554, 626, 148)})
LOGO_FIX = {"LFO ARP": (805, 591, 300, 73), "MODIFIERS": (805, 602, 300, 73)}   # centred in the free half of the bottom row
BIG_SIZE = {64: 76, 76: 88, 80: 96}      # knobs grow by one step when a tall panel has room to spare


def ctrl_extent(kind, size):
    """(above, below): how far a control and its caption (and value) reach from the control's centre."""
    if kind == "knob":
        return size // 2 + 21, size // 2 + 24
    if kind == "popup":
        return 43, 22
    return 38, 15


FRAME_COLS = {("LFO ARP", "LFO 1"): 7}   # the same columns as LFO 2 below it (the last one stays empty)
PLAN_GAP = [99.0]   # the smallest free gap over a page's tall panels if their knobs grew one step (decides the page's knob size)


def plan(placed, frames, grow=False, tab=None):
    """placed: [(index, kind, cx, cy, size)] -> {index: (cx, cy, size)}: the controls of each panel spread evenly (a 148-high panel is one row;
    a taller one rows of controls with the free height shared out as equal gaps, bigger knobs when there is room)."""
    out = {}
    for fx, fy, fw, fh, title in frames:
        mine = [p for p in placed if fx <= p[2] <= fx + fw and fy <= p[3] <= fy + fh]
        if not mine:
            continue
        if fh <= 160:   # one row across the panel
            mine.sort(key=lambda p: p[2])
            cols = FRAME_COLS.get((tab, title), len(mine))
            for i, (idx, kind, cx, cy, size) in enumerate(mine):
                out[idx] = (fx + int(fw * (i + 0.5) / cols), fy + ROW, size)
            continue
        rows, cur = [], []
        for p in sorted(mine, key=lambda p: p[3]):
            if cur and p[3] - cur[0][3] > 45:
                rows.append(cur)
                cur = []
            cur.append(p)
        rows.append(cur)
        rows = [sorted(r, key=lambda p: p[2]) for r in rows]

        def place_rows(grow):
            heights, sizes = [], []
            for r in rows:
                sz = [BIG_SIZE.get(p[4], p[4]) if grow and p[1] == "knob" else p[4] for p in r]
                ext = [ctrl_extent(p[1], z) for p, z in zip(r, sz)]
                heights.append((max(e[0] for e in ext), max(e[1] for e in ext)))
                sizes.append(sz)
            gap = (fh - 46 - sum(a + b for a, b in heights)) / (len(rows) + 1)
            return gap, heights, sizes
        gap, heights, sizes = place_rows(grow)
        if any(p[1] == "knob" and p[4] in BIG_SIZE for p in mine):
            PLAN_GAP[0] = min(PLAN_GAP[0], place_rows(True)[0])
        y = fy + 40 + gap
        for r, (above, below), sz in zip(rows, heights, sizes):
            for i, (p, z) in enumerate(zip(r, sz)):
                out[p[0]] = (fx + int(fw * (i + 0.5) / len(r)), int(y + above), z)
            y += above + below + gap
    return out


def place(items, art, d, kids, panels, boxes, only=None, tab=None):
    """The layout.conf items of one page as art + native widgets. boxes[key] = the control's rectangle (caption to value) for the Q-Link blocks."""
    frames = []
    for k, a in items:
        if k == "frame" and (only is None or a["title"] in only):
            x, y, w, h = FRAME_FIX.get((tab, a["title"]), (int(a["x"]), int(a["y"]), int(a["w"]), int(a["h"])))
            frames.append((x, y - Y0, w, h, a["title"]))
    for fx, fy, fw, fh, title in frames:
        draw_frame(d, fx, fy, fw, fh, title)
    placed = []
    for idx, (kind, a) in enumerate(items):
        if kind in ("knob", "popup", "toggle") and a.get("key") in PARAMS:
            size = R_SIZE[int(a["r"])] if kind == "knob" else 0
            placed.append((idx, kind, int(a["cx"]), int(a["cy"]) - Y0, size))
    # the frames as laid out in layout.conf decide which panel a control belongs to; the new frames hold the same controls
    orig = []
    for k, a in items:
        if k == "frame" and (only is None or a["title"] in only):
            orig.append((int(a["x"]), int(a["y"]) - Y0, int(a["w"]), int(a["h"]), a["title"]))
    def run(grow):
        pos = {}
        for (ox, oy, ow, oh, _), (fx, fy, fw, fh, t) in zip(orig, frames):
            member = [p for p in placed if ox <= p[2] <= ox + ow and oy <= p[3] <= oy + oh]
            pos.update(plan([(i, kd, cx - ox + fx, cy - oy + fy, sz) for i, kd, cx, cy, sz in member], [(fx, fy, fw, fh, t)], grow, tab))
        return pos
    PLAN_GAP[0] = 99.0
    run(False)
    pos = run(PLAN_GAP[0] >= 14)   # every tall panel of the page can take bigger knobs: they all do (one knob size across the page)
    for idx, (kind, a) in enumerate(items):
        if idx not in pos:
            continue
        cx, cy, size = pos[idx]
        key = a["key"]
        if kind == "knob":
            caption(d, cx, cy - size // 2 - 12, a["label"])
            kids.append(entry(key, "xknob%d" % size, {"version": 1, "handleName": "Data"},
                              "%d %d %d %d" % (cx - size // 2, cy - size // 2, size, size), remap=P(key), focus="Yes"))
            kids.append(label("%d %d 112 22" % (cx - 56, cy + size // 2 + 2), key, 21))
            boxes[key] = (cx - 56, cy - size // 2 - 18, cx + 56, cy + size // 2 + 24)
        elif kind == "popup":
            w, h = max(int(a["w"]), 120), 44
            caption(d, cx, cy - h // 2 - 12, a["label"])
            popup_box(d, cx, cy, w, h)
            kids.append(label("%d %d %d %d" % (cx - w // 2 + 8, cy - h // 2, w - 36, h), key, 21, "ff161a08", "left verticallyCentred"))
            kids.append(entry(key + " field", "Button", {"version": 2, "onImage": CLEAR, "offImage": CLEAR, "buttonId": POPUPS.index(key) + 1,
                                                         "numButtonsInGroup": UI_STEPS, "handleName": "Data", "gestureBehaviour": GESTURE},
                              "%d %d %d %d" % (cx - w // 2, cy - h // 2, w, h), remap=P("ui_open")))
            panels.append(pick_panel(key, PARAMS[key]["options"]))
            boxes[key] = (cx - w // 2, cy - h // 2 - 18, cx + w // 2, cy + h // 2)
        elif kind == "toggle":
            caption(d, cx, cy - 30, a["label"])
            button(kids, key, "%d %d 56 30" % (cx - 28, cy - 15), save(toggle_image(True), "tg_on.png"), save(toggle_image(False), "tg_off.png"))
            boxes[key] = (cx - 50, cy - 38, cx + 50, cy + 16)
    for kind, a in items:   # the logo plate of the page, in the corner the 1.x page left free
        if kind == "art" and only is None:
            x, y, w, h = LOGO_FIX.get(tab, (int(a["x"]), int(a["y"]), int(a["w"]), int(a["h"])))
            paste_logo(art, x, y - Y0, w, h)
    return frames


def rect_of(boxes, keys, pad=2, left=34):
    """The outline of a Q-Link block. The MPC prints its "Q" tag inside the top-left corner (about 38 x 36 px): `left` leaves room beside the
    first control so the tag does not cover its caption."""
    bs = [boxes[k] for k in keys]
    return (max(2, min(b[0] for b in bs) - left), max(0, min(b[1] for b in bs) - pad),
            min(1280, max(b[2] for b in bs) + pad), min(628, max(b[3] for b in bs) + pad))


def blocks_of(boxes, rows):
    """rows: lists of up to four keys, one printed row of controls each -> [(keys, rect)] in sub-tabs of four blocks."""
    blocks = []
    for keys in rows:
        assert all(k in boxes for k in keys), [k for k in keys if k not in boxes]
        blocks.append((keys, rect_of(boxes, keys)))
    return [blocks[i:i + 4] for i in range(0, len(blocks), 4)]


def pages_for(name, fn, art, kids, panels, sets, keyboard_on=False):
    pages = []
    for sub, blocks in enumerate(sets):
        p = Page(name, fn, sub)
        p.kids = list(kids) + list(panels)
        if keyboard_on:
            keyboard(p.kids)
        for keys, rect in blocks:
            p.qgroup(rect, keys)
        pages.append(p)
    return pages


# One list of keys per printed row of controls; the order is the order of the sub-tabs. (Layout positions are layout.conf's.)
BLOCKS = {
    "OSC": [["osc1_oct", "osc1_semi", "osc1_detune", "osc1_bend"], ["osc1_keytrack", "osc1_fm", "wavetable"],
            ["osc2_oct", "osc2_semi", "osc2_detune", "osc2_bend"], ["osc2_keytrack", "osc2_sync", "osc2_link"],
            ["aliasing", "quantize", "clipping", "accuracy"]],
    "WAVE": [["w1_start", "w1_phase", "w1_env", "w1_velo"], ["w1_keytrack", "w1_limit"],
             ["w2_start", "w2_phase", "w2_env", "w2_velo"], ["w2_keytrack", "w2_limit", "w2_link"],
             ["mix_w1", "mix_w2", "mix_ring", "mix_noise"], ["mix_ext"]],
    "FILTER": [["f1_cutoff", "f1_reso", "f1_type", "f1_keytrack"], ["f1_env", "f1_velo", "f1_special"],
               ["f2_cutoff", "f2_type", "f2_keytrack"], ["amp_velo", "amp_keytrack", "pan_keytrack"],
               ["fenv_a", "fenv_d", "fenv_s", "fenv_r"], ["aenv_a", "aenv_d", "aenv_s", "aenv_r"], ["fenv_trig", "aenv_trig"]],
    "ENV": [["wenv_t%d" % i for i in range(1, 5)], ["wenv_t%d" % i for i in range(5, 9)],
            ["wenv_l%d" % i for i in range(1, 5)], ["wenv_l%d" % i for i in range(5, 9)],
            ["wenv_trig", "wenv_on_loop", "wenv_on_loop_start", "wenv_on_loop_end"],
            ["wenv_off_loop", "wenv_off_loop_start", "wenv_off_loop_end", "fre_trig"],
            ["fre_t1", "fre_l1", "fre_t2", "fre_l2"], ["fre_t3", "fre_l3", "fre_rt", "fre_rl"]],
    "LFO ARP": [["lfo1_rate", "lfo1_shape", "lfo1_delay", "lfo1_sync"], ["lfo1_sym", "lfo1_human"],
                ["lfo2_rate", "lfo2_shape", "lfo2_delay", "lfo2_sync"], ["lfo2_sym", "lfo2_human", "lfo2_phase"],
                ["arp_on", "arp_tempo", "arp_clock", "arp_range"], ["arp_pattern", "arp_dir", "arp_order", "arp_velo"], ["arp_reset"]],
    "MOD 1-8": [["m%d_amt" % i, "m%d_src" % i, "m%d_dst" % i] for i in range(1, 9)],
    "MOD 9-16": [["m%d_amt" % i, "m%d_src" % i, "m%d_dst" % i] for i in range(9, 17)],
    "MODIFIERS": [["mod%d_src1" % i, "mod%d_src2" % i, "mod%d_op" % i, "mod%d_par" % i] for i in range(1, 5)] + [["mdelay_src", "mdelay_time"]],
}


def generic_tab(name, fn, items):
    art = new_art()
    d = ImageDraw.Draw(art)
    kids, panels, boxes = [], [], {}
    place(items, art, d, kids, panels, boxes, tab=name)
    return pages_for(name, fn, art, kids, panels, blocks_of(boxes, BLOCKS[name])), art


# ---- PLAY: one olive LCD (bank | sound, the four Play sources and values), the Play knobs under it, RANDOM and the favourite keys ------
LCD_X0, LCD_X1, LCD_Y0 = 28, 972, 22
PLAY_KEYS = [("rand_sound", "RANDOM", 0, 0), ("fav_save", "SAVE", 1, 0), ("fav_delete", "DELETE", 2, 0)]


def play_tab(fn, items):
    art = new_art()
    d = ImageDraw.Draw(art)
    kids, panels, boxes = [], [], {}
    # the lower half: Effect / Voices / Glide / Output panels from layout.conf
    place(items, art, d, kids, panels, boxes, only=("EFFECT", "VOICES", "GLIDE", "OUTPUT"), tab="PLAY")
    # the display in its red bezel
    d.rounded_rectangle((12, 8, 988, 158), 16, fill=BEZEL, outline=BEZEL_DK, width=3)
    d.rounded_rectangle((20, 14, 980, 152), 10, fill=(40, 44, 30))
    y1 = LCD_Y0 + 52
    display(d, LCD_X0, LCD_Y0, LCD_X1, 146)
    display_row(d, kids, LCD_X0, LCD_X1, LCD_Y0, y1, [(390, "bank_text", "bank_prev", "bank_next"), (LCD_X1, "patch_text", "program_prev", "program_next")], 28)
    d.line((LCD_X0 + 6, y1 + 4, LCD_X1 - 6, y1 + 4), fill=(120, 140, 40), width=1)
    q = (LCD_X1 - LCD_X0) // 4
    for i in range(4):
        x = LCD_X0 + q * i
        key = "play%d" % (i + 1)
        kids.append(label("%d %d %d %d" % (x + 10, y1 + 6, q - 20, 34), key, 22, "ff161a08", style="Bold"))
        kids.append(label("%d %d %d %d" % (x + 10, y1 + 40, q - 20, 40), "play_v%d" % (i + 1), 32, "ff161a08", style="Bold"))
        kids.append(entry(key + " field", "Button", {"version": 2, "onImage": CLEAR, "offImage": CLEAR, "buttonId": POPUPS.index(key) + 1,
                                                     "numButtonsInGroup": UI_STEPS, "handleName": "Data", "gestureBehaviour": GESTURE},
                          "%d %d %d %d" % (x, y1 + 6, q, 34), remap=P("ui_open")))
        panels.append(pick_panel(key, PARAMS[key]["options"]))
        if i:
            d.line((x, y1 + 10, x, 140), fill=(120, 140, 40), width=1)
        cx, cy = x + q // 2, 234
        caption(d, cx, 170, "PLAY %d" % (i + 1))
        kids.append(entry("play_v%d knob" % (i + 1), "xknob%d" % BIG, {"version": 1, "handleName": "Data"},
                          "%d %d %d %d" % (cx - BIG // 2, cy - BIG // 2, BIG, BIG), remap=P("play_v%d" % (i + 1)), focus="Yes"))
        boxes["play_v%d" % (i + 1)] = (cx - 60, 160, cx + 60, cy + BIG // 2 + 4)
    # the keys beside the display
    for key, cap, c, r in PLAY_KEYS:
        key_button(kids, key, 1044 + 88 * c, 66 + 84 * r, cap, w=88, h=84, r=20, size=14)
    paste_logo(art, 1004, 196, 264, 65)
    boxes["sound_q"] = boxes["bank"] = (36, 0, 988, 78)   # (the Q tag sits at the corner, clear of the bank arrow)
    sets = blocks_of(boxes, [["sound_q", "bank"], ["play_v1", "play_v2", "play_v3", "play_v4"],
                             ["fx_type", "fx_p1", "fx_p2", "fx_p3"], ["volume", "pan", "chorus"],
                             ["alloc", "assign", "detune", "depan"], ["glide_on", "glide_type", "glide_mode", "glide_time"]])
    return pages_for("PLAY", fn, art, kids, panels, sets, keyboard_on=True), art


# ---- SOUNDS: bank tiles, sound tiles, the same display on top -------------------------------------------------------------
TILE, TILE_LINE, TILE_SEL = (159, 174, 98), (29, 92, 75), (43, 58, 20)


def banks_tab(fn):
    p = Page("SOUNDS", fn)
    art = new_art()
    d = ImageDraw.Draw(art)
    hf = F(22, HFONT)

    def heading(x0, x1, y, title):
        tw = int(hf.getlength(title))
        cx = (x0 + x1) // 2
        d.line((x0, y, cx - tw // 2 - 12, y), fill=BLUE, width=2)
        d.line((cx + tw // 2 + 12, y, x1, y), fill=BLUE, width=2)
        d.text((cx, y), title, font=hf, fill=BLUE, anchor="mm")

    d.rounded_rectangle((8, 4, 1010, 72), 14, fill=BEZEL, outline=BEZEL_DK, width=3)
    d.rounded_rectangle((14, 9, 1004, 67), 9, fill=(40, 44, 30))
    display(d, 20, 14, 998, 62)
    display_row(d, p.kids, 20, 998, 14, 62, [(310, "bank_text", "bank_prev", "bank_next"), (780, "patch_text", "program_prev", "program_next"),
                                              (998, "patch_page_text", "patch_page_prev", "patch_page_next")], 25)
    for key, cap, cx in (("rand_sound", "RANDOM", 1058), ("fav_save", "SAVE", 1146), ("fav_delete", "DELETE", 1234)):
        key_button(p.kids, key, cx, 38, cap, w=88, h=72, r=19, size=14)

    def tile_on(w, h):
        im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        ImageDraw.Draw(im).rectangle((0, 0, w - 1, h - 1), outline=TILE_SEL + (255,), width=3)
        return im

    def tile(key, x, y, w, h):
        d.rectangle((x, y, x + w - 1, y + h - 1), fill=TILE)
        d.line((x, y, x + w - 1, y), fill=TILE_LINE)
        d.line((x, y + h - 1, x + w - 1, y + h - 1), fill=TILE_LINE)
        p.kids.append(label("%d %d %d %d" % (x + 10, y, w - 16, h), key, 23, "ff1f2414", "left verticallyCentred"))
        on = "tile_on_%dx%d.png" % (w, h)
        if not os.path.exists(os.path.join(OUT, on)):
            save(tile_on(w, h), on)
        button(p.kids, key, "%d %d %d %d" % (x, y, w, h), on, CLEAR, name=key + " tile")

    heading(14, 300, 92, "Banks")
    for i in range(12):
        tile("bank_slot_%d" % (i + 1), 20, 108 + 38 * i, 276, 34)
    stepper(d, p.kids, 158, 584, 276, 38, "bank_page_text", "bank_page_prev", "bank_page_next")
    d.line((312, 84, 312, 616), fill=BLUE, width=2)
    heading(326, 1262, 92, "Sounds")
    for n in range(28):                 # the engine lays the 28 tiles of a page out in two columns: left 1-14, right 15-28
        tile("patch_slot_%d" % (n + 1), 326 + (n % 2) * 470, 108 + (n // 2) * 36, 462, 33)
    p.qgroup((0, 0, 1010, 72), ["patch_page_prev", "patch_page_next", "sound_q", "bank"])
    keyboard(p.kids)
    return [p], art


# ---- ENV: the envelope pictures over their knobs --------------------------------------------------------------------------
def gconst(name):
    return int(re.search(r"%s = (\d+)" % name, open(os.path.join(ROOT, "src", "params_gen.h")).read()).group(1))


COL_W, COL_X, MARK_H = 15, 40, 34


def column_strip(h, levels, zero):
    """Frame 0 blank; frame k = the column at level k-1: filled from the zero line to the level, a dark line on top."""
    im = Image.new("RGBA", (COL_W, h * (levels + 1)), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    yz = h - 3 - int(round(zero / 127.0 * (h - 6)))
    for k in range(levels):
        top = h * (k + 1)
        y = h - 3 - int(round(k / (levels - 1) * (h - 6)))
        d.rectangle((0, top + min(y, yz), COL_W - 1, top + max(y, yz)), fill=(84, 104, 24, 150))
        d.rectangle((0, top + y - 2, COL_W - 1, top + y + 2), fill=XT_INK + (255,))
    return im


def mark_strip():
    """0 blank, 1 held, 2..9 stage 1..8, 10 loop, 11..18 stage + loop, 19 held + loop."""
    im = Image.new("RGBA", (COL_W, MARK_H * 20), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for f in range(20):
        top = MARK_H * f
        if f >= 10:
            d.rectangle((0, top + 1, COL_W - 1, top + 7), fill=XT_INK + (255,))
        n = f - 9 if f >= 11 else f
        if f in (1, 19):
            d.rectangle((3, top + 21, 11, top + 23), fill=XT_INK + (255,))
        elif 2 <= n <= 9 and f != 19:
            d.text((COL_W // 2, top + 22), str(n - 1), font=F(19, TIT_B), fill=XT_INK + (255,), anchor="mm")
    return im


def env_screen(d, kids, title, prefix, mprefix, h, levels, zero):
    cols = gconst("kGraphCols")
    y1 = 44 + h + MARK_H + 6
    d.rounded_rectangle((12, 4, 1268, y1 + 8), 14, fill=BEZEL, outline=BEZEL_DK, width=3)
    d.rounded_rectangle((18, 10, 1262, y1 + 2), 8, fill=(40, 44, 30))
    display(d, 22, 14, 1258, y1 - 2)
    d.text((COL_X, 30), title, font=F(19, TIT_B), fill=XT_INK, anchor="lm")
    d.text((1240, 30), "- - -  KEY HELD              LOOP", font=F(15, TIT_B), fill=XT_INK, anchor="rm")
    lw = int(F(15, TIT_B).getlength("LOOP"))
    d.rectangle((1240 - lw - 34, 27, 1240 - lw - 8, 33), fill=XT_INK)
    yz = 44 + h - 3 - int(round(zero / 127.0 * (h - 6)))
    d.line((COL_X, yz, COL_X + cols * COL_W, yz), fill=(96, 112, 30), width=1)
    strip = save(column_strip(h, levels, zero), "env_%s.png" % prefix)
    marks = save(mark_strip(), "env_mark.png")
    for i in range(cols):
        x = COL_X + COL_W * i
        for key, img, n, y, hh in (("%s_%02d" % (prefix, i), strip, levels + 1, 44, h), ("%s_%02d" % (mprefix, i), marks, 20, 44 + h, MARK_H)):
            kids.append(entry(key, "Image", {"version": 2, "imageType": "FilmStrip", "colour": "0", "image": img, "numFrames": n,
                                             "handleName": "Data"}, "%d %d %d %d" % (x, y, COL_W, hh), remap=P(key)))


def env_knob(d, kids, boxes, key, cx, cy, cap, size=64):
    caption(d, cx, cy - size // 2 - 11, cap)
    kids.append(entry(key, "xknob%d" % size, {"version": 1, "handleName": "Data"},
                      "%d %d %d %d" % (cx - size // 2, cy - size // 2, size, size), remap=P(key), focus="Yes"))
    kids.append(label("%d %d 112 22" % (cx - 56, cy + size // 2), key, 20))
    boxes[key] = (cx - 56, cy - size // 2 - 18, cx + 56, cy + size // 2 + 22)


def env_popup(d, kids, panels, boxes, key, cx, cy, cap):
    w, h = 134, 44
    caption(d, cx, cy - 34, cap)
    popup_box(d, cx, cy, w, h)
    kids.append(label("%d %d %d %d" % (cx - w // 2 + 8, cy - h // 2, w - 36, h), key, 21, "ff161a08", "left verticallyCentred"))
    kids.append(entry(key + " field", "Button", {"version": 2, "onImage": CLEAR, "offImage": CLEAR, "buttonId": POPUPS.index(key) + 1,
                                                 "numButtonsInGroup": UI_STEPS, "handleName": "Data", "gestureBehaviour": GESTURE},
                      "%d %d %d %d" % (cx - w // 2, cy - h // 2, w, h), remap=P("ui_open")))
    panels.append(pick_panel(key, PARAMS[key]["options"]))
    boxes[key] = (cx - w // 2, cy - 52, cx + w // 2, cy + h // 2)


def env_tab(fn):
    """Sub-tab 1: the wave envelope (Q-Links on times and levels). Sub-tab 2: the free envelope. Sub-tab 3: the wave page again with the
    Q-Links on its trigger and loops."""
    row_label = lambda d, x, y, t: d.text((x, y), t, font=F(21, HFONT), fill=BLUE, anchor="mm")
    boxes = {}
    # wave
    wart = new_art(); d = ImageDraw.Draw(wart); wk, wp = [], []
    env_screen(d, wk, "WAVE ENVELOPE", "wg", "wm", 160, gconst("kWaveLevels"), 0)
    draw_frame(d, 10, 268, 1258, 226, "")
    for key, cap, cy in (("wenv_t%d", "TIME", 322), ("wenv_l%d", "LEVEL", 434)):
        row_label(d, 70, cy, cap)
        for i in range(8):
            env_knob(d, wk, boxes, key % (i + 1), 206 + 140 * i, cy, str(i + 1))
    draw_frame(d, 10, 500, 1258, 122, "")
    env_popup(d, wk, wp, boxes, "wenv_trig", 100, 570, "TRIGGER")
    for key, cap, cx in (("wenv_on_loop", "ON LOOP", 270), ("wenv_off_loop", "OFF LOOP", 770)):
        caption(d, cx, 536, cap)
        button(wk, key, "%d %d 56 30" % (cx - 28, 555), save(toggle_image(True), "tg_on.png"), save(toggle_image(False), "tg_off.png"))
        boxes[key] = (cx - 50, 526, cx + 50, 586)
    for key, cap, cx in (("wenv_on_loop_start", "ON START", 420), ("wenv_on_loop_end", "ON END", 560),
                         ("wenv_off_loop_start", "OFF START", 920), ("wenv_off_loop_end", "OFF END", 1060)):
        env_knob(d, wk, boxes, key, cx, 564, cap)
    # free
    fart = new_art(); d = ImageDraw.Draw(fart); fk, fp = [], []
    env_screen(d, fk, "FREE ENVELOPE", "fg", "fm", 240, gconst("kFreeLevels"), 64)
    draw_frame(d, 10, 350, 1080, 272, ""); draw_frame(d, 1098, 350, 170, 272, "")
    for keys, cap, cy in ((["fre_t1", "fre_t2", "fre_t3", "fre_rt"], "TIME", 420), (["fre_l1", "fre_l2", "fre_l3", "fre_rl"], "LEVEL", 548)):
        row_label(d, 80, cy, cap)
        for i, key in enumerate(keys):
            env_knob(d, fk, boxes, key, 262 + 238 * i, cy, ["1", "2", "3", "RELEASE"][i], 76)
    env_popup(d, fk, fp, boxes, "fre_trig", 1183, 490, "TRIGGER")
    pages = []
    for sub, (kids, panels, rows) in enumerate((
            (wk, wp, [["wenv_t%d" % i for i in range(1, 5)], ["wenv_t%d" % i for i in range(5, 9)],
                      ["wenv_l%d" % i for i in range(1, 5)], ["wenv_l%d" % i for i in range(5, 9)]]),
            (fk, fp, [["fre_t1", "fre_t2", "fre_t3", "fre_rt"], ["fre_l1", "fre_l2", "fre_l3", "fre_rl"], ["fre_trig"]]),
            (wk, wp, [["wenv_trig", "wenv_on_loop", "wenv_on_loop_start", "wenv_on_loop_end"],
                      ["wenv_off_loop", "wenv_off_loop_start", "wenv_off_loop_end"]]))):
        p = Page("ENV", fn, sub)
        p.kids = list(kids) + list(panels)
        for keys, rect in blocks_of(boxes, rows)[0]:
            p.qgroup(rect, keys)
        pages.append(p)
    return pages, [wart, fart, wart]


TAB_ORDER = ["PLAY", "SOUNDS", "OSC", "WAVE", "FILTER", "ENV", "LFO ARP", "MOD 1-8", "MOD 9-16", "MODIFIERS"]
LAYOUT_TAB = {"PLAY": "GLOBAL"}


# ---- offline preview: compose a tab the way the MPC draws it --------------------------------------------------------------
SAMPLE = {"bank_text": "1  XT Factory A", "patch_text": "12  Slow Air Pad", "patch_page_text": "PAGE 1/5", "bank_page_text": "BANKS 1/2", "fav_name": "Zeta 9_",
          "play1": "Cutoff 1", "play2": "Resonance 1", "play3": "Wave Start", "play4": "Pan",
          "bank_slot_1": "Clementine-XT", "bank_slot_2": "XT Factory A", "bank_slot_3": "XT Factory B", "bank_slot_4": "factory 1997 A",
          "bank_slot_5": "factory 1997 B", "bank_slot_6": "paul nagle A", "bank_slot_7": "paul nagle B"}


SAMPLE_GRAPH = {}   # preview only: column values (filled from the plugin's own computation by the test, if present)
try:
    SAMPLE_GRAPH.update(json.load(open(os.path.join(ROOT, "build", "t", "graph_sample.json"))))
except (OSError, ValueError):
    pass


def sample_text(key):
    if key in SAMPLE:
        return SAMPLE[key]
    if key.startswith("bank_slot_") and int(key[10:]) > 7:
        return ""
    if key.startswith("patch_slot_"):
        return "%03d Sound name" % (int(key[11:]))
    p = PARAMS.get(key, {})
    if "options" in p:
        return p["options"][int(p["default"]) if not isinstance(p["default"], str) else p["options"].index(p["default"])]
    return str(p.get("default", ""))


def preview(pages, arts, defs, open_list=None, suffix="", keyboard=False):
    os.makedirs(PREVIEW, exist_ok=True)
    for p in pages:
        if p.sub and not (p.name == "ENV" and p.sub == 1):
            continue
        im = Image.open(os.path.join(OUT, arts[(p.name, p.sub)])).convert("RGBA")
        d = ImageDraw.Draw(im)
        for e in p.kids:
            cd = e["componentData"]
            x, y, w, h = [int(float(v)) for v in e["bounds"]["bounds"].split()]
            ind = [hh for hh in e["bounds"].get("additionalInvalidatingHandles", []) if hh.endswith("Parameter %d" % UI_INDEX)]
            if ind and ind[0].split("/")[1] != str(open_list):
                continue
            kb = any(hh.endswith("Parameter %d" % LOCK.index("kb_open")) for hh in e["bounds"].get("additionalInvalidatingHandles", []))
            if kb != keyboard and (keyboard or kb):
                continue
            if keyboard and cd["type"] == "Image" and cd["name"] != "bg":
                im.alpha_composite(Image.open(os.path.join(OUT, cd["data"]["image"])).convert("RGBA"), (x, y))
                continue
            if cd["type"] == "Image" and cd["data"].get("imageType") == "FilmStrip":
                key = cd["name"]
                st = Image.open(os.path.join(OUT, cd["data"]["image"])).convert("RGBA")
                fr, fh = SAMPLE_GRAPH.get(key, 0), st.height // cd["data"]["numFrames"]
                im.alpha_composite(st.crop((0, fh * fr, st.width, fh * (fr + 1))), (x, y))
                continue
            if cd["type"].startswith("xknob"):
                st = Image.open(os.path.join(OUT, "knob_%d.png" % w))
                im.alpha_composite(st.crop((0, w * 60, w, w * 61)).convert("RGBA"), (x, y))
            elif cd["type"] == "Label":
                key = LOCK[int(e["handle remapping"]["map"][0]["value"].split()[1])]
                ts = cd["data"]["textStyle"]
                cen = "horizontallyCentred" in ts["justification"]
                col = tuple(int(ts["colour"][i:i + 2], 16) for i in (2, 4, 6))
                f, s = F(int(ts["font"]["height"] * TUI_PX * 1.25), TIT), sample_text(key)
                if f.getlength(s) > w:
                    while s and f.getlength(s + "...") > w:
                        s = s[:-1]
                    s = s.rstrip() + "..."
                d.text((x + w / 2 if cen else x + 2, y + h / 2), s, font=f, fill=col, anchor="mm" if cen else "lm")
            elif cd["type"] == "Button" and cd["name"] in ("bank_slot_1 tile", "patch_slot_1 tile"):
                im.alpha_composite(Image.open(os.path.join(OUT, cd["data"]["onImage"])).convert("RGBA"), (x, y))
            elif cd["type"] == "Button" and cd["data"]["offImage"] != CLEAR:
                im.alpha_composite(Image.open(os.path.join(OUT, cd["data"]["offImage"])).convert("RGBA"), (x, y))
            elif cd["type"] in defs:
                for sub in defs[cd["type"]]["componentsData"]:
                    sx, sy, sw, sh = [int(float(v)) for v in sub["bounds"]["bounds"].split()]
                    sd = sub["componentData"]
                    img = sd["data"].get("image") or sd["data"].get("offImage")
                    if img:
                        im.alpha_composite(Image.open(os.path.join(OUT, img)).convert("RGBA"), (x + sx, y + sy))
        for g in p.groups:   # the Q-Link outlines, as the MPC draws them with the bounds overlay on
            gx, gy, gw, gh = [int(v) for v in g.split()]
            d.rectangle((gx, gy, gx + gw, gy + gh), outline=(255, 255, 255, 160), width=2)
        name = p.name.replace(" ", "_").replace("&", "and").lower() + ("_free" if p.name == "ENV" and p.sub == 1 else "")
        im.convert("RGB").save(os.path.join(PREVIEW, "%s%s%s.png" % (name, suffix, "_list%d" % open_list if open_list else "")))


def main():
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    os.makedirs(OUT)
    save(Image.new("RGBA", (8, 8), (0, 0, 0, 0)), CLEAR)
    spec, _ = parse_layout()
    knob_strips()
    pages, arts = [], {}
    for fn, name in enumerate(TAB_ORDER):
        if name == "SOUNDS":
            ps, art = banks_tab(fn)
        elif name == "PLAY":
            ps, art = play_tab(fn, spec["GLOBAL"])
        elif name == "ENV":
            ps, art = env_tab(fn)
        else:
            ps, art = generic_tab(name, fn, spec[name])
        slug = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")
        for i, p in enumerate(ps):   # most tabs share one background among their sub-tabs; ENV's differ
            a = art[i] if isinstance(art, list) else art
            arts[(name, p.sub)] = save(a, "bg_%s%s.png" % (slug, "_free" if isinstance(art, list) and p.sub == 1 else ""))
        pages += ps
    tabs = [p.tab(arts[(p.name, p.sub)]) for p in pages]
    repl = [{"key": P(k), "value": PARAMS[k]["options"]} for k in POPUPS]
    defs = definitions() + [{"key": k, "value": v[2]} for k, v in PICK_DEFS.items()]
    tui = {"pageData": {"version": 1, "componentDefinitions": {"version": 2, "importFiles": [], "localComponentDefinitions": defs},
                        "replacementStrings": repl, "info": {"version": 1, "type": "CompleteDescription"}, "tabs": tabs}}
    open(os.path.join(OUT, "TUI.json"), "w").write(dump(tui) + "\n")
    open(os.path.join(OUT, "Q-Links.json"), "w").write(dump(qlinks_for(pages)) + "\n")
    bad = [f for f in os.listdir(OUT) if re.search(r'[<>:"/\\|?*]', f)]
    assert not bad, "file names that exFAT rejects: %s" % bad
    low = {}
    for f in os.listdir(OUT):
        assert low.setdefault(f.lower(), f) == f, "names that differ only in case (the MPC drive is case-insensitive): %s" % f
    assert "object at" not in open(os.path.join(OUT, "TUI.json")).read()
    if "--preview" in sys.argv:
        dd = {x["key"]: x["value"] for x in defs}
        preview(pages, arts, dd)
        preview([p for p in pages if p.name == "PLAY"], arts, dd, open_list=POPUPS.index("play1") + 1)
        preview([p for p in pages if p.name == "PLAY"], arts, dd, keyboard=True, suffix="_keyboard")
        preview([p for p in pages if p.name == "OSC"], arts, dd, open_list=POPUPS.index("aliasing") + 1)
    print("wrote", OUT, "-", len(tabs), "pages (", len(TAB_ORDER), "keys),", len(os.listdir(OUT)), "files,", len(PICK_DEFS), "pick-lists")


if __name__ == "__main__":
    main()
