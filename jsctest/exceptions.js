// Exceptions thrown and caught in as many shapes as I could think of: plain frames, native frames
// in between (Array, JSON, String, Reflect, sort), eval and Function, getters, proxies, generators,
// stack overflow, promises and async functions. Each case returns true when it saw what it should.
// Runs the same in the Mac's jsc and on the console, and prints one line per case plus a total.
// The async cases settle in microtasks, so the total comes from a then() once they all have.

var exceptionResults = { passed: 0, failed: 0, lines: [] };
var exceptionsDone = false;

function record(name, ok, detail)
{
    if (ok)
        exceptionResults.passed++;
    else
        exceptionResults.failed++;
    var line = "exc " + name + (ok ? " ok" : " FAIL" + (detail ? ": " + detail : ""));
    exceptionResults.lines.push(line);
    print(line);
}

function check(name, body)
{
    var ok = false, detail = "";
    try {
        ok = body() === true;
    } catch (e) {
        detail = "escaped: " + e;
    }
    record(name, ok, detail);
}

function throws(body, type)
{
    try {
        body();
    } catch (e) {
        return type ? e instanceof type : true;
    }
    return false;
}

function thrower(message)
{
    throw new Error(message);
}

function nested(depth, message)
{
    if (!depth)
        thrower(message);
    return nested(depth - 1, message) + 1;
}

function syncCases()
{
    check("same frame", function () {
        try {
            throw new Error("x");
        } catch (e) {
            return e.message === "x";
        }
    });
    check("three frames", function () {
        function a() { b(); }
        function b() { c(); }
        function c() { throw new TypeError("deep"); }
        return throws(a, TypeError);
    });
    check("500 frames", function () {
        try {
            nested(500, "far");
        } catch (e) {
            return e.message === "far";
        }
        return false;
    });
    check("primitive thrown", function () {
        try {
            throw 42;
        } catch (e) {
            return e === 42;
        }
    });
    check("finally runs", function () {
        var steps = [];
        try {
            try {
                steps.push("try");
                thrower("f");
            } finally {
                steps.push("finally");
            }
        } catch (e) {
            steps.push("catch");
        }
        return steps.join() === "try,finally,catch";
    });
    check("rethrow", function () {
        try {
            try {
                thrower("first");
            } catch (e) {
                throw new RangeError("second " + e.message);
            }
        } catch (e) {
            return e instanceof RangeError && e.message === "second first";
        }
        return false;
    });
    check("finally return swallows", function () {
        function f() {
            try {
                thrower("lost");
            } finally {
                return 7;
            }
        }
        return f() === 7;
    });
    check("1000 throws in a loop", function () {
        var caught = 0;
        for (var i = 0; i < 1000; i++) {
            try {
                nested(i % 8, "loop");
            } catch (e) {
                caught++;
            }
        }
        return caught === 1000;
    });
    check("Array.prototype.map callback", function () {
        return throws(function () { [1, 2, 3].map(function (x) { if (x === 2) thrower("map"); return x; }); });
    });
    check("forEach, reduce, filter", function () {
        return throws(function () { [1].forEach(function () { thrower("forEach"); }); })
            && throws(function () { [1, 2].reduce(function () { thrower("reduce"); }); })
            && throws(function () { [1].filter(function () { thrower("filter"); }); });
    });
    check("sort comparator", function () {
        return throws(function () { [3, 1, 2].sort(function () { thrower("sort"); }); });
    });
    check("JSON.parse", function () {
        return throws(function () { JSON.parse("{bad"); }, SyntaxError)
            && throws(function () { JSON.parse(""); }, SyntaxError)
            && throws(function () { JSON.parse("[1,]"); }, SyntaxError);
    });
    check("JSON.parse reviver", function () {
        return throws(function () { JSON.parse("[1]", function () { thrower("reviver"); }); });
    });
    check("JSON.stringify toJSON", function () {
        return throws(function () { JSON.stringify({ toJSON: function () { thrower("toJSON"); } }); });
    });
    check("JSON.parse inside map", function () {
        return throws(function () { ["1", "{"].map(function (s) { return JSON.parse(s); }); }, SyntaxError);
    });
    check("String.prototype.replace callback", function () {
        return throws(function () { "abc".replace(/b/, function () { thrower("replace"); }); });
    });
    check("bad RegExp", function () {
        return throws(function () { new RegExp("("); }, SyntaxError);
    });
    check("Function.prototype.apply, call, bind", function () {
        return throws(function () { thrower.apply(null, ["apply"]); })
            && throws(function () { thrower.call(null, "call"); })
            && throws(function () { thrower.bind(null, "bind")(); });
    });
    check("Reflect.apply", function () {
        return throws(function () { Reflect.apply(thrower, null, ["reflect"]); });
    });
    check("eval syntax error", function () {
        return throws(function () { eval("var = 1"); }, SyntaxError);
    });
    check("eval runtime throw", function () {
        return throws(function () { eval("thrower('eval')"); });
    });
    check("indirect eval", function () {
        var indirect = eval;
        return throws(function () { indirect("nested(3, 'indirect')"); });
    });
    check("new Function", function () {
        return throws(function () { new Function("return )"); }, SyntaxError)
            && throws(function () { new Function("thrower('fn')")(); });
    });
    check("TypeError from a call", function () {
        return throws(function () { var o = {}; o.missing(); }, TypeError)
            && throws(function () { null.x; }, TypeError);
    });
    check("ReferenceError", function () {
        return throws(function () { return notDefinedAnywhere + 1; }, ReferenceError);
    });
    check("class without new", function () {
        class K {}
        return throws(function () { K(); }, TypeError);
    });
    check("getter", function () {
        var o = {};
        Object.defineProperty(o, "g", { get: function () { thrower("getter"); } });
        return throws(function () { return o.g; });
    });
    check("valueOf and toString", function () {
        var v = { valueOf: function () { thrower("valueOf"); } };
        var s = { toString: function () { thrower("toString"); } };
        return throws(function () { return v + 1; }) && throws(function () { return "" + s; })
            && throws(function () { return [s].join(); });
    });
    check("Proxy trap", function () {
        var p = new Proxy({}, { get: function () { thrower("trap"); } });
        return throws(function () { return p.anything; });
    });
    check("generator throw", function () {
        function* g() {
            try {
                yield 1;
            } catch (e) {
                yield e.message;
            }
        }
        var it = g();
        it.next();
        return it.throw(new Error("into")).value === "into";
    });
    check("generator body throws", function () {
        function* g() { thrower("gen"); }
        return throws(function () { g().next(); });
    });
    check("iterator in for-of", function () {
        var iterable = {};
        iterable[Symbol.iterator] = function () { return { next: function () { thrower("next"); } }; };
        return throws(function () { for (var x of iterable) { } });
    });
    check("stack overflow", function () {
        function down(n) { return down(n + 1) + 1; }
        try {
            down(0);
        } catch (e) {
            return e instanceof RangeError;
        }
        return false;
    });
    check("works after stack overflow", function () {
        return throws(function () { nested(20, "after"); });
    });
    check("error.stack", function () {
        try {
            nested(3, "stack");
        } catch (e) {
            return typeof e.stack === "string" && e.stack.split("\n").length >= 4;
        }
        return false;
    });
}

function asyncCases()
{
    function expectRejection(name, promise, test)
    {
        return promise.then(function () {
            record(name, false, "resolved");
        }, function (e) {
            record(name, test(e));
        });
    }
    async function asyncThrower(message) {
        await null;
        thrower(message);
    }
    async function awaitInTry() {
        try {
            await asyncThrower("awaited");
        } catch (e) {
            return e.message;
        }
        return "";
    }
    async function* asyncGen() {
        yield 1;
        thrower("async gen");
    }
    async function forAwait() {
        try {
            for await (var x of asyncGen()) { }
        } catch (e) {
            return e.message;
        }
        return "";
    }
    var cases = [
        expectRejection("Promise.reject", Promise.reject(new Error("r")), function (e) { return e.message === "r"; }),
        expectRejection("throw in then", Promise.resolve(1).then(function () { thrower("then"); }), function (e) { return e.message === "then"; }),
        expectRejection("throw in executor", new Promise(function () { thrower("executor"); }), function (e) { return e.message === "executor"; }),
        expectRejection("async function throws", asyncThrower("async"), function (e) { return e.message === "async"; }),
        expectRejection("Promise.all", Promise.all([1, asyncThrower("all")]), function (e) { return e.message === "all"; }),
        expectRejection("JSON.parse in async", (async function () { await null; return JSON.parse("{"); })(), function (e) { return e instanceof SyntaxError; }),
        awaitInTry().then(function (m) { record("await in try", m === "awaited"); }),
        forAwait().then(function (m) { record("for await", m === "async gen"); }),
        Promise.resolve().then(function () { thrower("chain"); }).catch(function (e) { return e.message; }).then(function (m) { record("catch then continue", m === "chain"); }),
    ];
    return Promise.all(cases);
}

function reportExceptions()
{
    print("exceptions: " + (exceptionResults.passed + exceptionResults.failed) + " cases, "
        + exceptionResults.passed + " passed, " + exceptionResults.failed + " failed");
    exceptionsDone = true;
}

syncCases();
asyncCases().then(reportExceptions, function (e) {
    record("async cases", false, "escaped: " + e);
    reportExceptions();
});
