var hot = 20;

function Observable(subscribe) {
    this._subscribe = subscribe;
}
Observable.prototype.subscribe = function (next, error, complete) {
    var closed = false;
    var teardown = null;
    var sub = {
        unsubscribe: function () {
            if (!closed) {
                closed = true;
                if (teardown)
                    teardown();
            }
        }
    };
    var observer = {
        next: function (v) { if (!closed && next) next(v); },
        error: function (e) { if (!closed) { closed = true; if (error) error(e); if (teardown) teardown(); } },
        complete: function () { if (!closed) { closed = true; if (complete) complete(); if (teardown) teardown(); } },
        get closed() { return closed; }
    };
    teardown = this._subscribe(observer) || null;
    if (closed && teardown) {
        var t = teardown;
        teardown = null;
        t();
    }
    return sub;
};
Observable.prototype.pipe = function () {
    var ops = Array.prototype.slice.call(arguments);
    return ops.reduce(function (src, op) { return op(src); }, this);
};

function of() {
    var vals = Array.prototype.slice.call(arguments);
    return new Observable(function (o) {
        for (var i = 0; i < vals.length && !o.closed; i++)
            o.next(vals[i]);
        o.complete();
    });
}
function range(a, n) {
    return new Observable(function (o) {
        for (var i = 0; i < n && !o.closed; i++)
            o.next(a + i);
        o.complete();
    });
}
function operator(fn) {
    return function (src) {
        return new Observable(function (o) {
            return src.subscribe.apply(src, fn(o)).unsubscribe;
        });
    };
}
function map(f) {
    return operator(function (o) { return [function (v) { try { o.next(f(v)); } catch (e) { o.error(e); } }, function (e) { o.error(e); }, function () { o.complete(); }]; });
}
function filter(f) {
    return operator(function (o) { return [function (v) { if (f(v)) o.next(v); }, function (e) { o.error(e); }, function () { o.complete(); }]; });
}
function scan(f, seed) {
    return function (src) {
        return new Observable(function (o) {
            var acc = seed;
            return src.subscribe(function (v) { acc = f(acc, v); o.next(acc); }, function (e) { o.error(e); }, function () { o.complete(); }).unsubscribe;
        });
    };
}
function take(n) {
    return function (src) {
        return new Observable(function (o) {
            var count = 0;
            var inner = src.subscribe(function (v) {
                if (count++ < n)
                    o.next(v);
                if (count >= n)
                    o.complete();
            }, function (e) { o.error(e); }, function () { o.complete(); });
            return inner.unsubscribe;
        });
    };
}
function concatMap(f) {
    return function (src) {
        return new Observable(function (o) {
            var queue = [], active = false, outerDone = false;
            var subs = [];
            function drain() {
                if (active)
                    return;
                if (!queue.length) {
                    if (outerDone)
                        o.complete();
                    return;
                }
                active = true;
                var v = queue.shift();
                subs.push(f(v).subscribe(function (x) { o.next(x); }, function (e) { o.error(e); }, function () { active = false; drain(); }));
            }
            subs.push(src.subscribe(function (v) { queue.push(v); drain(); }, function (e) { o.error(e); }, function () { outerDone = true; drain(); }));
            return function () { subs.forEach(function (s) { s.unsubscribe(); }); };
        });
    };
}

function collect(obs) {
    var out = [];
    obs.subscribe(function (v) { out.push(v); }, function (e) { out.push("E:" + e.message); }, function () { out.push("|"); });
    return out.join(",");
}

function test() {
    var r = [];
    r.push(collect(range(1, 10).pipe(filter(function (x) { return x % 2; }), map(function (x) { return x * x; }), scan(function (a, b) { return a + b; }, 0))));
    r.push(collect(range(1, 300).pipe(map(function (x) { return x + 1; }), take(5))));
    r.push(collect(of(1, 2, 3).pipe(concatMap(function (x) { return range(x * 10, x); }))));
    r.push(collect(of(1, 2, 3).pipe(map(function (x) { if (x === 2) throw new Error("two"); return x; }))));
    var torn = 0;
    var src = new Observable(function (o) {
        var n = 0;
        o.next(++n);
        o.next(++n);
        return function () { torn++; };
    });
    var s = src.subscribe(function () {});
    s.unsubscribe();
    s.unsubscribe();
    src.pipe(take(1)).subscribe(function () {});
    r.push(torn);
    var total = 0;
    for (var i = 0; i < 20; i++)
        range(0, 100).pipe(filter(function (x) { return x % 3 === 0; }), scan(function (a, b) { return a + b; }, i)).subscribe(function (v) { total += v; });
    r.push(total);
    return r;
}
