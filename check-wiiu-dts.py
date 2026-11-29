#!/usr/bin/env python3
"""Checks docs/sdk/window-wiiu.d.ts against the bridge's own sources.

The version in the file's first comment is BridgeVersion.h's. Every key the capabilities JSON in
BridgeCapabilities.h writes is a member of the declared capability interfaces, and the other way
round. The top level keys match WiiUCapabilities exactly. The TV key map, the UI sound names and the
rumble patterns match the tables the bridge builds them from. Each object's literal version in the
declarations and in its script, and the versions window-wiiu.md states, are the constants. The
markdown carries no source line numbers. The chat update comment counts the fields it declares.

    check-wiiu-dts.py [--root DIR]

Run from webkit/ or with --root at webkit/.
"""

import argparse
import os
import re
import sys

PORT = "port/Source/WebKitLegacy/wiiu"

# The declared interface, the header with its version constant, the constant, and the header whose
# script says the version again, if there is one.
VERSIONS = {
    "WiiUApp": ("AppBridge.h", "kAppVersion", "AppBridge.h"),
    "WiiUCookies": ("CookieBridge.h", "kCookiesVersion", "CookieBridge.h"),
    "WiiUChat": ("ChatBridge.h", "kChatVersion", "ChatBridge.h"),
    "WiiUTrailer": ("TrailerBridge.h", "kTrailerVersion", "TrailerBridge.h"),
    "WiiUWake": ("Wake.h", "kVersion", "WakeBridge.h"),
    "WiiUCommunity": ("Community.h", "kVersion", "CommunityBridge.h"),
    "WiiUIdle": ("BridgeCapabilities.h", "kIdleVersion", "IdleBridge.h"),
    "WiiUDiscovery": ("Discovery.h", "kVersion", None),
}


def read(root, path):
    with open(os.path.join(root, path), encoding="utf-8") as handle:
        return handle.read()


def interface_body(dts, name):
    match = re.search(r"interface %s\s*\{(.*?)\n\}" % name, dts, re.S)
    return match.group(1) if match else None


def members(body):
    return set(re.findall(r"^\s*(?:readonly\s+)?(\w+)\??\s*:", body, re.M))


def union_values(dts, name):
    match = re.search(r"type %s =(.*?);" % name, dts, re.S)
    return set(re.findall(r'"(\w+)"', match.group(1))) if match else None


def check(root):
    problems = []
    dts = read(root, "docs/sdk/window-wiiu.d.ts")
    version = read(root, PORT + "/BridgeVersion.h")
    parts = [re.search(r"kBridge%s\s*=\s*(\d+)" % part, version) for part in ("Major", "Minor", "Patch")]
    if not all(parts):
        return ["BridgeVersion.h: no version found"]
    want = ".".join(part.group(1) for part in parts)
    head = re.search(r"window\.wiiu at (\d+\.\d+\.\d+)", dts)
    if not head or head.group(1) != want:
        problems.append("window-wiiu.d.ts says version %s, BridgeVersion.h says %s" % (head.group(1) if head else "none", want))

    caps = read(root, PORT + "/BridgeCapabilities.h")
    start = caps.index('out += "{\\"player\\":"')
    body = caps[start:]
    json_keys = set(re.findall(r'\\"(\w+)\\":', body)) | set(re.findall(r'flag\("(\w+)"', body))
    top = set(re.findall(r'^ {0,4}out \+= "\{?,?\\"(\w+)\\":\[?";', body, re.M))
    top |= set(re.findall(r'^    flag\("(\w+)"', body, re.M))
    declared = set()
    for name in re.findall(r"interface (WiiU\w*Capability|WiiUCapabilities)\b", dts):
        declared |= members(interface_body(dts, name) or "")
    for key in sorted(json_keys - declared):
        problems.append("capabilities writes '%s', window-wiiu.d.ts doesn't declare it" % key)
    capbody = interface_body(dts, "WiiUCapabilities") or ""
    capdecl = members(capbody)
    starts = [(m.start(), m.group(1)) for m in re.finditer(r'^ {0,4}out \+= "\{?,?\\"(\w+)\\":\[?";', body, re.M)]
    for index, (at, key) in enumerate(starts):
        end = starts[index + 1][0] if index + 1 < len(starts) else len(body)
        segment = body[at:end]
        if "capabilityJSON" in segment:
            continue
        written = (set(re.findall(r'\\"(\w+)\\":', segment)) | set(re.findall(r'^ {8,}flag\("(\w+)"', segment, re.M))) - {key}
        line = re.search(r"^\s*(?:readonly\s+)?%s\??\s*:([^;]*);" % key, capbody, re.M)
        types = re.findall(r"WiiU\w*Capability", line.group(1)) if line else []
        if not types:
            continue
        own = set()
        for name in types:
            own |= members(interface_body(dts, name) or "")
        for member in sorted(written - own):
            problems.append("capabilities writes '%s.%s', %s doesn't declare it" % (key, member, "/".join(types)))
        for member in sorted(own - written):
            problems.append("%s declares '%s', the bridge doesn't write it under '%s'" % ("/".join(types), member, key))
    for key in sorted(top - capdecl):
        problems.append("capabilities has '%s' at the top, WiiUCapabilities lacks it" % key)
    for key in sorted(capdecl - top):
        problems.append("WiiUCapabilities declares '%s', the bridge doesn't write it" % key)

    keys = set(re.findall(r'\{\s*"(\w+)",\s*\d+\s*\}', read(root, PORT + "/AppBridge.h")))
    declared_keys = members(interface_body(dts, "WiiUAppKeys") or "")
    if keys != declared_keys:
        problems.append("WiiUAppKeys differs from kAppKeys: %s" % sorted(keys ^ declared_keys))

    sounds = set(re.findall(r'\{\s*"(\w+)",\s*"(?:SE_\w+)?"\s*\}', read(root, "present/UiSoundActions.h")))
    if sounds != union_values(dts, "WiiUSoundName"):
        problems.append("WiiUSoundName differs from kUiActions: %s" % sorted(sounds ^ (union_values(dts, "WiiUSoundName") or set())))

    patterns = re.search(r"patterns \{([^}]*)\}", read(root, "present/PageRemotes.h"))
    want_patterns = set(re.findall(r'"(\w+)"', patterns.group(1))) if patterns else set()
    if want_patterns != union_values(dts, "WiiURumblePattern"):
        problems.append("WiiURumblePattern differs from PageRemotes.h: %s" % sorted(want_patterns ^ (union_values(dts, "WiiURumblePattern") or set())))

    wanted = {}
    for name, (header, constant, script) in VERSIONS.items():
        found = re.search(r"constexpr int %s\s*=\s*(\d+)" % constant, read(root, PORT + "/" + header))
        declared = re.search(r"readonly version:\s*(\d+);", interface_body(dts, name) or "")
        if not found:
            problems.append("%s: no %s" % (header, constant))
            continue
        wanted[name] = found.group(1)
        literal = re.search(r"version: \{ value: (\d+)", read(root, PORT + "/" + script)) if script else None
        if literal and literal.group(1) != found.group(1):
            problems.append("%s's script says version %s, %s says %s" % (script, literal.group(1), constant, found.group(1)))
        if not declared or declared.group(1) != found.group(1):
            problems.append("%s declares version %s, %s says %s" % (name, declared.group(1) if declared else "none", constant, found.group(1)))

    words = ["zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"]
    said = re.search(r"wiiu\.chat\.update\(\) takes; the app gets these (\w+),", dts)
    info = len(members(interface_body(dts, "WiiUChatInfo") or ""))
    if not said or said.group(1) != (words[info] if info < len(words) else str(info)):
        problems.append("the WiiUChatInfo comment says %s fields, the interface has %d" % (said.group(1) if said else "none", info))

    doc = read(root, "docs/sdk/window-wiiu.md")
    discovery = read(root, PORT + "/DiscoveryBinding.cpp")
    properties = set(re.findall(r'\{ "(\w+)", get\w+, nullptr, fixedProperty \}', discovery))
    declared = members(interface_body(dts, "WiiUDiscovery") or "")
    for key in sorted(properties - declared):
        problems.append("DiscoveryBinding writes '%s', WiiUDiscovery doesn't declare it" % key)
    limits = read(root, PORT + "/Discovery.h")
    starts = re.search(r"unsigned maxStarts \{ (\d+) \}", limits)
    refill = re.search(r"unsigned refillMs \{ (\d+) \}", limits)
    budget = re.search(r"A page gets (\w+)\s+starts, with one start restored every (\d+) seconds", doc)
    counts = {"six": "6"}
    if not budget or not starts or not refill or counts.get(budget.group(1), budget.group(1)) != starts.group(1) or int(budget.group(2)) * 1000 != int(refill.group(1)):
        problems.append("window-wiiu.md's discovery budget differs from Discovery::Limits")
    if "`BISCOTTI_DISCOVERY_STARTS=fixed`" not in doc or "16 starts per load with no refill" not in doc:
        problems.append("window-wiiu.md lacks discovery's fixed budget")
    for name, key in (("WiiUApp", "app"), ("WiiUChat", "chat"), ("WiiUWake", "wake"), ("WiiUTrailer", "trailer")):
        stated = re.search(r"`%s\.version` \| number \| [^|]*version, (\d+)\." % key, doc)
        if name in wanted and (not stated or stated.group(1) != wanted[name]):
            problems.append("window-wiiu.md says %s.version is %s, the code says %s" % (key, stated.group(1) if stated else "nothing", wanted[name]))
    chat = re.search(r"### Chat(.*?)\n### ", doc, re.S)
    chat_version = re.search(r"\| `version` \| property, number \| (\d+)\. \|", chat.group(1)) if chat else None
    if "WiiUChat" in wanted and (not chat_version or chat_version.group(1) != wanted["WiiUChat"]):
        problems.append("window-wiiu.md's Chat table says version %s, the code says %s" % (chat_version.group(1) if chat_version else "nothing", wanted["WiiUChat"]))
    for ref in sorted(set(re.findall(r"`[\w/]+\.(?:cpp|h):\d+", doc))):
        problems.append("window-wiiu.md has a source line number, %s`" % ref)
    return problems


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", default=os.path.dirname(os.path.abspath(__file__)))
    args = parser.parse_args()
    problems = check(args.root)
    for problem in problems:
        print("check-wiiu-dts: " + problem)
    if problems:
        return 1
    print("check-wiiu-dts: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
