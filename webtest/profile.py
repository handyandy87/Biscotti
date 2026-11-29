#!/usr/bin/env python3
# Reads the profile webtest writes to sd:/wiiu/webtest/profile.bin (present/profiler.cpp has the format)
# and says where the samples landed, by function, against the ELF of the same build.
#
#   profile.py PROFILE ELF                  every sample
#   profile.py PROFILE ELF --span frame:2   only the samples inside frame 2
#   profile.py PROFILE ELF --step paint     only the ones taken while the engine was on paint
#
# Every sample has the followed thread's calls, whether it was running or not, so the function
# tables are wall-clock time.
#
#   --running       only the samples where the followed thread was running
#   --waiting       only the ones where it was waiting
#   --top N         rows in each function table
#   --tree [TEXT]   the calls as a tree, from the first frame whose function has TEXT in its name
#   --min PERCENT   the smallest share of the samples the tree shows
#   --folded FILE   one line per call stack with its count, for flame graph tools
#   --lines N       file and line of the N busiest PCs, with what got inlined there
#   --jit-area A:B  where the JIT's pool is, from the engine's "regexp jit: pool" line, 0x1800000:0x2800000
#                   by default; the first 2 MiB is "jit:thunk" and the rest "jit:code"
#
# A return address stands for the call just before it, so it's looked up 4 bytes back. When the
# function a sample stopped in hasn't saved its return address yet, the chain on the stack skips
# its caller, and LR has it, so LR goes in whenever it's neither the chain's first address nor
# inside the function itself.

import argparse
import bisect
import collections
import os
import re
import struct
import subprocess
import sys

TOOLS = os.path.join(os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitPPC", "bin")
MAGIC = 0x57505246
HEADER_WORDS = 14
SAMPLE_WORDS = 7
RUNNING = 1
WALKED = 2
TRUNCATED = 4
BAD_LINK = 8
JIT_AREA = (0x01800000, 0x02800000)
JIT_THUNKS = 0x200000
STATES = {1: "ready", 2: "running", 4: "waiting", 8: "dead"}

Sample = collections.namedtuple("Sample", "time context step pc lr flags other frames")
Span = collections.namedtuple("Span", "label number start end")
Thread = collections.namedtuple("Thread", "address low high name")
Module = collections.namedtuple("Module", "text size name")


class Profile:
    def __init__(self, path):
        with open(path, "rb") as file:
            data = file.read()
        self.offset = 0

        def words(count):
            values = struct.unpack_from(">%dI" % count, data, self.offset)
            self.offset += 4 * count
            return values

        def text():
            (length,) = words(1)
            value = data[self.offset:self.offset + length].decode("utf-8", "replace")
            self.offset += (length + 3) & ~3
            return value

        header = words(HEADER_WORDS)
        if header[0] != MAGIC or header[1] != 2:
            sys.exit("%s isn't a version 2 webtest profile" % path)
        (_, _, self.rate, self.period, self.anchor, self.followed, sample_words, count, self.dropped, spans,
         strings, threads, modules, symbols) = header
        raw = words(sample_words)
        self.samples = []
        at = 0
        while at < len(raw):
            time, context, step, pc, lr, flags_depth, other = raw[at:at + SAMPLE_WORDS]
            depth = flags_depth & 0xFFFF
            frames = raw[at + SAMPLE_WORDS:at + SAMPLE_WORDS + depth]
            self.samples.append(Sample(time, context, step, pc, lr, flags_depth >> 16, other, frames))
            at += SAMPLE_WORDS + depth
        if len(self.samples) != count:
            sys.exit("%s says %d samples but holds %d" % (path, count, len(self.samples)))
        self.spans = [Span(*words(4)) for _ in range(spans)]
        self.strings = {}
        for _ in range(strings):
            (address,) = words(1)
            self.strings[address] = text()
        self.threads = {}
        for _ in range(threads):
            thread = Thread(*words(4))
            self.threads[thread.address] = thread
        self.modules = []
        for _ in range(modules):
            text_address, size = words(2)
            self.modules.append(Module(text_address, size, text()))
        self.symbols = {}
        for _ in range(symbols):
            (address,) = words(1)
            self.symbols[address] = text()

    def ms(self, ticks):
        return ticks * 1000.0 / self.rate

    def step(self, sample):
        return self.strings.get(sample.step, "?") if sample.step else "-"

    def name(self, context):
        thread = self.threads.get(context)
        if thread:
            return self.strings.get(thread.name) or "(no name %08x)" % thread.address
        return "[no thread, context %08x]" % context

    def running(self, sample):
        """What the core was running when the alarm went off."""
        return self.name(self.followed) if sample.flags & RUNNING else self.name(sample.context)

    def state(self, sample):
        if sample.flags & RUNNING:
            return "running"
        return STATES.get((sample.flags >> 8) & 0xFF, "state %d" % ((sample.flags >> 8) & 0xFF))


class Symbols:
    """webtest's functions from the ELF, moved to where the loader put them, and Cafe OS's names
    for everything else."""

    def __init__(self, elf, profile, jit_area=JIT_AREA):
        self.jit_low, self.jit_high = jit_area
        self.llint = None
        listing = subprocess.run([os.path.join(TOOLS, "powerpc-eabi-nm"), "-n", "-S", "-C", "--defined-only", elf],
                                 capture_output=True, text=True, check=True).stdout
        pattern = re.compile(r"^([0-9a-f]{8}) (?:([0-9a-f]{8}) )?([tTwW]) (.+)$")
        self.starts = []
        self.ends = []
        self.names = []
        anchor = None
        llint = {}
        for line in listing.splitlines():
            match = pattern.match(line)
            if not match:
                continue
            start = int(match[1], 16)
            size = int(match[2], 16) if match[2] else 0
            name = match[4]
            # wut's import stubs sit at 0xC0000000 in the ELF and never make it into the RPX as code.
            if start >= 0x10000000:
                continue
            if name == "profilerTick":
                anchor = start
            if name in ("jsc_llint_begin", "jsc_llint_end"):
                llint[name] = start
            if self.starts and self.starts[-1] == start:
                if size and self.ends[-1] == start:
                    self.ends[-1] = start + size
                    self.names[-1] = name
                continue
            self.starts.append(start)
            self.ends.append(start + size)
            self.names.append(name)
        if anchor is None:
            sys.exit("%s has no profilerTick, so it isn't the build that wrote the profile" % elf)
        self.slide = profile.anchor - anchor
        self.low = self.starts[0] + self.slide
        self.high = max(self.ends) + self.slide
        if len(llint) == 2:
            self.llint = (llint["jsc_llint_begin"] + self.slide, llint["jsc_llint_end"] + self.slide)
        self.profile = profile
        self.cache = {}

    def name(self, address):
        name = self.cache.get(address)
        if name is None:
            name = self.cache[address] = self.lookup(address)
        return name

    def lookup(self, address):
        # Compiled code has no symbols, so it gets a name for its range.
        if self.jit_low <= address < self.jit_high:
            return "jit:thunk" if address < self.jit_low + JIT_THUNKS else "jit:code"
        if self.llint and self.llint[0] <= address < self.llint[1]:
            return "llint:asm"
        if self.low <= address < self.high:
            link = address - self.slide
            index = bisect.bisect_right(self.starts, link) - 1
            if index >= 0:
                end = self.ends[index]
                if end == self.starts[index] and index + 1 < len(self.starts):
                    end = self.starts[index + 1]
                if link < end:
                    return self.names[index]
            return "[webtest %08x]" % link
        system = self.profile.symbols.get(address)
        if system:
            return system
        for module in self.profile.modules:
            if module.text <= address < module.text + module.size:
                return "[%s+%x]" % (module.name, address - module.text)
        return "[%08x]" % address

    def link(self, address):
        return address - self.slide


def stack(sample, symbols):
    """The functions a sample was inside, innermost first."""
    names = [symbols.name(sample.pc)]
    first = sample.frames[0] if sample.frames else None
    if sample.lr and sample.lr != first:
        caller = symbols.name(sample.lr - 4)
        if caller != names[0]:
            names.append(caller)
    names.extend(symbols.name(address - 4) for address in sample.frames)
    return names


GC = re.compile(r"JSC::(Heap|SlotVisitor|MarkedBlock|BlockDirectory|MarkedSpace|IncrementalSweeper|GCActivityCallback|"
                r"WeakBlock|WeakSet|HeapCell|LocalAllocator|Subspace|IsoSubspace|CompleteSubspace|ConservativeRoots|"
                r"MarkStack|Weak|CodeBlock::.*(visit|finalize))|JSC::.*(::visitChildren|::visitOutputConstraints)")
SLOW = ("JSC::", "llint_", "slow_path_", "operation", "WTF::", "bmalloc::", "Gigacage")


def classify(names):
    """Which of JIT code, the asm LLInt, GC, JSC's C++ and everything else a sample was in, by its
    innermost function, except that any collector function on the stack makes it GC."""
    if names[0] in ("jit:thunk", "jit:code"):
        return "jit"
    if names[0] == "llint:asm":
        return "llint"
    if any(GC.search(name) for name in names):
        return "gc"
    own = next((name for name in names if not name.startswith("[") and ".rpl|" not in name), "")
    return "jsc" if own.startswith(SLOW) else "other"


def short(name, width=110):
    """A function's name without its parameters, which in WebKit run to hundreds of characters."""
    name = name.replace("(anonymous namespace)", "{anon}")
    depth = 0
    index = 0
    while index < len(name):
        for operator in ("operator()", "operator<<=", "operator>>=", "operator<<", "operator>>", "operator<=",
                         "operator>=", "operator<", "operator>", "operator->"):
            if name.startswith(operator, index):
                index += len(operator)
                break
        else:
            character = name[index]
            if character == "<":
                depth += 1
            elif character == ">":
                depth -= 1
            elif character == "(" and depth <= 0:
                name = name[:index]
                break
            index += 1
    return name if len(name) <= width else name[:width - 3] + "..."


def table(title, counter, total, top):
    print("\n%s" % title)
    for name, count in counter.most_common(top):
        print("  %7d %5.1f%%  %s" % (count, 100.0 * count / total, short(name)))


def tree(stacks, total, root_text, minimum):
    node = lambda: {"total": 0, "self": 0, "children": {}}
    root = node()
    outside = 0
    for names in stacks:
        path = names[::-1]
        if root_text:
            index = next((i for i, name in enumerate(path) if root_text in name), None)
            if index is None:
                outside += 1
                continue
            path = path[index:]
        here = root
        here["total"] += 1
        for name in path:
            here = here["children"].setdefault(name, node())
            here["total"] += 1
        here["self"] += 1
    if root_text:
        print("\ncalls from the first %s, %d samples (%d elsewhere)" % (root_text, root["total"], outside))
    else:
        print("\ncalls, %d samples" % root["total"])

    def show(children, depth):
        for name, child in sorted(children.items(), key=lambda item: -item[1]["total"]):
            if 100.0 * child["total"] / total < minimum:
                continue
            self_share = " self %.1f%%" % (100.0 * child["self"] / total) if child["self"] else ""
            print("  %5.1f%%%s %s%s" % (100.0 * child["total"] / total, self_share.ljust(12), "  " * depth, short(name, 90)))
            show(child["children"], depth + 1)

    show(root["children"], 0)


def main():
    parser = argparse.ArgumentParser(description="Where webtest's profile samples landed.")
    parser.add_argument("profile")
    parser.add_argument("elf")
    parser.add_argument("--span", help="LABEL:NUMBER, frame:2 for example")
    parser.add_argument("--step")
    parser.add_argument("--running", action="store_true")
    parser.add_argument("--waiting", action="store_true")
    parser.add_argument("--top", type=int, default=40)
    parser.add_argument("--tree", nargs="?", const="", default=None)
    parser.add_argument("--min", type=float, default=1.0)
    parser.add_argument("--folded")
    parser.add_argument("--lines", type=int, default=0)
    parser.add_argument("--jit-area", help="START:END of the JIT pool, in hex")
    args = parser.parse_args()

    profile = Profile(args.profile)
    area = JIT_AREA
    if args.jit_area:
        low, _, high = args.jit_area.partition(":")
        area = (int(low, 16), int(high, 16))
    symbols = Symbols(args.elf, profile, area)
    samples = profile.samples
    last = samples[-1].time if samples else 0
    print("%s: %d samples every %.0f us over %.2f s, %d dropped" % (os.path.basename(args.profile), len(samples),
          profile.ms(profile.period) * 1000, profile.ms(last) / 1000, profile.dropped))
    print("webtest's code is %08x-%08x, %08x from the ELF's" % (symbols.low, symbols.high, symbols.slide))

    spans = [span for span in profile.spans if profile.strings.get(span.label) != "frame" or span.number <= 8]
    if spans:
        print("spans: " + ", ".join("%s %d at %.0f ms, %.1f ms" % (profile.strings.get(span.label, "?"), span.number,
              profile.ms(span.start), profile.ms(span.end - span.start)) for span in spans))

    if args.span:
        label, _, number = args.span.partition(":")
        number = int(number or 0)
        match = [span for span in profile.spans if profile.strings.get(span.label) == label and span.number == number]
        if not match:
            sys.exit("no span %s" % args.span)
        span = match[0]
        samples = [sample for sample in samples if span.start <= sample.time <= span.end]
        print("\n%s: %.1f ms, %d samples" % (args.span, profile.ms(span.end - span.start), len(samples)))
    if args.step:
        samples = [sample for sample in samples if profile.step(sample) == args.step]
        print("\nstep %s: %d samples" % (args.step, len(samples)))
    if not samples:
        sys.exit("no samples")

    followed = profile.name(profile.followed)
    table("what the core was running", collections.Counter(profile.running(sample) for sample in samples),
          len(samples), 12)
    table("the engine's step at each sample", collections.Counter(profile.step(sample) for sample in samples),
          len(samples), 20)
    table("%s's state" % followed, collections.Counter(profile.state(sample) for sample in samples), len(samples), 8)
    others = collections.Counter(symbols.name(sample.other) for sample in samples if sample.other)
    if others:
        table("what ran in %s's place" % followed, others, len(samples), 12)

    chosen = samples
    if args.running:
        chosen = [sample for sample in chosen if sample.flags & RUNNING]
    if args.waiting:
        chosen = [sample for sample in chosen if profile.state(sample) == "waiting"]
    if not chosen:
        sys.exit("\nno samples left")
    total = len(chosen)
    walked = sum(1 for sample in chosen if sample.flags & WALKED)
    truncated = sum(1 for sample in chosen if sample.flags & TRUNCATED)
    bad = sum(1 for sample in chosen if sample.flags & BAD_LINK)
    print("\n%s: %d samples, %d with a call chain, %d cut short, %d ended on a bad link" % (followed, total, walked,
          truncated, bad))

    stacks = [stack(sample, symbols) for sample in chosen]
    running = [names for sample, names in zip(chosen, stacks) if sample.flags & RUNNING]
    if running:
        kinds = collections.Counter(classify(names) for names in running)
        print("%s running, %d samples: %s" % (followed, len(running), ", ".join("%.1f%% %s" % (
              100.0 * kinds[kind] / len(running), label) for kind, label in (("jit", "in JIT code"),
              ("llint", "in the asm LLInt"), ("jsc", "in JSC C++"), ("gc", "in GC"), ("other", "elsewhere")))))
    table("%s, the function each sample was in" % followed, collections.Counter(names[0] for names in stacks),
          total, args.top)
    ours = collections.Counter(next((name for name in names if not name.startswith("[") and ".rpl|" not in name), "?")
                               for names in stacks)
    table("%s, the innermost of webtest's own functions" % followed, ours, total, args.top)
    inclusive = collections.Counter()
    for names in stacks:
        inclusive.update(set(names))
    table("%s, every function on the stack" % followed, inclusive, total, args.top)

    if args.tree is not None:
        tree(stacks, total, args.tree, args.min)

    if args.folded:
        folded = collections.Counter()
        for sample, names in zip(chosen, stacks):
            folded[";".join(["[%s]" % profile.step(sample)] + [short(name, 200) for name in reversed(names)])] += 1
        with open(args.folded, "w") as file:
            for line, count in folded.most_common():
                file.write("%s %d\n" % (line, count))
        print("\n%d stacks in %s" % (len(folded), args.folded))

    if args.lines:
        busiest = collections.Counter(sample.pc for sample in chosen if symbols.low <= sample.pc < symbols.high)
        addresses = [pc for pc, _ in busiest.most_common(args.lines)]
        lines = subprocess.run([os.path.join(TOOLS, "powerpc-eabi-addr2line"), "-a", "-f", "-i", "-C", "-e", args.elf]
                               + ["%x" % symbols.link(pc) for pc in addresses], capture_output=True, text=True,
                               check=True).stdout.splitlines()
        # -a starts each address's answer with the address, then a function and a place for each
        # level of inlining.
        answers = []
        for line in lines:
            if line.startswith("0x"):
                answers.append([])
            elif answers:
                answers[-1].append(line)
        answers = [["%s at %s" % (short(function, 70), os.path.basename(place))
                    for function, place in zip(answer[0::2], answer[1::2])] for answer in answers]
        print("\nthe busiest PCs, innermost call first")
        for pc, answer in zip(addresses, answers):
            print("  %6d  %08x  %s" % (busiest[pc], symbols.link(pc), answer[0] if answer else "?"))
            for line in answer[1:]:
                print("                    in %s" % line)


if __name__ == "__main__":
    main()
