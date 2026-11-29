function test() {
    var r = [];
    try { throw { a: 1, b: [2, 3] }; } catch ({ a, b: [, second] }) { r.push(a, second); }
    try { throw [1, 2]; } catch ([x, y = 5, z = 9]) { r.push(x, y, z); }
    try { throw 1; } catch { r.push("optional"); }
    try { throw new Error("m"); } catch ({ message, name = "dflt" }) { r.push(message, name); }
    class MyError extends Error {
        constructor(msg, code) { super(msg); this.name = "MyError"; this.code = code; }
        describe() { return this.name + ":" + this.message + ":" + this.code; }
    }
    class Sub extends MyError {}
    try { throw new Sub("deep", 7); } catch (e) {
        r.push(e instanceof Sub, e instanceof MyError, e instanceof Error, e.describe(), e.constructor.name, Object.prototype.toString.call(e), String(e), Object.keys(e).join());
    }
    class NoCtor extends TypeError {}
    var nc = new NoCtor("hello");
    r.push(nc.message, nc instanceof TypeError, nc.name, String(nc), nc.constructor === NoCtor);
    function OldErr(m) { this.message = m; }
    OldErr.prototype = Object.create(Error.prototype);
    OldErr.prototype.name = "OldErr";
    OldErr.prototype.constructor = OldErr;
    var oe = new OldErr("legacy");
    r.push(oe instanceof Error, String(oe), oe.stack, Object.prototype.toString.call(oe));
    var e1 = new Error("with cause", { cause: "why" });
    r.push(e1.cause, "cause" in new Error("x"), new Error().message, new Error(undefined).hasOwnProperty("message"), new Error("").hasOwnProperty("message"), new RangeError("r").name, new EvalError().name, new URIError().name, typeof new AggregateError([1, 2], "agg").errors.length);
    var agg = new AggregateError([new Error("a"), 2], "multi");
    r.push(agg.errors.length, agg.message, agg instanceof Error, agg.name);
    r.push(Error("no new") instanceof Error, TypeError("t").name, Error.prototype.toString.call({ name: "N", message: "M" }), Error.prototype.toString.call({}), Error.prototype.toString.call({ name: "", message: "only" }), Error.prototype.toString.call({ name: "only", message: "" }));
    var results = [];
    [new Error("a"), new TypeError("b"), new MyError("c", 3), "str", 5, null].forEach(function (v) {
        try { throw v; } catch (e) {
            results.push(e instanceof MyError ? "my" : e instanceof TypeError ? "type" : e instanceof Error ? "err" : typeof e);
        }
    });
    r.push(results.join());
    var e2 = new Error("props");
    e2.extra = 1;
    r.push(Object.keys(e2).join(), JSON.stringify(e2), Object.getOwnPropertyNames(new Error("z")).filter(function (n) { return n !== "stack" && n !== "line" && n !== "column" && n !== "sourceURL"; }).join());
    return r;
}
var hot = 50;
