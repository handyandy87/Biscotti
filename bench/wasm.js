// WebAssembly cases and a loop bench, with every module assembled by hand below, so nothing has to
// be fetched. Works in node, the jsc shell and a page:
//   node bench/wasm.js run [scale]
//   jsc bench/wasm.js -- run [scale]
//   jsc bench/wasm.js -- cap <MiB>    with the engine's cap at that size (JSC_wasmMemoryCapMiB)
// runWasmCases(print) prints one line per failed case and a summary line, and returns the failure
// count. runWasmBench(scale, now, print) prints the wasm and plain JS times of the same loops.

var wasmTypes = { i32: 0x7f, i64: 0x7e, f32: 0x7d, f64: 0x7c, funcref: 0x70 };

function wasmU32(n) {
    var out = [];
    do {
        var b = n & 0x7f;
        n = n >>> 7;
        if (n)
            b |= 0x80;
        out.push(b);
    } while (n);
    return out;
}

function wasmS32(n) {
    var out = [];
    n |= 0;
    for (;;) {
        var b = n & 0x7f;
        n >>= 7;
        if ((n === 0 && !(b & 0x40)) || (n === -1 && (b & 0x40))) {
            out.push(b);
            return out;
        }
        out.push(b | 0x80);
    }
}

function wasmS64(v) {
    var out = [];
    v = BigInt.asIntN(64, BigInt(v));
    for (;;) {
        var b = Number(v & 0x7fn);
        v >>= 7n;
        if ((v === 0n && !(b & 0x40)) || (v === -1n && (b & 0x40))) {
            out.push(b);
            return out;
        }
        out.push(b | 0x80);
    }
}

// Little-endian bytes of a float, built from the bits so the host's order never comes into it.
function wasmF32Bytes(bits) { return [bits & 0xff, (bits >>> 8) & 0xff, (bits >>> 16) & 0xff, bits >>> 24]; }
function wasmF64Bytes(hi, lo) { return wasmF32Bytes(lo).concat(wasmF32Bytes(hi)); }

function wasmVec(items) {
    var out = wasmU32(items.length);
    for (var i = 0; i < items.length; i++)
        out = out.concat(items[i]);
    return out;
}

function wasmName(s) {
    var bytes = [];
    for (var i = 0; i < s.length; i++)
        bytes.push(s.charCodeAt(i));
    return wasmU32(bytes.length).concat(bytes);
}

function wasmSection(id, body) { return body ? [id].concat(wasmU32(body.length), body) : []; }

// m: { types: [[params], [results]] or { raw: [bytes] }, dataCount: n, funcs: [{ type, locals: [[count, type]], code }],
// memory: [min, max?], table: n, globals: [[type, mutable, init bytes]], exports: [[name, kind, index]],
// elems: [[offset, [func indexes]]], datas: [[offset, [bytes]] or { passive: [bytes] }] }
function wasmModule(m) {
    var t = wasmTypes;
    var types = m.types.map(function (sig) {
        if (sig.raw)
            return sig.raw;
        return [0x60].concat(wasmVec(sig[0].map(function (p) { return [t[p]]; })),
            wasmVec(sig[1].map(function (r) { return [t[r]]; })));
    });
    var bytes = [0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00];
    bytes = bytes.concat(wasmSection(1, wasmVec(types)));
    bytes = bytes.concat(wasmSection(3, wasmVec(m.funcs.map(function (f) { return wasmU32(f.type); }))));
    if (m.table)
        bytes = bytes.concat(wasmSection(4, wasmVec([[t.funcref, 0x00].concat(wasmU32(m.table))])));
    if (m.memory) {
        var limits = m.memory.length > 1 ? [0x01].concat(wasmU32(m.memory[0]), wasmU32(m.memory[1]))
            : [0x00].concat(wasmU32(m.memory[0]));
        bytes = bytes.concat(wasmSection(5, wasmVec([limits])));
    }
    if (m.globals) {
        bytes = bytes.concat(wasmSection(6, wasmVec(m.globals.map(function (g) {
            return [t[g[0]], g[1] ? 1 : 0].concat(g[2], [0x0b]);
        }))));
    }
    if (m.exports) {
        bytes = bytes.concat(wasmSection(7, wasmVec(m.exports.map(function (e) {
            return wasmName(e[0]).concat([e[1]], wasmU32(e[2]));
        }))));
    }
    if (m.elems) {
        bytes = bytes.concat(wasmSection(9, wasmVec(m.elems.map(function (e) {
            return [0x00, 0x41].concat(wasmS32(e[0]), [0x0b], wasmVec(e[1].map(wasmU32)));
        }))));
    }
    if (m.dataCount)
        bytes = bytes.concat(wasmSection(12, wasmU32(m.dataCount)));
    bytes = bytes.concat(wasmSection(10, wasmVec(m.funcs.map(function (f) {
        var body = wasmVec((f.locals || []).map(function (l) { return wasmU32(l[0]).concat([t[l[1]]]); }))
            .concat(f.code, [0x0b]);
        return wasmU32(body.length).concat(body);
    }))));
    if (m.datas) {
        bytes = bytes.concat(wasmSection(11, wasmVec(m.datas.map(function (d) {
            if (d.passive)
                return [0x01].concat(wasmVec(d.passive.map(function (b) { return [b]; })));
            return [0x00, 0x41].concat(wasmS32(d[0]), [0x0b], wasmVec(d[1].map(function (b) { return [b]; })));
        }))));
    }
    return new Uint8Array(bytes);
}

function wasmInstance(m) {
    return new WebAssembly.Instance(new WebAssembly.Module(wasmModule(m)), {}).exports;
}

// Opcodes the modules use.
var W = {
    unreachable: 0x00, block: 0x02, loop: 0x03, end: 0x0b, br: 0x0c, brIf: 0x0d, callIndirect: 0x11,
    get: 0x20, set: 0x21, tee: 0x22, globalGet: 0x23, globalSet: 0x24,
    i32Load: 0x28, i64Load: 0x29, f32Load: 0x2a, f64Load: 0x2b, i32Load8u: 0x2d, i32Load16s: 0x2e,
    i32Load16u: 0x2f, i64Load16s: 0x32, i64Load32u: 0x35, i64Load32s: 0x34, i32Store: 0x36,
    i64Store: 0x37, f32Store: 0x38, f64Store: 0x39, i32Store8: 0x3a, i32Store16: 0x3b, i64Store16: 0x3d,
    i64Store32: 0x3e, memorySize: 0x3f, memoryGrow: 0x40,
    i32Const: 0x41, i64Const: 0x42, f32Const: 0x43, f64Const: 0x44,
    i32Eqz: 0x45, i32LtU: 0x49, i32Add: 0x6a, i32Mul: 0x6c, i32DivS: 0x6d, i32Xor: 0x73, i32ShrU: 0x76,
    i32Shl: 0x74, i32Rotl: 0x77, i64Add: 0x7c, i64Mul: 0x7e, i64Rotl: 0x89, i64Popcnt: 0x7b, f32Add: 0x92, f64Add: 0xa0,
    f64Mul: 0xa2, i32WrapI64: 0xa7, i32TruncF64S: 0xaa, i32ReinterpretF32: 0xbc,
    i64ReinterpretF64: 0xbd, f32ReinterpretI32: 0xbe, f64ReinterpretI64: 0xbf
};

// memarg with no alignment hint, so every access may be unaligned.
function wasmMem(op, offset) { return [op, 0x00].concat(wasmU32(offset || 0)); }

var wasmCaseModules = {
    arith: function () {
        return wasmInstance({
            types: [[["i32", "i32"], ["i32"]], [["i64", "i64"], ["i64"]], [[], ["f32"]], [[], ["f64"]],
                [["i64"], ["i32"]], [["f32", "f32"], ["f32"]], [["f64"], ["i64"]], [["i64"], ["f64"]],
                [["f32"], ["i32"]], [["f64"], ["i32"]]],
            funcs: [
                { type: 0, code: [W.get, 0, W.get, 1, W.i32Add] },
                { type: 1, code: [W.get, 0, W.get, 1, W.i64Mul, W.get, 0, W.i64Add] },
                // f32.const 1.5 and f64.const pi, read from the code as fixed-width immediates.
                { type: 2, code: [W.f32Const].concat(wasmF32Bytes(0x3fc00000)) },
                { type: 3, code: [W.f64Const].concat(wasmF64Bytes(0x400921fb, 0x54442d18)) },
                { type: 4, code: [W.get, 0, W.i64Popcnt, W.i32WrapI64] },
                { type: 5, code: [W.get, 0, W.get, 1, W.f32Add] },
                { type: 6, code: [W.get, 0, W.i64ReinterpretF64] },
                { type: 7, code: [W.get, 0, W.f64ReinterpretI64] },
                { type: 8, code: [W.get, 0, W.i32ReinterpretF32] },
                { type: 0, code: [W.get, 0, W.get, 1, W.i32DivS] },
                { type: 9, code: [W.get, 0, W.i32TruncF64S] },
                { type: 1, code: [W.get, 0, W.get, 1, W.i64Rotl] },
                { type: 0, code: [W.get, 0, W.get, 1, W.i32Rotl] }
            ],
            exports: [["add", 0, 0], ["mulAdd64", 0, 1], ["f32k", 0, 2], ["f64k", 0, 3], ["popcnt64", 0, 4],
                ["addF32", 0, 5], ["bitsF64", 0, 6], ["fromBitsF64", 0, 7], ["bitsF32", 0, 8], ["divS", 0, 9],
                ["truncF64", 0, 10], ["rotl64", 0, 11], ["rotl32", 0, 12]]
        });
    },

    loops: function () {
        return wasmInstance({
            types: [[["i32"], ["i32"]]],
            funcs: [
                // sum of 1..n, a loop with a counted br_if.
                { type: 0, locals: [[2, "i32"]], code: [
                    W.loop, 0x40,
                    W.get, 1, W.i32Const, 1, W.i32Add, W.tee, 1,
                    W.get, 2, W.i32Add, W.set, 2,
                    W.get, 1, W.get, 0, W.i32LtU, W.brIf, 0,
                    W.end, W.get, 2] },
                // The bench loop: acc = (acc ^ (acc >>> 3)) + i * i for i below n.
                { type: 0, locals: [[2, "i32"]], code: [
                    W.block, 0x40, W.get, 0, W.i32Eqz, W.brIf, 0,
                    W.loop, 0x40,
                    W.get, 2, W.get, 2, W.i32Const, 3, W.i32ShrU, W.i32Xor,
                    W.get, 1, W.get, 1, W.i32Mul, W.i32Add, W.set, 2,
                    W.get, 1, W.i32Const, 1, W.i32Add, W.tee, 1,
                    W.get, 0, W.i32LtU, W.brIf, 0,
                    W.end, W.end, W.get, 2] }
            ],
            exports: [["sum", 0, 0], ["mix", 0, 1]]
        });
    },

    memory: function () {
        var I = [["i32"], ["i32"]], S = [["i32", "i32"], []];
        return wasmInstance({
            types: [I, S, [["i32", "i64"], []], [["i32"], ["i64"]], [["i32", "f32"], []], [["i32"], ["f32"]],
                [["i32", "f64"], []], [["i32"], ["f64"]], [["i32"], ["i32"]], [[], ["i32"]]],
            memory: [1, 4],
            funcs: [
                { type: 1, code: [W.get, 0, W.get, 1].concat(wasmMem(W.i32Store16)) },
                { type: 0, code: [W.get, 0].concat(wasmMem(W.i32Load16s)) },
                { type: 0, code: [W.get, 0].concat(wasmMem(W.i32Load16u)) },
                { type: 1, code: [W.get, 0, W.get, 1].concat(wasmMem(W.i32Store)) },
                { type: 0, code: [W.get, 0].concat(wasmMem(W.i32Load)) },
                { type: 2, code: [W.get, 0, W.get, 1].concat(wasmMem(W.i64Store)) },
                { type: 3, code: [W.get, 0].concat(wasmMem(W.i64Load)) },
                { type: 4, code: [W.get, 0, W.get, 1].concat(wasmMem(W.f32Store)) },
                { type: 5, code: [W.get, 0].concat(wasmMem(W.f32Load)) },
                { type: 6, code: [W.get, 0, W.get, 1].concat(wasmMem(W.f64Store)) },
                { type: 7, code: [W.get, 0].concat(wasmMem(W.f64Load)) },
                { type: 0, code: [W.get, 0].concat(wasmMem(W.i32Load8u)) },
                { type: 3, code: [W.get, 0].concat(wasmMem(W.i64Load32u)) },
                { type: 3, code: [W.get, 0].concat(wasmMem(W.i64Load32s)) },
                { type: 3, code: [W.get, 0].concat(wasmMem(W.i64Load16s)) },
                { type: 2, code: [W.get, 0, W.get, 1].concat(wasmMem(W.i64Store32)) },
                { type: 2, code: [W.get, 0, W.get, 1].concat(wasmMem(W.i64Store16)) },
                { type: 1, code: [W.get, 0, W.get, 1].concat(wasmMem(W.i32Store8)) },
                // A load with a constant offset of 3 in the memarg.
                { type: 0, code: [W.get, 0].concat(wasmMem(W.i32Load, 3)) },
                { type: 0, code: [W.get, 0, W.memoryGrow, 0x00] },
                { type: 9, code: [W.memorySize, 0x00] }
            ],
            exports: [["mem", 2, 0], ["st16", 0, 0], ["ld16s", 0, 1], ["ld16u", 0, 2], ["st32", 0, 3],
                ["ld32", 0, 4], ["st64", 0, 5], ["ld64", 0, 6], ["stF32", 0, 7], ["ldF32", 0, 8],
                ["stF64", 0, 9], ["ldF64", 0, 10], ["ld8u", 0, 11], ["ld64x32u", 0, 12], ["ld64x32s", 0, 13],
                ["ld64x16s", 0, 14], ["st64x32", 0, 15], ["st64x16", 0, 16], ["st8", 0, 17],
                ["ld32off3", 0, 18], ["grow", 0, 19], ["size", 0, 20]],
            datas: [[16, [1, 2, 3, 4, 5, 6, 7, 8]], [33, [0x00, 0x00, 0xc0, 0x3f]],
                [41, [0x18, 0x2d, 0x44, 0x54, 0xfb, 0x21, 0x09, 0x40]]]
        });
    },

    globals: function () {
        return wasmInstance({
            types: [[[], ["f64"]], [[], ["i64"]], [[], ["f32"]]],
            globals: [["f64", false, [W.f64Const].concat(wasmF64Bytes(0xc0459000, 0x00000000))],
                ["i64", true, [W.i64Const].concat(wasmS64(0x123456789abcdef0n))],
                ["f32", false, [W.f32Const].concat(wasmF32Bytes(0xc0490fdb))]],
            funcs: [
                { type: 0, code: [W.globalGet, 0] },
                { type: 1, code: [W.globalGet, 1, W.i64Const].concat(wasmS64(1), [W.i64Add, W.globalSet, 1, W.globalGet, 1]) },
                { type: 2, code: [W.globalGet, 2] }
            ],
            exports: [["g0", 0, 0], ["bump", 0, 1], ["g2", 0, 2], ["counter", 3, 1]]
        });
    },

    table: function () {
        return wasmInstance({
            types: [[["i32"], ["i32"]], [["i32", "i32"], ["i32"]], [[], ["i32"]]],
            table: 4,
            funcs: [
                { type: 0, code: [W.get, 0, W.i32Const, 1, W.i32Add] },
                { type: 0, code: [W.get, 0, W.get, 0, W.i32Mul] },
                { type: 0, code: [W.i32Const].concat(wasmS32(-7)) },
                { type: 2, code: [W.i32Const, 9] },
                // dispatch(i, x): table[i](x) through a (i32) -> i32 call_indirect.
                { type: 1, code: [W.get, 1, W.get, 0, W.callIndirect, 0x00, 0x00] }
            ],
            exports: [["dispatch", 0, 4]],
            elems: [[0, [0, 1, 2, 3]]]
        });
    },

    traps: function () {
        return wasmInstance({
            types: [[[], []], [["i32"], ["i32"]]],
            memory: [1],
            funcs: [
                { type: 0, code: [W.unreachable] },
                { type: 1, code: [W.get, 0].concat(wasmMem(W.i32Load)) }
            ],
            exports: [["unreachable", 0, 0], ["load", 0, 1]]
        });
    },

    // GC arrays filled from a passive data segment: i16, i32 and i64 elements.
    gcArrays: function () {
        function newData(type, offset, size) { return [W.i32Const, offset, W.i32Const, size, 0xfb, 0x09, type, 0]; }
        return wasmInstance({
            types: [{ raw: [0x5e, 0x77, 0x01] }, { raw: [0x5e, 0x7f, 0x01] }, { raw: [0x5e, 0x7e, 0x01] },
                [["i32"], ["i32"]], [["i32"], ["i64"]]],
            funcs: [
                { type: 3, code: newData(0, 0, 4).concat([W.get, 0, 0xfb, 0x0d, 0]) },
                { type: 3, code: newData(1, 0, 2).concat([W.get, 0, 0xfb, 0x0b, 1]) },
                { type: 4, code: newData(2, 0, 1).concat([W.get, 0, 0xfb, 0x0b, 2]) },
                { type: 3, code: newData(1, 1, 1).concat([W.get, 0, 0xfb, 0x0b, 1]) }
            ],
            exports: [["i16", 0, 0], ["i32", 0, 1], ["i64", 0, 2], ["i32odd", 0, 3]],
            dataCount: 1,
            datas: [{ passive: [1, 2, 3, 4, 5, 6, 7, 8] }]
        });
    },

    bench: function () {
        return wasmInstance({
            types: [[["i32", "i32"], ["i32"]]],
            memory: [1],
            funcs: [
                // sum(words, rounds): adds the first `words` i32s of memory, `rounds` times.
                { type: 0, locals: [[2, "i32"]], code: [
                    W.block, 0x40, W.get, 0, W.i32Eqz, W.brIf, 0, W.get, 1, W.i32Eqz, W.brIf, 0,
                    W.loop, 0x40,
                    W.i32Const, 0, W.set, 2,
                    W.loop, 0x40,
                    W.get, 3, W.get, 2, W.i32Const, 2, W.i32Shl, W.i32Load, 0x00, 0x00,
                    W.i32Add, W.set, 3,
                    W.get, 2, W.i32Const, 1, W.i32Add, W.tee, 2, W.get, 0, W.i32LtU, W.brIf, 0,
                    W.end,
                    // i32.const -1 is the single LEB byte 0x7f.
                    W.get, 1, W.i32Const, 0x7f, W.i32Add, W.tee, 1, W.brIf, 0,
                    W.end, W.end, W.get, 3] }
            ],
            exports: [["sum", 0, 0], ["mem", 2, 0]]
        });
    }
};

function wasmBytesAt(mem, at, n) {
    var u8 = new Uint8Array(mem.buffer, at, n);
    var out = [];
    for (var i = 0; i < n; i++)
        out.push(u8[i]);
    return out.join(",");
}

function wasmTrapName(fn) {
    try {
        fn();
        return "no trap";
    } catch (e) {
        return e instanceof WebAssembly.RuntimeError ? "RuntimeError" : String(e && e.name);
    }
}

// Each case is [name, function returning the value, expected]. Values compare as strings, so
// BigInts, NaN and -0 all compare exactly.
function wasmCaseList() {
    var cases = [];
    var a = wasmCaseModules.arith();
    var l = wasmCaseModules.loops();
    var m = wasmCaseModules.memory();
    var g = wasmCaseModules.globals();
    var t = wasmCaseModules.table();
    var x = wasmCaseModules.traps();
    var dv = new DataView(m.mem.buffer);
    function add(name, fn, expected) { cases.push([name, fn, expected]); }

    add("i32.add", function () { return a.add(0x7fffffff, 1); }, -2147483648);
    add("i64 mul+add across the boundary", function () { return a.mulAdd64(0x100000001n, 0x10n); }, 0x1100000011n);
    add("i64 negative", function () { return a.mulAdd64(-3n, 5n); }, -18n);
    add("f32.const", function () { return a.f32k(); }, 1.5);
    add("f64.const", function () { return a.f64k(); }, Math.PI);
    add("i64.popcnt", function () { return a.popcnt64(-1n); }, 64);
    add("f32.add rounds", function () { return a.addF32(0.1, 0.2); }, Math.fround(Math.fround(0.1) + Math.fround(0.2)));
    add("i64.reinterpret_f64", function () { return a.bitsF64(-2.5); }, -0x3ffc000000000000n);
    add("f64.reinterpret_i64", function () { return a.fromBitsF64(0x7ff0000000000000n); }, Infinity);
    add("i32.reinterpret_f32", function () { return a.bitsF32(-0); }, -2147483648);
    add("i32.div_s", function () { return a.divS(-7, 2); }, -3);
    add("i64.rotl", function () { return a.rotl64(0x8000000000000001n, 4n); }, 0x18n);
    add("i32.rotl", function () { return a.rotl32(0x80000001 | 0, 1); }, 3);
    add("trap div by zero", function () { return wasmTrapName(function () { a.divS(1, 0); }); }, "RuntimeError");
    add("trap div overflow", function () { return wasmTrapName(function () { a.divS(-2147483648, -1); }); }, "RuntimeError");
    add("trap trunc NaN", function () { return wasmTrapName(function () { a.truncF64(NaN); }); }, "RuntimeError");
    add("trap trunc range", function () { return wasmTrapName(function () { a.truncF64(3e9); }); }, "RuntimeError");
    add("i32.trunc_f64_s", function () { return a.truncF64(-2.9); }, -2);

    add("loop sum", function () { return l.sum(1000); }, 500500);
    add("loop mix", function () { return l.mix(1000); }, wasmMixJS(1000));

    // Data segments: bytes 1..8 at 16, f32 1.5 at 33, f64 pi at 41.
    add("data i32", function () { return m.ld32(16); }, 0x04030201);
    add("data i64", function () { return m.ld64(16); }, 0x0807060504030201n);
    add("data i32 odd", function () { return m.ld32(17); }, 0x05040302);
    add("data i16u odd", function () { return m.ld16u(17); }, 0x0302);
    add("data f32 odd", function () { return m.ldF32(33); }, 1.5);
    add("data f64 odd", function () { return m.ldF64(41); }, Math.PI);
    add("data memarg offset", function () { return m.ld32off3(14); }, 0x05040302);

    add("i16 store bytes", function () { m.st16(101, 0x8180); return wasmBytesAt(m.mem, 101, 2); }, "128,129");
    add("i16 load signed", function () { return m.ld16s(101); }, -32384);
    add("i16 load unsigned", function () { return m.ld16u(101); }, 0x8180);
    add("i32 store bytes", function () { m.st32(203, 0x11223344); return wasmBytesAt(m.mem, 203, 4); }, "68,51,34,17");
    add("i32 load", function () { return m.ld32(203); }, 0x11223344);
    add("i32 low byte", function () { return m.ld8u(203); }, 0x44);
    add("i32 DataView", function () { return dv.getInt32(203, true); }, 0x11223344);
    add("i64 store bytes", function () { m.st64(305, 0x0102030405060708n); return wasmBytesAt(m.mem, 305, 8); }, "8,7,6,5,4,3,2,1");
    add("i64 load", function () { return m.ld64(305); }, 0x0102030405060708n);
    add("i64 load32_u low half", function () { return m.ld64x32u(305); }, 0x05060708n);
    add("i64 load32_u high half", function () { return m.ld64x32u(309); }, 0x01020304n);
    add("i64 load32_s", function () { m.st32(401, -2); return m.ld64x32s(401); }, -2n);
    add("i64 load16_s", function () { m.st16(411, 0xfffe); return m.ld64x16s(411); }, -2n);
    add("i64 store32", function () { m.st64x32(421, 0x1122334455667788n); return wasmBytesAt(m.mem, 421, 5); }, "136,119,102,85,0");
    add("i64 store16", function () { m.st64x16(431, 0x1122334455667788n); return wasmBytesAt(m.mem, 431, 3); }, "136,119,0");
    add("i64 DataView", function () { return dv.getBigInt64(305, true); }, 0x0102030405060708n);
    add("f32 store bytes", function () { m.stF32(503, -2.5); return wasmBytesAt(m.mem, 503, 4); }, "0,0,32,192");
    add("f32 load", function () { return m.ldF32(503); }, -2.5);
    add("f64 store bytes", function () { m.stF64(607, 1.0000000000000002); return wasmBytesAt(m.mem, 607, 8); }, "1,0,0,0,0,0,240,63");
    add("f64 load", function () { return m.ldF64(607); }, 1.0000000000000002);
    add("f64 DataView", function () { return dv.getFloat64(607, true); }, 1.0000000000000002);
    add("JS writes, wasm reads", function () { dv.setUint32(701, 0xdeadbeef, true); return m.ld32(701) >>> 0; }, 0xdeadbeef);
    add("JS f64 writes, wasm reads", function () { dv.setFloat64(709, -0.125, true); return m.ldF64(709); }, -0.125);
    add("i8 store", function () { m.st8(801, 0x1ff); return wasmBytesAt(m.mem, 801, 2); }, "255,0");
    add("last word", function () { m.st32(65532, 7); return m.ld32(65532); }, 7);
    add("trap load past end", function () { return wasmTrapName(function () { m.ld32(65533); }); }, "RuntimeError");
    add("memory.grow", function () { return m.grow(1); }, 1);
    add("memory.size", function () { return m.size(); }, 2);
    add("grown page usable", function () { m.st32(65536 + 5, 42); return m.ld32(65536 + 5); }, 42);
    add("grow past maximum", function () { return m.grow(3); }, -1);
    add("buffer follows grow", function () { return m.mem.buffer.byteLength; }, 131072);

    add("global f64 init", function () { return g.g0(); }, -43.125);
    add("global f32 init", function () { return g.g2(); }, Math.fround(-Math.PI));
    add("global i64", function () { g.bump(); return g.counter.value; }, 0x123456789abcdef1n);
    add("global i64 from JS", function () { g.counter.value = -1n; return g.bump(); }, 0n);

    add("call_indirect 0", function () { return t.dispatch(0, 41); }, 42);
    add("call_indirect 1", function () { return t.dispatch(1, 12); }, 144);
    add("call_indirect 2", function () { return t.dispatch(2, 0); }, -7);
    add("trap call_indirect signature", function () { return wasmTrapName(function () { t.dispatch(3, 0); }); }, "RuntimeError");
    add("trap call_indirect range", function () { return wasmTrapName(function () { t.dispatch(4, 0); }); }, "RuntimeError");

    add("trap unreachable", function () { return wasmTrapName(function () { x.unreachable(); }); }, "RuntimeError");
    add("trap negative address", function () { return wasmTrapName(function () { x.load(-1); }); }, "RuntimeError");
    add("bad magic refused", function () {
        try { new WebAssembly.Module(new Uint8Array([0, 0x61, 0x73, 0x6e, 1, 0, 0, 0])); return "accepted"; } catch (e) { return e.name; }
    }, "CompileError");
    add("bad version refused", function () {
        try { new WebAssembly.Module(new Uint8Array([0, 0x61, 0x73, 0x6d, 0, 0, 0, 1])); return "accepted"; } catch (e) { return e.name; }
    }, "CompileError");
    var gc = null;
    try {
        gc = wasmCaseModules.gcArrays();
    } catch (e) {
        add("gc arrays compile", function () { return String(e); }, "compiled");
    }
    if (gc) {
        add("gc array.new_data i16", function () { return gc.i16(0) + "," + gc.i16(3); }, "513,2055");
        add("gc array.new_data i32", function () { return gc.i32(1); }, 0x08070605);
        add("gc array.new_data i64", function () { return gc.i64(0); }, 0x0807060504030201n);
        add("gc array.new_data odd offset", function () { return gc.i32odd(0); }, 0x05040302);
    }
    add("validate", function () { return WebAssembly.validate(wasmModule({ types: [[[], []]], funcs: [{ type: 0, code: [] }] })); }, true);
    return cases;
}

function wasmMixJS(n) {
    var acc = 0;
    for (var i = 0; i < n; i = (i + 1) | 0)
        acc = ((acc ^ (acc >>> 3)) + Math.imul(i, i)) | 0;
    return acc;
}

function wasmSumJS(words, rounds, view) {
    var acc = 0;
    for (; rounds; rounds--) {
        for (var i = 0; i < words; i++)
            acc = (acc + view[i]) | 0;
    }
    return acc;
}

function wasmString(v) {
    if (typeof v === "number" && v === 0 && 1 / v < 0)
        return "-0";
    return typeof v === "bigint" ? v + "n" : String(v);
}

function runWasmCases(print) {
    if (typeof WebAssembly !== "object") {
        print("[wasm] WebAssembly missing, no cases run");
        return -1;
    }
    var cases;
    try {
        cases = wasmCaseList();
    } catch (e) {
        print("[wasm] FAIL modules: " + e);
        return 1;
    }
    var failed = 0;
    for (var i = 0; i < cases.length; i++) {
        var got;
        try {
            got = wasmString(cases[i][1]());
        } catch (e) {
            got = "threw " + e;
        }
        var expected = wasmString(cases[i][2]);
        if (got !== expected) {
            failed++;
            print("[wasm] FAIL " + cases[i][0] + ": got " + got + ", expected " + expected);
        }
    }
    // What the page's own JS sees: an Int32Array over wasm memory agrees with the wasm store only
    // when typed arrays are little-endian.
    var m = wasmCaseModules.memory();
    m.st32(8, 0x01020304);
    var order = new Int32Array(m.mem.buffer, 8, 1)[0] === 0x01020304 ? "little" : "big";
    print("[wasm] cases " + (cases.length - failed) + " passed, " + failed + " failed, typed arrays over memory " + order + "-endian");
    return failed;
}

function runWasmBench(scale, now, print) {
    if (typeof WebAssembly !== "object")
        return;
    var n = Math.max(1, Math.round(2000000 * scale));
    var l = wasmCaseModules.loops();
    var t0 = now();
    var w = l.mix(n);
    var t1 = now();
    var j = wasmMixJS(n);
    var t2 = now();
    print("[wasm] bench loop n=" + n + " wasm " + (t1 - t0).toFixed(1) + " ms, js " + (t2 - t1).toFixed(1)
        + " ms, " + (w === j ? "same" : "DIFFERENT") + " result " + w);

    var b = wasmCaseModules.bench();
    var words = 16384;
    var rounds = Math.max(1, Math.round(64 * scale));
    var view = new Int32Array(b.mem.buffer, 0, words);
    var dv = new DataView(b.mem.buffer);
    for (var i = 0; i < words; i++)
        dv.setInt32(i * 4, Math.imul(i, 2654435761) | 0, true);
    var plain = new Int32Array(words);
    for (i = 0; i < words; i++)
        plain[i] = dv.getInt32(i * 4, true);
    t0 = now();
    w = b.sum(words, rounds);
    t1 = now();
    j = wasmSumJS(words, rounds, plain);
    t2 = now();
    print("[wasm] bench memory words=" + words + " rounds=" + rounds + " wasm " + (t1 - t0).toFixed(1) + " ms, js "
        + (t2 - t1).toFixed(1) + " ms, " + (w === j ? "same" : "DIFFERENT") + " result " + w);
    void view;
}

// Grows one memory to capMiB, then a page past it, which has to fail, and asks for a new memory
// a page past it, which has to fail too. Prints one line and returns the failure count.
function runWasmCapCheck(capMiB, print) {
    if (typeof WebAssembly !== "object")
        return -1;
    var pages = capMiB * 16;
    var steps = [];
    var mem = new WebAssembly.Memory({ initial: 1, maximum: 65536 });
    try {
        mem.grow(pages - 1);
        steps.push(mem.buffer.byteLength === capMiB * 1048576 ? "grow to cap ok" : "grow to cap wrong size");
    } catch (e) {
        steps.push("grow to cap FAILED " + e.name);
    }
    try {
        mem.grow(1);
        steps.push("grow past cap NOT refused");
    } catch (e) {
        steps.push("grow past cap refused");
    }
    try {
        new WebAssembly.Memory({ initial: pages + 1 });
        steps.push("new past cap NOT refused");
    } catch (e) {
        steps.push("new past cap refused");
    }
    var failed = steps.filter(function (s) { return /FAILED|NOT|wrong/.test(s); }).length;
    print("[wasm] cap " + capMiB + " MiB: " + steps.join(", "));
    return failed;
}

// node's argv, or the jsc shell's arguments global, read here at the top level.
var wasmShellArgs = typeof process === "object" && process.argv ? process.argv.slice(2)
    : typeof arguments === "object" ? Array.prototype.slice.call(arguments) : [];

(function (args) {
    var out = typeof print === "function" ? print : function (s) { console.log(s); };
    if (args[0] === "cap") {
        var capFailed = runWasmCapCheck(Number(args[1]), out);
        if (typeof process === "object" && process.exit)
            process.exitCode = capFailed ? 1 : 0;
        return;
    }
    if (args[0] !== "run")
        return;
    var now = typeof preciseTime === "function" ? function () { return preciseTime() * 1000; }
        : typeof performance === "object" ? function () { return performance.now(); } : Date.now;
    var failed = runWasmCases(out);
    runWasmBench(Number(args[1] || 1), now, out);
    if (typeof process === "object" && process.exit)
        process.exitCode = failed ? 1 : 0;
})(wasmShellArgs);
