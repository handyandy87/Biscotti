#!/usr/bin/env python3
"""Runs mediatest's frame hooks with a long synthetic clip and a host screen."""

import pathlib
import subprocess
import tempfile

here = pathlib.Path(__file__).resolve().parent
source = (here / "main.cpp").read_text()
start = source.index("using Reader =")
reading = source[start:source.index("\nvoid paint()", start)]
hooks = []
for name in ("start", "frame", "exit"):
    start = source.index("    hooks." + name + " = [] {")
    end = source.index("\n    };", start) + len("\n    };")
    hooks.append(source[start:end])
fixture = r'''
#include "ClipRead.h"
#include <cassert>
#include <functional>
#include <memory>
#include <string>
unsigned reads, opens, screenFrames;
namespace Biscotti {
namespace Log { void info(const char*, ...) { } void error(const char*, ...) { } }
struct AppHooks { std::function<bool()> start; std::function<void()> frame, exit; };
}
namespace Biscotti::Media {
struct File::Impl { };
struct AudioDecoder::Impl { };
File::File() = default;
File::~File() = default;
bool File::open(const std::string&, const OpenOptions&) { ++opens; return true; }
bool File::read(Sample& sample) { ++reads; sample.kind = Kind::Audio; return true; }
std::string File::describe() const { return "synthetic audio"; }
double File::duration() const { return 3600; }
AudioDecoder::AudioDecoder() = default;
AudioDecoder::~AudioDecoder() = default;
bool AudioDecoder::decode(const Sample&, std::vector<Pcm>& pcm) {
    assert(pcm.empty());
    pcm.push_back({ 48000, 2, 2, 0, { 1, 2, 3, 4 } });
    return true;
}
bool AudioDecoder::flush(std::vector<Pcm>&) { return true; }
}
struct Rect { int x, y, width, height; };
struct Layout { Rect rect; bool overlay; };
struct Screen {
    Screen(Layout, Layout) { }
    bool start() { return true; }
    const char* error() { return ""; }
    void frame() { ++screenFrames; }
};
std::unique_ptr<Screen> screen;
std::string clipPath = "fixture";
bool passed = false, painted = false;
READING
void paint() { painted = true; }
int main() {
    Biscotti::AppHooks hooks;
HOOKS
    assert(hooks.start());
    assert(!opens && !reads);
    for (unsigned frame = 0; frame < 1000; ++frame) {
        unsigned before = reads;
        hooks.frame();
        assert(reads - before <= 8 && screenFrames == frame + 1);
    }
    assert(opens == 1 && reads == 8000 && !readDone && !painted);
    hooks.exit();
    hooks.frame();
    assert(!reader && !screen && reads == 8000);
}
'''.replace("READING", reading).replace("HOOKS", "\n".join(hooks))
with tempfile.TemporaryDirectory() as work:
    path = pathlib.Path(work)
    (path / "test.cpp").write_text(fixture)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I" + str(here),
                    "-I" + str(here.parent.parent / "media"), str(path / "test.cpp"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=10)
print("mediatest frame-test: ok")
