var hot = 40;

function Store() {
    this.base = {};
    this.layers = [];
    this.roots = {};
}
Store.prototype.get = function (id) {
    var rec = this.base[id];
    var out = rec ? Object.assign({}, rec) : null;
    for (var i = 0; i < this.layers.length; i++) {
        var patch = this.layers[i].patch[id];
        if (patch !== undefined) {
            if (patch === null)
                out = null;
            else
                out = Object.assign(out || {}, patch);
        }
    }
    return out;
};
Store.prototype.commit = function (patch) {
    for (var id in patch) {
        if (patch[id] === null)
            delete this.base[id];
        else
            this.base[id] = Object.assign(this.base[id] || {}, patch[id]);
    }
};
Store.prototype.optimistic = function (tag, patch) {
    this.layers.push({ tag: tag, patch: patch });
};
Store.prototype.rollback = function (tag) {
    var n = this.layers.length;
    this.layers = this.layers.filter(function (l) { return l.tag !== tag; });
    return n - this.layers.length;
};
Store.prototype.gc = function () {
    var live = {};
    var queue = Object.keys(this.roots);
    while (queue.length) {
        var id = queue.shift();
        if (live[id])
            continue;
        live[id] = true;
        var rec = this.base[id];
        if (!rec)
            continue;
        var keys = Object.keys(rec);
        for (var i = 0; i < keys.length; i++) {
            var v = rec[keys[i]];
            if (v && typeof v === "object" && !Array.isArray(v) && v.ref)
                queue.push(v.ref);
            else if (Array.isArray(v))
                for (var j = 0; j < v.length; j++)
                    if (v[j] && v[j].ref)
                        queue.push(v[j].ref);
        }
    }
    var removed = [];
    for (var k in this.base) {
        if (!live[k]) {
            removed.push(k);
            delete this.base[k];
        }
    }
    return removed.sort();
};

function snap(store, ids) {
    return ids.map(function (id) {
        var r = store.get(id);
        return id + "=" + (r ? JSON.stringify(r) : "null");
    }).join(" ");
}

function test() {
    var s = new Store();
    s.roots["ROOT"] = true;
    s.commit({
        ROOT: { viewer: { ref: "u1" }, feed: [{ ref: "p1" }, { ref: "p2" }] },
        u1: { name: "ann", likes: 0 },
        p1: { title: "one", author: { ref: "u1" }, likedBy: [] },
        p2: { title: "two", author: { ref: "u2" } },
        u2: { name: "bob" },
        p3: { title: "orphan", author: { ref: "u3" } },
        u3: { name: "cy" },
        a: { next: { ref: "b" } },
        b: { next: { ref: "a" } }
    });
    var out = [];
    var ids = ["u1", "p1", "p3"];
    out.push(snap(s, ids));
    s.optimistic("like1", { u1: { likes: 1 }, p1: { likedBy: [{ ref: "u1" }] } });
    s.optimistic("rename", { u1: { name: "ANN" } });
    out.push(snap(s, ids));
    out.push(s.rollback("like1"));
    out.push(snap(s, ids));
    s.optimistic("del", { p3: null });
    out.push(snap(s, ids));
    s.optimistic("tmp", { u9: { name: "temp" } });
    var before = s.get("u9");
    out.push(before.name, s.rollback("tmp"), s.get("u9"));
    s.commit({ u1: { likes: 5 }, p1: { likedBy: [{ ref: "u1" }, { ref: "u2" }] } });
    out.push(s.rollback("rename"), s.rollback("del"), snap(s, ids));
    var removed = s.gc();
    out.push(removed.join(","), Object.keys(s.base).sort().join(","));
    s.commit({ ROOT: { feed: [{ ref: "p1" }] } });
    out.push(s.gc().join(","));
    s.commit({ ROOT: { cycle: { ref: "a" } } });
    out.push(s.gc().join(","), s.roots.ROOT);
    var cyc = Object.keys(s.base).length;
    delete s.base.ROOT.cycle;
    out.push(s.gc().join(","), cyc, Object.keys(s.base).length);
    return out;
}
