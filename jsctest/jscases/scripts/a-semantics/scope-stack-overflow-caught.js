function test() {
    var r = [];
    function overflow() { return overflow() + 1; }
    try { overflow(); } catch (e) { r.push(e instanceof RangeError); }
    var depth = 0;
    function count() { depth++; count(); }
    try { count(); } catch (e) { r.push(e.constructor.name, depth > 1000); }
    var o = {};
    o.self = o;
    try { JSON.stringify(o); } catch (e) { r.push(e.constructor.name); }
    function viaApply(n) { return n > 0 ? viaApply.apply(null, [n - 1]) : 0; }
    try { viaApply(1e6); } catch (e) { r.push(e.constructor.name); }
    r.push(overflowOk());
    function overflowOk() { return (function f(n) { return n === 0 ? "ok" : f(n - 1); })(2000); }
    return r;
}
var hot = 2;
