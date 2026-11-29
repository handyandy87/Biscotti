var hot = 80;

function Emitter() {
    this.listeners = {};
}
Emitter.prototype.on = function (name, fn) {
    (this.listeners[name] || (this.listeners[name] = [])).push({ fn: fn, once: false, live: true });
    return this;
};
Emitter.prototype.once = function (name, fn) {
    (this.listeners[name] || (this.listeners[name] = [])).push({ fn: fn, once: true, live: true });
    return this;
};
Emitter.prototype.off = function (name, fn) {
    var list = this.listeners[name];
    if (!list)
        return this;
    for (var i = list.length - 1; i >= 0; i--) {
        if (list[i].fn === fn) {
            list[i].live = false;
            list.splice(i, 1);
            break;
        }
    }
    return this;
};
Emitter.prototype.emit = function (name) {
    var args = Array.prototype.slice.call(arguments, 1);
    var targets = [];
    var exact = this.listeners[name];
    if (exact)
        targets = targets.concat(exact.map(function (l) { return [l, args]; }));
    for (var pat in this.listeners) {
        if (pat === name)
            continue;
        var star = pat.indexOf("*");
        if (star >= 0 && name.slice(0, star) === pat.slice(0, star) && (pat.length === star + 1)) {
            targets = targets.concat(this.listeners[pat].map(function (l) { return [l, [name].concat(args)]; }));
        }
    }
    if (!targets.length && name === "error")
        throw args[0] instanceof Error ? args[0] : new Error("unhandled error");
    var n = 0;
    for (var i = 0; i < targets.length; i++) {
        var l = targets[i][0];
        if (!l.live)
            continue;
        if (l.once) {
            l.live = false;
            var list = this.listeners[Object.keys(this.listeners).filter(function (k) { return this.listeners[k].indexOf(l) >= 0; }, this)[0]];
            list.splice(list.indexOf(l), 1);
        }
        try {
            l.fn.apply(this, targets[i][1]);
        } catch (e) {
            if (name === "error")
                throw e;
            this.emit("error", e);
        }
        n++;
    }
    return n;
};

function test() {
    var log = [];
    var em = new Emitter();
    function a(x) { log.push("a" + x); }
    function b(x) { log.push("b" + x); em.off("tick", c); }
    function c(x) { log.push("c" + x); }
    function d(x) { log.push("d" + x); em.on("tick", late); }
    function late(x) { log.push("late" + x); }
    em.on("tick", a).on("tick", b).on("tick", c).once("tick", d);
    var r = [];
    r.push(em.emit("tick", 1), em.emit("tick", 2), em.emit("tick", 3));
    r.push(log.join(","));
    log.length = 0;
    em.on("ui:*", function (n, v) { log.push("wild " + n + "=" + v); });
    em.on("*", function (n) { log.push("any " + n); });
    em.on("ui:click", function (v) { log.push("click " + v); });
    r.push(em.emit("ui:click", 7), em.emit("ui:hover", 8), em.emit("net:up", 9), log.join(","));
    log.length = 0;
    var thrown = "";
    try { em.emit("error", new Error("boom")); } catch (e) { thrown = e.message; }
    r.push(thrown);
    em.on("error", function (e) { log.push("err " + e.message); });
    em.on("bad", function () { throw new Error("listener failed"); });
    r.push(em.emit("bad"), em.emit("error", new Error("direct")), log.join(","));
    log.length = 0;
    var em2 = new Emitter();
    var count = 0;
    function self() { count++; em2.off("x", self); }
    em2.on("x", self).on("x", self);
    em2.emit("x");
    em2.emit("x");
    r.push(count, em2.listeners.x.length);
    var em3 = new Emitter();
    var sum = 0;
    for (var i = 0; i < 40; i++)
        (function (i) { em3.on("n", function (v) { sum += v * i; }); })(i);
    for (var j = 0; j < 20; j++)
        em3.emit("n", j);
    r.push(sum);
    return r;
}
