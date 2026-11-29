#!/usr/bin/env python3
"""check-wiiu-dts.py on copies of the real sources with one thing changed each."""

import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "check-wiiu-dts.py")
PORT = "port/Source/WebKitLegacy/wiiu"
FILES = ["docs/sdk/window-wiiu.d.ts", PORT + "/BridgeVersion.h", PORT + "/BridgeCapabilities.h",
         PORT + "/AppBridge.h", "present/UiSoundActions.h", "present/PageRemotes.h", "docs/sdk/window-wiiu.md",
         PORT + "/CookieBridge.h", PORT + "/ChatBridge.h", PORT + "/TrailerBridge.h", PORT + "/Wake.h", PORT + "/Discovery.h", PORT + "/WakeBridge.h", PORT + "/IdleBridge.h",
         PORT + "/Community.h", PORT + "/CommunityBridge.h", PORT + "/DiscoveryBinding.cpp"]

failures = []


def run(edit=None):
    with tempfile.TemporaryDirectory() as root:
        for name in FILES:
            os.makedirs(os.path.dirname(os.path.join(root, name)), exist_ok=True)
            shutil.copy(os.path.join(HERE, name), os.path.join(root, name))
        if edit:
            path, old, new, *rest = edit
            full = os.path.join(root, path)
            text = open(full, encoding="utf-8").read()
            if old not in text:
                failures.append("test setup: %r not in %s" % (old, path))
            start = text.index(rest[0]) if rest and rest[0] in text else 0
            open(full, "w", encoding="utf-8").write(text[:start] + text[start:].replace(old, new, 1))
        done = subprocess.run([sys.executable, SCRIPT, "--root", root], capture_output=True, text=True)
        return done.returncode, done.stdout


def expect(name, edit, code, needle=""):
    got, out = run(edit)
    if got != code or needle not in out:
        failures.append("%s: exit %d, output %r" % (name, got, out))


expect("real tree passes", None, 0, "ok")
expect("discovery retry getter missing", ("docs/sdk/window-wiiu.d.ts", "    readonly nextStartSeconds: number;\n", ""), 1, "nextStartSeconds")
expect("discovery budget stale", ("docs/sdk/window-wiiu.md", "A page gets six", "A page gets 16"), 1, "discovery budget")
expect("discovery refill stale", ("docs/sdk/window-wiiu.md", "restored every 20 seconds", "restored every 10 seconds"), 1, "discovery budget")
expect("discovery fixed mode missing", ("docs/sdk/window-wiiu.md", "`BISCOTTI_DISCOVERY_STARTS=fixed`", "`BISCOTTI_DISCOVERY_STARTS=other`"), 1, "fixed budget")
expect("declared member dropped", ("docs/sdk/window-wiiu.d.ts", "    readonly captions: boolean;\n", ""), 1, "captions")
expect("stale version", ("docs/sdk/window-wiiu.d.ts", "at 1.27.0", "at 1.18.0"), 1, "version")
expect("member declared under the wrong interface", ("docs/sdk/window-wiiu.d.ts", "    readonly sticks: boolean;\n",
       "    readonly sticks: boolean;\n    readonly captions: boolean;\n"), 1, "WiiUGamepadCapability declares 'captions'")
expect("nested key another interface declares", (PORT + "/BridgeCapabilities.h", 'flag("sticks", capabilities.input.sticks);',
       'flag("captions", capabilities.input.sticks);'), 1, "capabilities writes 'gamepad.captions'")
expect("capability the bridge lacks", ("docs/sdk/window-wiiu.d.ts", "    readonly exit: boolean;\n    readonly discovery",
       "    readonly exit: boolean;\n    readonly bogus: boolean;\n    readonly discovery"), 1, "bogus")
expect("new bridge capability", (PORT + "/BridgeCapabilities.h", '    flag("webAudio", capabilities.webAudio);',
       '    flag("webAudio", capabilities.webAudio);\n    flag("newThing", true);'), 1, "newThing")
expect("key code table", (PORT + "/AppBridge.h", '{ "Info", 457 }', '{ "Info", 457 }, { "Guide", 9 }'), 1, "WiiUAppKeys")
expect("rumble pattern", ("present/PageRemotes.h", '"hover", "select"', '"hover", "tap", "select"'), 1, "WiiURumblePattern")
expect("chat version in the declarations", ("docs/sdk/window-wiiu.d.ts", "readonly version: 6;", "readonly version: 3;"), 1, "WiiUChat")
expect("chat version in the markdown table", ("docs/sdk/window-wiiu.md", "`window.wiiu.chat`'s own version, 6.", "`window.wiiu.chat`'s own version, 3."), 1, "chat.version")
expect("chat version in the markdown section", ("docs/sdk/window-wiiu.md", "| `version` | property, number | 6. |", "| `version` | property, number | 3. |", "### Chat"), 1, "Chat table")
expect("a source line number in the markdown", ("docs/sdk/window-wiiu.md", "`CookieBridge.h` |", "`CookieBridge.h:33` |"), 1, "line number")
expect("a new version constant", (PORT + "/Wake.h", "constexpr int kVersion = 1;", "constexpr int kVersion = 2;"), 1, "WiiUWake")
expect("the chat info comment's count", ("docs/sdk/window-wiiu.d.ts", "these nine, trimmed", "these six, trimmed"), 1, "WiiUChatInfo")
expect("a script's own version", (PORT + "/ChatBridge.h", "version: { value: 6,", "version: { value: 3,"), 1, "ChatBridge.h's script")

if failures:
    print("\n".join(failures))
    sys.exit(1)
print("check-wiiu-dts-test: ok")
