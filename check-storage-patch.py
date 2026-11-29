#!/usr/bin/env python3
"""Apply the pinned patch offline to touched files only and compile its cache startup branch."""

import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile


def run(command, **kwargs):
    print(shlex.join(map(str, command)), flush=True)
    subprocess.run(command, check=True, **kwargs)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: check-storage-patch.py PINNED_SOURCE")
    here = Path(__file__).resolve().parent
    source = Path(sys.argv[1]).resolve()
    pin = re.search(r"^webkitty_commit=(\w+)$", (here / "fetch.sh").read_text(), re.M)[1]
    patch = here / "webkitty.patch"
    paths = re.findall(r"^diff --git a/(\S+) b/(\S+)$", patch.read_text(), re.M)
    build = here / "build"
    build.mkdir(exist_ok=True)
    target = Path(tempfile.mkdtemp(prefix="storage-patch-", dir=build))
    env = dict(os.environ, GIT_NO_LAZY_FETCH="1", GIT_OPTIONAL_LOCKS="0")
    for old, new in paths:
        if old != new or ".." in Path(old).parts:
            sys.exit(f"unsupported patch path: {old} -> {new}")
        # The source checkout may already contain the overlay; read its pinned Git objects.
        data = subprocess.run(["git", "--no-optional-locks", "-C", str(source), "show", f"{pin}:{old}"],
                              check=True, capture_output=True, env=env).stdout
        dest = target / old
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        overlay = here / "port" / old
        if overlay.is_file():
            shutil.copyfile(overlay, dest)
    print(f"Copied {len(paths)} touched files from {pin}, then matching overlay files", flush=True)
    # fetch.sh uses git apply's default strip level of one after copying the overlay.
    base = ["patch", "--batch", "--fuzz=0", "-p1", "-d", str(target), "-i", str(patch)]
    for dry in (True, False):
        with (target / ("dry-run.log" if dry else "apply.log")).open("w") as log:
            run(base + (["--dry-run"] if dry else []), stdout=log, stderr=subprocess.STDOUT)
    manager = target / "Source/WebCore/platform/network/curl/CurlCacheManager.cpp"
    text = manager.read_text()
    branch = re.search(r"    if \(index.state == DiskCacheIndexState::Other\) \{.*?^    \}", text, re.M | re.S)
    if not branch or "moveFolderAside" in text:
        sys.exit("missing startup branch or whole-cache retirement remains")
    header = manager.with_suffix(".h").read_text()
    if "moveFolderAside" in header:
        sys.exit("whole-cache retirement declaration remains")
    (target / "DiskCacheFallback.inc").write_text(branch[0] + "\n")
    binary = target / "disk-cache-startup-test"
    run(["c++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + str(target),
         "-I" + str(here / "port/Source/WebCore/platform/wiiu"), "-o", str(binary),
         str(here / "webtest/disk-cache-startup-test.cpp")])
    run([str(binary)])
    print(f"Patch dry-run, real application and native startup check passed: {target}")


if __name__ == "__main__":
    main()
