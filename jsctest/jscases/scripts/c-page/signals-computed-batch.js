var hot = 60;

var current = null;
var batchDepth = 0;
var pending = [];

function signal(v) {
    var s = { value: v, subs: [] };
    return {
        get: function () {
            if (current && s.subs.indexOf(current) < 0) {
                s.subs.push(current);
                current.deps.push(s);
            }
            return s.value;
        },
        set: function (nv) {
            if (Object.is(nv, s.value))
                return;
            s.value = nv;
            var subs = s.subs.slice();
            for (var i = 0; i < subs.length; i++)
                subs[i].invalidate();
            if (!batchDepth)
                flush();
        }
    };
}

function Node(fn, isEffect) {
    this.fn = fn;
    this.isEffect = isEffect;
    this.deps = [];
    this.subs = [];
    this.dirty = true;
    this.value = undefined;
    this.runs = 0;
}
Node.prototype.invalidate = function () {
    if (this.dirty)
        return;
    this.dirty = true;
    if (this.isEffect) {
        if (pending.indexOf(this) < 0)
            pending.push(this);
    } else {
        var subs = this.subs.slice();
        for (var i = 0; i < subs.length; i++)
            subs[i].invalidate();
    }
};
Node.prototype.run = function () {
    for (var i = 0; i < this.deps.length; i++) {
        var subs = this.deps[i].subs;
        var at = subs.indexOf(this);
        if (at >= 0)
            subs.splice(at, 1);
    }
    this.deps = [];
    var prev = current;
    current = this;
    try {
        this.value = this.fn();
    } finally {
        current = prev;
    }
    this.runs++;
    this.dirty = false;
};

function computed(fn) {
    var n = new Node(fn, false);
    var s = n;
    return {
        node: n,
        get: function () {
            if (n.dirty)
                n.run();
            if (current && n.subs.indexOf(current) < 0) {
                n.subs.push(current);
                current.deps.push(n);
            }
            return n.value;
        }
    };
}
function effect(fn) {
    var n = new Node(fn, true);
    n.run();
    return n;
}
function flush() {
    while (pending.length) {
        var n = pending.shift();
        if (n.dirty)
            n.run();
    }
}
function batch(fn) {
    batchDepth++;
    try {
        fn();
    } finally {
        batchDepth--;
    }
    if (!batchDepth)
        flush();
}

function test() {
    current = null; batchDepth = 0; pending = [];
    var log = [];
    var a = signal(1), b = signal(2), flag = signal(true);
    var sum = computed(function () { return a.get() + b.get(); });
    var dbl = computed(function () { return sum.get() * 2; });
    var tri = computed(function () { return sum.get() * 3; });
    var both = computed(function () { return dbl.get() + tri.get(); });
    var pick = computed(function () { return flag.get() ? a.get() : b.get(); });
    var e1 = effect(function () { log.push("both=" + both.get()); });
    var e2 = effect(function () { log.push("pick=" + pick.get()); });
    a.set(5);
    b.set(10);
    batch(function () {
        a.set(1);
        b.set(1);
        batch(function () { a.set(2); });
        log.push("inside");
    });
    flag.set(false);
    a.set(100);
    b.set(7);
    a.set(100);
    var r = [log.join(";"), e1.runs, e2.runs, sum.node.runs, both.node.runs, pick.node.runs, a.get(), both.get()];
    log.length = 0;
    var items = [];
    for (var i = 0; i < 30; i++)
        items.push(signal(i));
    var total = computed(function () {
        var t = 0;
        for (var j = 0; j < items.length; j++)
            t += items[j].get();
        return t;
    });
    var seen = [];
    var e3 = effect(function () { seen.push(total.get()); });
    batch(function () {
        for (var k = 0; k < items.length; k += 3)
            items[k].set(items[k].get() + 1);
    });
    items[1].set(1);
    items[2].set(50);
    r.push(seen.join(","), e3.runs, total.node.runs);
    return r;
}
