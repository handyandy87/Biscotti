"""The generated scripts, g-*.js in each group's folder, made with a fixed seed."""

import math
import os
import random
import struct

SEED = 807

INT_EDGES = [0, 1, -1, 2, 7, -7, 31, 32, 33, 0x7fffffff, -0x80000000, 0x80000000, 0xffffffff, 0x100000000, 65535, -65536]
DOUBLE_EDGES = ["0.5", "-0.5", "1.5", "-2.5", "0.1", "1e21", "-1e-7", "4294967296.5", "9007199254740993", "-0", "NaN", "Infinity", "-Infinity"]
OTHER_EDGES = ['"3"', '"-0x10"', '" 12 "', '""', '"abc"', "null", "undefined", "true", "false", "[5]", "{ valueOf: function () { return 6; } }"]


def js_double(x):
    if math.isnan(x):
        return "NaN"
    if math.isinf(x):
        return "Infinity" if x > 0 else "-Infinity"
    if x == 0 and math.copysign(1, x) < 0:
        return "-0"
    return repr(x)


def operands(rng, count):
    picks = [str(v) for v in INT_EDGES] + DOUBLE_EDGES + OTHER_EDGES
    for _ in range(count):
        picks.append(js_double(rng.choice([rng.uniform(-1e6, 1e6), rng.randint(-2**31, 2**31) + 0.0, rng.randint(-100, 100) * 0.25])))
    return picks


def arith_scripts(rng):
    out = {}
    ops = {"add": "+", "sub": "-", "mul": "*", "div": "/", "mod": "%", "and": "&", "or": "|", "xor": "^",
           "shl": "<<", "sar": ">>", "shr": ">>>", "pow": "**"}
    for name, op in ops.items():
        values = operands(rng, 6)
        if name == "pow":
            values = ["0", "1", "-1", "2", "-2", "0.5", "-0", "NaN", "Infinity", "-Infinity", "3", "10", "-3", '"2"', "null", "true"]
        out[f"a-semantics/g-arith-{name}.js"] = f"""var hot = 30;

var values = [{", ".join(values)}];

function op(a, b) {{
    return a {op} b;
}}

function test() {{
    var r = [];
    for (var i = 0; i < values.length; i++) {{
        for (var j = 0; j < values.length; j++)
            r.push(op(values[i], values[j]));
    }}
    return r;
}}
"""
    compares = {"lt": "<", "le": "<=", "gt": ">", "ge": ">=", "eq": "==", "seq": "===", "ne": "!=", "sne": "!=="}
    for name, op in compares.items():
        values = operands(rng, 4) + ['"10"', '"9"', '"a"', '"B"', "0n", "-1n", "Symbol.iterator"]
        if op in ("<", "<=", ">", ">="):
            values.remove("Symbol.iterator")
        out[f"b-jit/g-compare-{name}.js"] = f"""var hot = 30;

var values = [{", ".join(values)}];

function cmp(a, b) {{
    return a {op} b;
}}

function test() {{
    var bits = "";
    var count = 0;
    for (var i = 0; i < values.length; i++) {{
        for (var j = 0; j < values.length; j++) {{
            var t = cmp(values[i], values[j]);
            bits += t ? "1" : "0";
            if (t)
                count++;
        }}
    }}
    return [count, bits];
}}
"""
    return out


TYPED = [
    ("Int8Array", 1, "Int8", False), ("Uint8Array", 1, "Uint8", False), ("Uint8ClampedArray", 1, "Uint8", False),
    ("Int16Array", 2, "Int16", False), ("Uint16Array", 2, "Uint16", False), ("Int32Array", 4, "Int32", False),
    ("Uint32Array", 4, "Uint32", False), ("Float32Array", 4, "Float32", False), ("Float64Array", 8, "Float64", False),
    ("BigInt64Array", 8, "BigInt64", True), ("BigUint64Array", 8, "BigUint64", True),
]


def typed_scripts(rng):
    out = {}
    for kind, size, getter, big in TYPED:
        if big:
            values = ", ".join(f"{rng.randint(-2**70, 2**70)}n" for _ in range(6)) + ", 0n, -1n, 9223372036854775807n, -9223372036854775808n, 18446744073709551615n"
        elif getter.startswith("Float"):
            values = ", ".join(js_double(rng.uniform(-1e9, 1e9)) for _ in range(6)) + ", 0.1, -0, NaN, Infinity, 1e40, 1.401298464324817e-45, 3.4028235677973366e38"
        else:
            values = ", ".join(str(rng.randint(-2**33, 2**33)) for _ in range(6)) + ", -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN"
        name = kind[:-5].lower()
        out[f"a-semantics/g-typed-{name}-stores.js"] = f"""var hot = 50;

var values = [{values}];

function test() {{
    var a = new {kind}(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}}
"""
        out[f"a-semantics/g-typed-{name}-dataview.js"] = f"""var hot = 50;

var values = [{values}];
var nativeLittle = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1;

function test() {{
    var a = new {kind}(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var view = new DataView(a.buffer);
    var bytes = new Uint8Array(a.buffer);
    var sameNative = 0, sameOther = 0, littleBytes = [];
    for (var j = 0; j < a.length; j++) {{
        var native = view.get{getter}(j * {size}, nativeLittle);
        var other = view.get{getter}(j * {size}, !nativeLittle);
        if (Object.is(native, a[j]))
            sameNative++;
        if (Object.is(other, a[j]))
            sameOther++;
        view.set{getter}(j * {size}, a[j], true);
        var b = [];
        for (var k = 0; k < {size}; k++)
            b.push(bytes[j * {size} + k]);
        littleBytes.push(b.join("."));
        view.set{getter}(j * {size}, a[j], nativeLittle);
    }}
    return [sameNative, sameOther > 0 && {size} > 1 ? "other order matched " + sameOther : "ok", littleBytes.join(" ")];
}}
"""
        out[f"a-semantics/g-typed-{name}-pun.js"] = pun_script(kind, size, getter, values)
    return out


# The view each kind is punned with: a different element size over the same buffer.
PUN_PARTNER = {1: ("Uint16Array", 2, "Uint16"), 2: ("Uint32Array", 4, "Uint32"), 4: ("Uint16Array", 2, "Uint16"), 8: ("Uint32Array", 4, "Uint32")}


def pun_script(kind, size, getter, values):
    partner, psize, pgetter = PUN_PARTNER[size]
    # Bytes a one-byte view sees after the partner wrote pat(j), in each order.
    if size == 1:
        check = f"""var shift = 8 * (i % {psize});
        var word = pat(Math.floor(i / {psize}));
        if ((a[i] & 255) === ((word >>> shift) & 255))
            little++;
        if ((a[i] & 255) === ((word >>> ({psize * 8 - 8} - shift)) & 255))
            big++;"""
    else:
        check = f"""if (Object.is(a[i], view.get{getter}(i * {size}, true)))
            little++;
        if (Object.is(a[i], view.get{getter}(i * {size}, false)))
            big++;"""
    return f"""var hot = 50;

var values = [{values}];
var probe = new Uint8Array(new Uint16Array([1]).buffer)[0] === 1 ? "little" : "big";
var probe64 = new Uint8Array(new Float64Array([1]).buffer)[7] === 0x3f ? "little" : "big";

function pat(j) {{
    return (j * 2654435761 + 40503) % {2 ** (psize * 8)};
}}

function order(little, big, total) {{
    if (little === total && big < total)
        return "little";
    if (big === total && little < total)
        return "big";
    return "mixed " + little + "/" + big + "/" + total;
}}

function test() {{
    var a = new {kind}(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var p = new {partner}(a.buffer);
    var view = new DataView(a.buffer);
    var little = 0, big = 0;
    for (var j = 0; j < p.length; j++) {{
        if (p[j] === view.get{pgetter}(j * {psize}, true))
            little++;
        if (p[j] === view.get{pgetter}(j * {psize}, false))
            big++;
    }}
    var read = order(little, big, p.length);
    for (var j = 0; j < p.length; j++)
        p[j] = pat(j);
    little = 0;
    big = 0;
    for (var i = 0; i < a.length; i++) {{
        {check}
    }}
    return [probe, probe64, read, order(little, big, a.length)];
}}
"""


def number_format_scripts(rng):
    doubles = [js_double(v) for v in [0.0, -0.0, 1.0, 0.1, 1 / 3, 2 / 3, 123.456, 1e21, 1e-7, 5e-324, 1.7976931348623157e308, 2 ** 53, 0.5, 1.005, 2.5, -1.5]]
    doubles += [js_double(rng.uniform(-1e12, 1e12)) for _ in range(8)] + [js_double(rng.uniform(-1, 1)) for _ in range(8)]
    vals = ", ".join(doubles)
    calls = {
        "to-string-radix": ("for (var radix = 2; radix <= 36; radix += 1)\n            r.push(v.toString(radix).length > 40 ? v.toString(radix).slice(0, 40) : v.toString(radix));", 20),
        "to-fixed": ("for (var d = 0; d <= 20; d += 4)\n            r.push(Math.abs(v) < 1e21 ? v.toFixed(d) : String(v));", 30),
        "to-precision": ("for (var p = 1; p <= 21; p += 4)\n            r.push(v.toPrecision(p));", 30),
        "to-exponential": ("for (var e = 0; e <= 20; e += 5)\n            r.push(v.toExponential(e));", 30),
        "round-trip": ("var s = String(v);\n        r.push(s, Object.is(Number(s), v), Object.is(parseFloat(s), v));", 100),
    }
    out = {}
    for name, (body, hot) in calls.items():
        out[f"a-semantics/g-number-{name}.js"] = f"""var hot = {hot};

var values = [{vals}];

function test() {{
    var r = [];
    for (var i = 0; i < values.length; i++) {{
        var v = values[i];
        {body}
    }}
    return r;
}}
"""
    radixes = [2, 8, 10, 16, 36]
    strings = []
    for _ in range(16):
        radix = rng.choice(radixes)
        digits = "0123456789abcdefghijklmnopqrstuvwxyz"[:radix]
        strings.append('"' + rng.choice(["", "-", " ", "+"]) + "".join(rng.choice(digits) for _ in range(rng.randint(1, 30))) + '", ' + str(radix))
    out["a-semantics/g-number-parse-int.js"] = f"""var hot = 100;

var cases = [{", ".join("[" + s + "]" for s in strings)}];

function test() {{
    var r = [];
    for (var i = 0; i < cases.length; i++)
        r.push(parseInt(cases[i][0], cases[i][1]));
    return r;
}}
"""
    return out


def shape_scripts(rng):
    out = {}
    names = ["a", "b", "c", "d", "e", "f", "g", "h", "x", "y", "z", "w"]
    for count in (3, 5, 12):
        makers = []
        for s in range(count):
            props = names[:]
            rng.shuffle(props)
            props = props[: 3 + s % 4] + ["v"] if "v" not in props else props
            fields = ", ".join(f"{p}: {i + s}" for i, p in enumerate(props))
            makers.append(f"function () {{ return {{ {fields} }}; }}")
        makers_js = ",\n    ".join(makers)
        out[f"b-jit/g-shapes-{count}-load.js"] = f"""var hot = 100;

var makers = [
    {makers_js}
];

function read(o) {{
    return o.v + (o.a === undefined ? 0 : o.a);
}}

function test() {{
    var objects = [];
    for (var i = 0; i < 60; i++)
        objects.push(makers[i % makers.length]());
    var sum = 0;
    for (var round = 0; round < 5; round++) {{
        for (var j = 0; j < objects.length; j++)
            sum += read(objects[j]);
    }}
    return sum;
}}
"""
        out[f"b-jit/g-shapes-{count}-store.js"] = f"""var hot = 100;

var makers = [
    {makers_js}
];

function write(o, k) {{
    o.v = k;
    o.extra = k * 2;
}}

function test() {{
    var objects = [];
    for (var i = 0; i < 60; i++)
        objects.push(makers[i % makers.length]());
    for (var round = 0; round < 5; round++) {{
        for (var j = 0; j < objects.length; j++)
            write(objects[j], j + round);
    }}
    var sum = 0;
    for (var k = 0; k < objects.length; k++)
        sum += objects[k].v * 3 + objects[k].extra + Object.keys(objects[k]).length;
    return sum;
}}
"""
        classes = "\n".join(f"class S{s} {{ constructor() {{ this.n = {s}; }} f(x) {{ return x * {s + 2} + this.n; }} }}" for s in range(count))
        out[f"b-jit/g-shapes-{count}-call.js"] = f"""var hot = 100;

{classes}

var made = [{", ".join(f"S{s}" for s in range(count))}];

function test() {{
    var objects = [];
    for (var i = 0; i < 40; i++)
        objects.push(new made[(i * 7) % made.length]());
    var sum = 0;
    for (var round = 0; round < 5; round++) {{
        for (var j = 0; j < objects.length; j++)
            sum = (sum + objects[j].f(j + round)) | 0;
    }}
    return sum;
}}
"""
    return out


def recursion_scripts(rng):
    out = {}
    for depth, hot in ((100, 500), (1000, 100), (5000, 20), (10000, 20)):
        k = rng.randint(2, 9)
        out[f"b-jit/g-recursion-depth-{depth}.js"] = f"""var hot = {hot};

function down(n, acc) {{
    if (n === 0)
        return acc;
    return down(n - 1, (acc * {k} + n) % 1000003);
}}

function sum(n) {{
    return n === 0 ? 0 : n + sum(n - 1);
}}

function test() {{
    return [down({depth}, 1), sum({depth})];
}}
"""
    return out


def flip_scripts(rng):
    out = {}
    out["a-semantics/g-typed-atomics.js"] = """var hot = 50;

function test() {
    var r = [];
    var types = [Int8Array, Uint8Array, Int16Array, Uint16Array, Int32Array, Uint32Array];
    for (var t = 0; t < types.length; t++) {
        var T = types[t];
        var a = new T(new SharedArrayBuffer(4 * T.BYTES_PER_ELEMENT));
        r.push(Atomics.store(a, 0, 200));
        r.push(Atomics.add(a, 0, 100), Atomics.load(a, 0));
        r.push(Atomics.sub(a, 0, 400), Atomics.load(a, 0));
        r.push(Atomics.and(a, 0, 0x5555), Atomics.load(a, 0));
        r.push(Atomics.or(a, 0, 0x1234), Atomics.load(a, 0));
        r.push(Atomics.xor(a, 0, 0xff0f), Atomics.load(a, 0));
        r.push(Atomics.exchange(a, 1, -5), Atomics.load(a, 1));
        r.push(Atomics.compareExchange(a, 1, -5, 77), Atomics.compareExchange(a, 1, -5, 3), Atomics.load(a, 1));
        r.push(Atomics.store(a, 2, 1.9), Atomics.store(a, 3, -1), a[2], a[3]);
        r.push(Atomics.isLockFree(T.BYTES_PER_ELEMENT));
    }
    var plain = new Int32Array(4);
    r.push(Atomics.add(plain, 0, 7), Atomics.exchange(plain, 0, 9), Atomics.load(plain, 0));
    var big = new BigInt64Array(new SharedArrayBuffer(16));
    r.push(String(Atomics.store(big, 0, 5n)), String(Atomics.add(big, 0, 2n)), String(Atomics.compareExchange(big, 0, 7n, -1n)), String(Atomics.load(big, 0)));
    var bytes = new Uint8Array(new SharedArrayBuffer(8));
    var words = new Int32Array(bytes.buffer);
    Atomics.store(words, 0, 0x01020304);
    r.push(Array.from(bytes).join("."));
    try {
        Atomics.add(words, 99, 1);
    } catch (e) {
        r.push(e.name);
    }
    return r;
}
"""
    f16 = ", ".join(js_double(rng.uniform(-1000, 1000)) for _ in range(6)) + ", 0.1, -0, NaN, Infinity, 65504, 65520, 6.1e-5, 5.9e-8, 2.98e-8, 1.5, 2.5, -2.5"
    out["a-semantics/g-typed-float16.js"] = f"""var hot = 50;

var values = [{f16}];

function test() {{
    var a = new Float16Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    var u = new Uint16Array(a.buffer);
    r.push(Array.from(u).join(","));
    var view = new DataView(a.buffer);
    r.push(view.getFloat16(0, true), view.getFloat16(0, false));
    view.setFloat16(2, 1.337, true);
    r.push(u[1], a[1]);
    r.push(Array.from(a.slice().sort()).join(","));
    r.push(Array.from(a.toSorted()).join(","));
    r.push(Math.f16round(1.337), Math.f16round(65520), Math.f16round(1e-8));
    r.push(Array.from(new Float16Array(new Float32Array([1.1, 2.2, 1e6]))).join(","));
    return r;
}}
"""
    out["a-semantics/g-typed-methods.js"] = """var hot = 50;

function show(a) {
    return Array.prototype.join.call(a, ",");
}

function test() {
    var r = [];
    var kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float32Array, Float64Array];
    for (var k = 0; k < kinds.length; k++) {
        var T = kinds[k];
        var a = new T([9, 3, 7, 1, 8, 2, 6, 4, 5, 0]);
        var b = new T(a);
        b.copyWithin(0, 5);
        r.push(show(b));
        b = new T(a);
        b.copyWithin(2, 0, 6);
        r.push(show(b));
        b = new T(a);
        b.copyWithin(-3, -9, -6);
        r.push(show(b));
        var sorted = a.toSorted();
        r.push(show(sorted), show(a), sorted !== a, sorted.constructor === T);
        r.push(show(a.toSorted(function (x, y) { return y - x; })));
        var rev = a.toReversed();
        r.push(show(rev), show(a));
        var w = a.with(2, 100);
        r.push(show(w), show(a));
        r.push(show(a.with(-1, 42)));
        try {
            a.with(10, 1);
        } catch (e) {
            r.push(e.name);
        }
        r.push(a.findLast(function (x) { return x < 5; }), a.findLastIndex(function (x) { return x < 5; }));
        r.push(a.findLast(function (x) { return x > 1000; }), a.findLastIndex(function (x) { return x > 1000; }));
        r.push(a.at(-1), a.at(0), a.at(20));
    }
    return r;
}
"""
    out["a-semantics/g-typed-structured-clone.js"] = """var hot = 50;

function clone(v) {
    if (typeof structuredClone === "function")
        return structuredClone(v);
    return v.slice(0);
}

function test() {
    var buf = new ArrayBuffer(16);
    var bytes = new Uint8Array(buf);
    for (var i = 0; i < bytes.length; i++)
        bytes[i] = (i * 37 + 11) & 255;
    var r = [];
    var copy = clone(buf);
    r.push(copy !== buf, copy.byteLength);
    var u8 = new Uint8Array(copy);
    var u16 = new Uint16Array(copy);
    var f32 = new Float32Array(copy);
    r.push(Array.from(u8).join("."));
    r.push(Array.from(u16).join("."));
    r.push(Array.from(f32).map(function (x) { return Object.is(x, NaN) ? "NaN" : x; }).join("."));
    u16[0] = 0xbeef;
    r.push(u8[0], u8[1], bytes[0], buf.byteLength);
    f32[3] = 1.5;
    r.push(Array.from(u8.subarray(12)).join("."));
    var again = clone(copy);
    r.push(Array.from(new Uint16Array(again, 4, 2)).join("."));
    return r;
}
"""
    out["a-semantics/g-typed-growable.js"] = """var hot = 50;

function test() {
    var r = [];
    var buf = new ArrayBuffer(8, { maxByteLength: 32 });
    r.push(buf.resizable, buf.byteLength, buf.maxByteLength);
    var tracking = new Uint8Array(buf);
    var fixed = new Uint8Array(buf, 0, 4);
    var wide = new Uint16Array(buf, 2);
    for (var i = 0; i < tracking.length; i++)
        tracking[i] = i + 1;
    r.push(tracking.length, fixed.length, wide.length, wide.byteLength);
    buf.resize(20);
    r.push(buf.byteLength, tracking.length, fixed.length, wide.length, tracking[7], tracking[19], tracking.at(-1));
    for (var j = 8; j < tracking.length; j++)
        tracking[j] = 100 + j;
    r.push(Array.from(tracking).join("."));
    r.push(Array.from(wide).join("."));
    buf.resize(3);
    r.push(buf.byteLength, tracking.length, fixed.length, fixed.byteLength, fixed.byteOffset, wide.length, wide.byteOffset);
    r.push(tracking[5], fixed[0], Array.from(tracking).join("."));
    buf.resize(32);
    r.push(tracking.length, fixed.length, wide.length, tracking[2], tracking[3]);
    try {
        buf.resize(33);
    } catch (e) {
        r.push(e.name);
    }
    var sum = 0;
    for (var m = 0; m < tracking.length; m++)
        sum += tracking[m];
    r.push(sum);
    var plain = new ArrayBuffer(4);
    r.push(plain.resizable, plain.maxByteLength);
    var moved = buf.transfer(8);
    r.push(buf.detached, buf.byteLength, tracking.length, moved.byteLength, moved.resizable);
    var shared = new SharedArrayBuffer(4, { maxByteLength: 16 });
    var sview = new Uint8Array(shared);
    shared.grow(12);
    r.push(shared.growable, shared.byteLength, sview.length);
    return r;
}
"""
    return out


def scripts(rng):
    out = {}
    for make in (arith_scripts, typed_scripts, number_format_scripts, shape_scripts, recursion_scripts, flip_scripts):
        out.update(make(rng))
    return out


def write_all(folder):
    for group in os.listdir(folder):
        path = os.path.join(folder, group)
        if os.path.isdir(path):
            for name in os.listdir(path):
                if name.startswith("g-") and name.endswith(".js"):
                    os.remove(os.path.join(path, name))
    for name, text in sorted(scripts(random.Random(SEED)).items()):
        with open(os.path.join(folder, name), "w", encoding="utf-8") as f:
            f.write(text)
