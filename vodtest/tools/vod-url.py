#!/usr/bin/env python3
"""Writes a fresh usher URL for a public Twitch VOD into vodtest's config.txt, mode 0600.

    ALL_PROXY=socks5h://127.0.0.1:1080 vodtest/tools/vod-url.py <VOD id> <config.txt>

It asks gql.twitch.tv for the VOD's playback access token the way the site's player does, with
PlaybackAccessToken and videoPlaybackAccessToken, builds the usher master URL from it and checks
the master answers. The file gets a vod= line, and any other lines already in it stay. The token
and the URL never get printed. curl makes the requests, so they go through the proxy ALL_PROXY
names. The token doesn't last long, so this runs right before the console does.
"""

import json
import os
import random
import subprocess
import sys
import urllib.parse

CLIENT_ID = "kimne78kx3ncx6brgo4mv6wki5h1ko"
QUERY = """query PlaybackAccessToken_Template($login: String!, $isLive: Boolean!, $vodID: ID!, $isVod: Boolean!, $playerType: String!, $platform: String!) {
  streamPlaybackAccessToken(channelName: $login, params: {platform: $platform, playerBackend: "mediaplayer", playerType: $playerType}) @include(if: $isLive) {
    value
    signature
    __typename
  }
  videoPlaybackAccessToken(id: $vodID, params: {platform: $platform, playerBackend: "mediaplayer", playerType: $playerType}) @include(if: $isVod) {
    value
    signature
    __typename
  }
}"""


def curl(arguments, data=None):
    """Runs curl and gives back its status line's code and the body, never echoing either."""
    command = ["curl", "--silent", "--show-error", "--max-time", "30", "--write-out", "\n%{http_code}"] + arguments
    result = subprocess.run(command, input=data, capture_output=True)
    if result.returncode:
        sys.exit(f"curl failed: {result.stderr.decode(errors='replace').strip()}")
    body, _, code = result.stdout.rpartition(b"\n")
    return int(code or 0), body


def main():
    if len(sys.argv) != 3 or not sys.argv[1].isdigit():
        sys.exit("vod-url.py <VOD id> <config.txt>")
    vod, out = sys.argv[1], sys.argv[2]
    if not os.environ.get("ALL_PROXY"):
        print("no ALL_PROXY, so the requests go out directly")

    variables = {"login": "", "isLive": False, "vodID": vod, "isVod": True, "playerType": "site", "platform": "web"}
    request = json.dumps({"operationName": "PlaybackAccessToken_Template", "query": QUERY, "variables": variables})
    code, body = curl(["--request", "POST", "--header", f"Client-ID: {CLIENT_ID}", "--header",
                       "Content-Type: application/json", "--data-binary", "@-", "https://gql.twitch.tv/gql"],
                      request.encode())
    if code != 200:
        sys.exit(f"gql answered {code}")
    try:
        token = json.loads(body)["data"]["videoPlaybackAccessToken"]
    except (ValueError, KeyError, TypeError):
        token = None
    if not token or not token.get("value") or not token.get("signature"):
        sys.exit(f"no playback token for VOD {vod}: it may be private, deleted or subscriber-only")

    params = {"allow_source": "true", "allow_audio_only": "true", "p": str(random.randint(0, 999999)),
              "player_backend": "mediaplayer", "playlist_include_framerate": "true",
              "sig": token["signature"], "token": token["value"]}
    url = f"https://usher.ttvnw.net/vod/{vod}.m3u8?" + urllib.parse.urlencode(params)

    code, body = curl(["--config", "-"], f'url = "{url}"\n'.encode())
    if code != 200 or b"#EXTM3U" not in body:
        sys.exit(f"usher answered {code} for VOD {vod}")
    variants = body.count(b"#EXT-X-STREAM-INF")

    kept = []
    if os.path.exists(out):
        with open(out) as file:
            kept = [line.rstrip("\r\n") for line in file if not line.startswith("vod=")]
    descriptor = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    os.fchmod(descriptor, 0o600)
    with os.fdopen(descriptor, "w") as file:
        for line in kept:
            file.write(line + "\n")
        file.write(f"vod={url}\n")
    print(f"vod= for VOD {vod} written to {out}, the master lists {variants} variants")


if __name__ == "__main__":
    main()
