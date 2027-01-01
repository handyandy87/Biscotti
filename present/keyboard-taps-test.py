#!/usr/bin/env python3
# The keyboard's key taps come from the console's own keyboard (nn::swkbd), so the only way an app
# could silence one is by reaching the keyboard code with the UI sounds' gate or by lowering a volume
# the keyboard shares. This reads the sources and fails when either is there: no sound, mute or
# volume name in the keyboard code, no master or device volume call in any app, the Sounds switch
# and the playback hold ending in AppSounds::play() and nothing else, and nothing in an app or its
# page that plays a keyboard action for a key tap. Runs on any machine with python3.
# make keyboard-taps-test runs it.

import re
import sys
from pathlib import Path

root = Path(sys.argv[1] if len(sys.argv) > 1 else "..").resolve()
failures = []


def read(path):
    try:
        return (root / path).read_text(errors="replace")
    except OSError:
        failures.append(f"{path}: can't read it")
        return ""


def check(ok, what):
    if not ok:
        failures.append(what)


def code_of(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


# The keyboard code knows nothing about sounds.
keyboard_files = ["webkit/present/KeyboardFlow.h", "webkit/present/KeyboardText.h",
                  "webkit/present/SwkbdKeys.h", "webkit/present/KeyboardLocale.h"]
sound_words = re.compile(r"AppSounds|UiSound|UI_SOUNDS|PageSounds|\bmute\b|muted|m_sounds|AXSet\w*Volume|AXSetMasterVolume", re.I)
for name in keyboard_files:
    hit = sound_words.search(code_of(read(name)))
    check(not hit, f"{name}: names a sound or volume ({hit.group(0) if hit else ''})")

# Screen.cpp holds the swkbd calls and the rest of the screen; only its keyboard section is checked.
screen = code_of(read("webkit/present/Screen.cpp"))
for match in re.finditer(r"[^\n]*nn::swkbd::[^\n]*", screen):
    check(not sound_words.search(match.group(0)), f"Screen.cpp: a swkbd line names a sound: {match.group(0).strip()}")
check("nn::swkbd::Create" in screen, "Screen.cpp: no nn::swkbd::Create, so the keyboard isn't the console's")

# No app, the engine or Biscotti Web lowers a volume the system keyboard shares.
volume_calls = re.compile(r"AXSetMasterVolume|AXSetDeviceVolume|AXSetDeviceLinearUpsampler|AXSetDefaultMixerSelect|SYSSetMute|OSSetMute|nn::swkbd::\w*Volume")
apps = {
    "RedditU": ["wiiu/RedditU/src", "wiiu/RedditU/data/web"],
    "LitefinU": ["wiiu/LitefinU/src", "wiiu/LitefinU/overrides"],
    "Twitch": ["wiiu/TwitchU/src", "wiiu/TwitchU/web"],
    "Spotify ConnectU": ["wiiu/SpotifyConnectU/src", "wiiu/SpotifyConnectU/data/web"],
    "Biscotti Web": ["wiiu/BiscottiWeb/src", "wiiu/BiscottiWeb/testpages"],
    "engine": ["webkit/present"],
}
for app, dirs in apps.items():
    for folder in dirs:
        base = root / folder
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix not in (".cpp", ".h", ".js", ".mjs") or "test" in path.parts or path.name.endswith(("-test.cpp", ".test.mjs")):
                continue
            if "node_modules" in path.parts:
                continue
            hit = volume_calls.search(code_of(path.read_text(errors="replace")))
            check(not hit, f"{app}: {path.relative_to(root)} calls {hit.group(0) if hit else ''}")

# The held state (Sounds switch off, UI_SOUNDS unset, playback hold) only decides whether
# AppSounds::play() starts a sound. It never reaches AX outside the bank's own voices.
sounds = code_of(read("webkit/present/AppSounds.cpp"))
check(not volume_calls.search(sounds), "AppSounds.cpp: lowers a device or master volume")
header = read("webkit/present/AppSounds.h")
check("m_gate.setMuted" in header and "bool play(UiAction" in header, "AppSounds.h: the mute and play() moved, so recheck where the gate is")

# An app's engine thread doesn't play a keyboard action on a key tap; only a page may ask for one.
for app, path in [("RedditU", "wiiu/RedditU/src/EngineThread.cpp"), ("LitefinU", "wiiu/LitefinU/src/EngineThread.cpp"),
                  ("Twitch", "wiiu/TwitchU/src/EngineThread.cpp"), ("Spotify ConnectU", "wiiu/SpotifyConnectU/src/EngineThread.cpp")]:
    text = code_of(read(path))
    hit = re.search(r"UiAction::Keyboard\w*|SE_SKB\w*", text)
    check(not hit, f"{app}: {path} plays {hit.group(0) if hit else ''}")

# A page's mute only goes through window.wiiu.sound.mute, which holds the app's UI sounds.
for app, path in [("RedditU", "wiiu/RedditU/data/web/page.js"), ("LitefinU", "wiiu/LitefinU/overrides/wiiu-overrides.js"),
                  ("Spotify ConnectU", "wiiu/SpotifyConnectU/data/web/page.js")]:
    text = code_of(read(path))
    for hit in re.finditer(r"\b(\w+(?:\.\w+)*)\s*\.\s*mute\s*\(", text):
        check(hit.group(1) in ("s", "window.wiiu.sound", "sound", "wiiu.sound", "window.wiiu.sound"),
              f"{app}: {path} mutes through {hit.group(1)}")
    check(not re.search(r"(?:play|sound)\w*\(\s*['\"]keyboard", text), f"{app}: {path} plays a keyboard sound for a key")

if failures:
    for line in failures:
        print("keyboard-taps-test: FAIL " + line, file=sys.stderr)
    sys.exit(1)
print("keyboard-taps-test: ok, nothing reaches the keyboard's taps in " + ", ".join(apps))
