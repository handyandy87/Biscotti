var hot = 20;

var OP = { PUSH: 0, ADD: 1, SUB: 2, MUL: 3, DUP: 4, SWAP: 5, JNZ: 6, JMP: 7, LOAD: 8, STORE: 9, LT: 10, HALT: 11, MOD: 12, CALL: 13, RET: 14, POP: 15, EQ: 16, JZ: 17 };

function run(code, limit) {
    var stack = [], calls = [], mem = new Array(16).fill(0);
    var pc = 0, steps = 0;
    for (;;) {
        if (steps++ > limit)
            return { error: "limit", steps: steps };
        var op = code[pc++];
        var a, b;
        switch (op) {
        case OP.PUSH: stack.push(code[pc++]); break;
        case OP.ADD: b = stack.pop(); a = stack.pop(); stack.push((a + b) | 0); break;
        case OP.SUB: b = stack.pop(); a = stack.pop(); stack.push((a - b) | 0); break;
        case OP.MUL: b = stack.pop(); a = stack.pop(); stack.push(Math.imul(a, b)); break;
        case OP.MOD: b = stack.pop(); a = stack.pop(); stack.push(a % b); break;
        case OP.LT: b = stack.pop(); a = stack.pop(); stack.push(a < b ? 1 : 0); break;
        case OP.EQ: b = stack.pop(); a = stack.pop(); stack.push(a === b ? 1 : 0); break;
        case OP.DUP: a = stack.pop(); stack.push(a, a); break;
        case OP.POP: stack.pop(); break;
        case OP.SWAP: b = stack.pop(); a = stack.pop(); stack.push(b, a); break;
        case OP.JNZ: a = code[pc++]; if (stack.pop() !== 0) pc = a; break;
        case OP.JZ: a = code[pc++]; if (stack.pop() === 0) pc = a; break;
        case OP.JMP: pc = code[pc]; break;
        case OP.LOAD: stack.push(mem[code[pc++]]); break;
        case OP.STORE: mem[code[pc++]] = stack.pop(); break;
        case OP.CALL: calls.push(pc + 1); pc = code[pc]; break;
        case OP.RET: pc = calls.pop(); break;
        case OP.HALT: return { top: stack.length ? stack[stack.length - 1] : null, depth: stack.length, steps: steps, mem: mem.slice(0, 4).join(",") };
        default: return { error: "bad op " + op };
        }
    }
}

function assemble(src) {
    var labels = {}, code = [], fix = [];
    src.split("\n").forEach(function (line) {
        line = line.replace(/;.*$/, "").trim();
        if (!line)
            return;
        var m = /^(\w+):$/.exec(line);
        if (m) {
            labels[m[1]] = code.length;
            return;
        }
        var parts = line.split(/\s+/);
        code.push(OP[parts[0].toUpperCase()]);
        if (parts.length > 1) {
            var arg = parts[1];
            if (/^-?\d+$/.test(arg))
                code.push(parseInt(arg, 10));
            else {
                fix.push([code.length, arg]);
                code.push(0);
            }
        }
    });
    fix.forEach(function (f) { code[f[0]] = labels[f[1]]; });
    return code;
}

var SUM = [
    "push 0", "store 0", "push 1", "store 1",
    "loop:", "load 1", "push 301", "lt", "jz done",
    "load 1", "dup", "mul", "load 0", "add", "store 0",
    "load 1", "push 1", "add", "store 1", "jmp loop",
    "done:", "load 0", "halt"
].join("\n");

var FIB = [
    "push 0", "store 0", "push 1", "store 1", "push 25", "store 2",
    "again:", "load 2", "jz fin",
    "load 0", "load 1", "dup", "store 0", "add", "store 1",
    "load 2", "push 1", "sub", "store 2", "jmp again",
    "fin:", "load 0", "halt"
].join("\n");

var CALLS = [
    "push 7", "call sq", "call sq", "push 100", "mod", "halt",
    "sq:", "dup", "mul", "ret"
].join("\n");

function test() {
    var r = [];
    r.push(run(assemble(SUM), 100000), run(assemble(FIB), 100000), run(assemble(CALLS), 1000));
    r.push(run(assemble("l:\njmp l"), 500), run([99], 10));
    var sieve = [
        "push 2", "store 0", "push 0", "store 1",
        "outer:", "load 0", "push 50", "lt", "jz out",
        "push 2", "store 2",
        "inner:", "load 2", "dup", "mul", "load 0", "swap", "lt", "jnz isp",
        "load 0", "load 2", "mod", "jz notp",
        "load 2", "push 1", "add", "store 2", "jmp inner",
        "isp:", "load 1", "push 1", "add", "store 1",
        "notp:", "load 0", "push 1", "add", "store 0", "jmp outer",
        "out:", "load 1", "halt"
    ].join("\n");
    r.push(run(assemble(sieve), 200000));
    return r.map(function (x) { return JSON.stringify(x); });
}
