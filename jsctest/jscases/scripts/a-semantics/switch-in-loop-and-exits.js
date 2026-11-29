function test() {
    var r = [];
    var log = [];
    for (var i = 0; i < 6; i++) {
        switch (i % 3) {
        case 0:
            log.push("z");
            continue;
        case 1:
            log.push("o");
            break;
        case 2:
            if (i === 5)
                break;
            log.push("t");
        }
        log.push("after" + i);
    }
    r.push(log.join());
    var s = 0;
    outer: for (var i = 0; i < 10; i++) {
        for (var j = 0; j < 10; j++) {
            switch ((i + j) % 4) {
            case 0:
                s += 1;
                break;
            case 1:
                continue;
            case 2:
                if (j > 6)
                    continue outer;
                s += 10;
                break;
            case 3:
                if (i > 7)
                    break outer;
                s += 100;
            }
            s += 1000;
        }
    }
    r.push(s);
    function f(x) {
        switch (x) {
        case 1:
            try { return "try1"; } finally { log.push("f1"); }
        case 2:
            try { throw "t2"; } catch (e) { return "c" + e; } finally { log.push("f2"); }
        case 3:
            for (var k = 0; k < 5; k++) {
                if (k === 2)
                    return "loop" + k;
            }
        default:
            return "def";
        }
    }
    log = [];
    r.push(f(1), f(2), f(3), f(4), log.join());
    function g(n) {
        var acc = 0;
        while (n-- > 0) {
            switch (n & 3) {
            case 0: acc += 1; break;
            case 1: acc += 2; continue;
            case 2: acc += 4;
            case 3: acc += 8; break;
            }
            acc *= 2;
        }
        return acc;
    }
    r.push(g(0), g(1), g(5), g(12), g(30) % 1000003);
    var state = "start", trace = [], steps = 0;
    while (state !== "end" && steps++ < 30) {
        switch (state) {
        case "start": state = "a"; break;
        case "a": trace.push("A"); state = trace.length > 2 ? "b" : "a"; break;
        case "b": trace.push("B"); state = "c"; break;
        case "c": trace.push("C"); state = trace.length > 6 ? "end" : "b"; break;
        }
    }
    r.push(trace.join(""), steps);
    var op = [["push", 5], ["push", 3], ["add"], ["push", 2], ["mul"], ["dup"], ["sub"], ["push", 7], ["neg"], ["add"]];
    var stack = [];
    for (var i = 0; i < op.length; i++) {
        var a, b;
        switch (op[i][0]) {
        case "push": stack.push(op[i][1]); break;
        case "add": b = stack.pop(); a = stack.pop(); stack.push(a + b); break;
        case "sub": b = stack.pop(); a = stack.pop(); stack.push(a - b); break;
        case "mul": b = stack.pop(); a = stack.pop(); stack.push(a * b); break;
        case "neg": stack.push(-stack.pop()); break;
        case "dup": stack.push(stack[stack.length - 1]); break;
        }
    }
    r.push(stack.join());
    var nested = [];
    for (var i = 0; i < 3; i++) {
        switch (i) {
        case 0:
            switch (i + 1) { case 1: nested.push("inner1"); break; default: nested.push("x"); }
            nested.push("outer0");
            break;
        case 1:
            for (var q = 0; q < 3; q++) { switch (q) { case 1: continue; case 2: break; } nested.push("q" + q); }
            break;
        default:
            nested.push("d");
        }
    }
    r.push(nested.join());
    var fnSwitch = function (v) { switch (typeof v) { case "number": return v | 0; case "string": return v.length; case "object": return v === null ? -1 : Object.keys(v).length; case "undefined": return -2; default: return -3; } };
    r.push([1.9, "abc", null, { a: 1, b: 2 }, undefined, true, 5n].map(fnSwitch).join());
    return r;
}
var hot = 60;
