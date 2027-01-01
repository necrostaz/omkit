"""The emulator cases' metadata, kept apart from cases.py so that marking a case does not touch its dictionary.

feature  - the one main topic of a case and the owner of its expectations: a change to the lines a topic writes or to
           its steps in the camera's menus is made together with the cases of that topic. A case's own "feature" key
           wins; otherwise the first rule of FEATURES whose pattern matches the whole name gives it. The runner refuses
           a case without a feature.
tags     - further topics: the rules of TAGS (by name), the explicit list EXPLICIT and a case's own "tags". The runner
           adds "smoke" (SMOKE), "private" (a case of an extension), "sessions" (a case of several power-ons), "slow" (its
           last measured run took longer than SLOW_S seconds).

Choosing by topic: emu.py run --tag T[,T...] takes the cases whose feature or tags are among them.
"""
import re

FEATURES = [
    (r"good|nofile|magic|sum|abi|short|unaligned|empty|header|long|okheld|nosections|latebits", "loader"),
    (r"again|latefile|exhaust|shoot.*|mtprestart", "core"),
    (r"pending|leverhold", "power"),
    (r"ini|relkeys", "ini"),
    (r"debug.*|uiscript|uiplay", "debugsvc"),
    (r"modpage.*", "ext"),
    (r"mod.*", "modules"),
    (r"ext|draw.*", "ext"),
    (r"prof.*", "creatprf"),
    (r"film.*|presets|maskcard|stocksliders", "filmlook"),
    (r"fx.*|lens.*", "fx"),
    (r"dsp.*", "dsp"),
    (r"isp.*", "isptest"),
]

TAGS = [
    (r".*(grain|mask).*", "grain"),
    (r".*(lens|pinhole|zoneplate).*", "lens"),
    (r".*optics.*", "optics"),
    (r"fxraw.*", "fxraw"),
    (r"prof.*|film.*|draw.*|modpage.*|uiscript|uiplay", "ui"),
    (r".*touch", "touch"),
    (r"shoot.*", "shoot"),
    (r"dsp(new|gone)|mtprestart", "debugsvc"),
]

EXPLICIT: dict[str, tuple[str, ...]] = {"filmart": ("art",)}

# A short set that touches every part once: the loader, a refusal, a module, the settings, a colour profile, the looks,
# the effects in RAW, the grain
SMOKE = ("good", "magic", "mod", "ini", "prof", "presets", "fx", "filmgrain")

SLOW_S = 25.0


def feature(name: str, case: dict) -> str | None:
    if case.get("feature"):
        return case["feature"]
    return next((f for pat, f in FEATURES if re.fullmatch(pat, name)), None)


def tags(name: str) -> set[str]:
    return {t for pat, t in TAGS if re.fullmatch(pat, name)} | set(EXPLICIT.get(name, ())) | (
        {"smoke"} if name in SMOKE else set())
