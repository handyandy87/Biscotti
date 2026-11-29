var hot = 20;

function rng(seed) {
    var s = seed >>> 0;
    return function () {
        s = (s + 0x6D2B79F5) >>> 0;
        var t = s;
        t = Math.imul(t ^ (t >>> 15), t | 1);
        t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
}

function hashStr(h, s) {
    for (var i = 0; i < s.length; i++)
        h = Math.imul(h ^ s.charCodeAt(i), 16777619);
    return h;
}

function Store() {
    this.records = {};
    this.subs = [];
    this.changed = {};
    this.writes = 0;
}
Store.prototype.set = function (id, field, value) {
    var rec = this.records[id] || (this.records[id] = {});
    var old = rec[field];
    var same = typeof value === "object" && value !== null ? JSON.stringify(old) === JSON.stringify(value) : old === value;
    this.writes++;
    if (!same) {
        rec[field] = value;
        this.changed[id] = true;
    }
};
Store.prototype.normalize = function (node, path) {
    var self = this;
    function isObj(v) { return v !== null && typeof v === "object"; }
    function visit(n, p) {
        var id = n.id !== undefined ? n.__typename + ":" + n.id : p;
        for (var key in n) {
            if (key === "id" || key === "__typename")
                continue;
            var v = n[key];
            if (Array.isArray(v)) {
                var refs = [];
                for (var i = 0; i < v.length; i++)
                    refs.push(isObj(v[i]) ? { __ref: visit(v[i], id + "." + key + "[" + i + "]") } : v[i]);
                self.set(id, key, refs);
            } else if (isObj(v)) {
                self.set(id, key, { __ref: visit(v, id + "." + key) });
            } else {
                self.set(id, key, v);
            }
        }
        self.set(id, "__typename", n.__typename || "Anon");
        return id;
    }
    return visit(node, path);
};
Store.prototype.reach = function (root) {
    var seen = {};
    var stack = [root];
    while (stack.length) {
        var id = stack.pop();
        if (seen[id])
            continue;
        seen[id] = true;
        var rec = this.records[id];
        if (!rec)
            continue;
        for (var k in rec) {
            var v = rec[k];
            if (v && v.__ref)
                stack.push(v.__ref);
            else if (Array.isArray(v))
                for (var i = 0; i < v.length; i++)
                    if (v[i] && v[i].__ref)
                        stack.push(v[i].__ref);
        }
    }
    return seen;
};
Store.prototype.subscribe = function (root, cb) {
    this.subs.push({ root: root, cb: cb });
};
Store.prototype.publish = function () {
    var changed = Object.keys(this.changed).sort();
    this.changed = {};
    for (var i = 0; i < this.subs.length; i++) {
        var s = this.subs[i];
        var seen = this.reach(s.root);
        var hit = changed.filter(function (id) { return seen[id]; });
        if (hit.length)
            s.cb(hit);
    }
    return changed;
};

function genPayload(rand, round) {
    var users = [];
    for (var u = 0; u < 4; u++) {
        var uid = Math.floor(rand() * 6);
        users.push({ __typename: "User", id: uid, name: "user" + uid + (rand() < 0.3 ? "x" : ""), followers: Math.floor(rand() * 100) });
    }
    var posts = [];
    for (var p = 0; p < 5; p++) {
        var pid = Math.floor(rand() * 8);
        var comments = [];
        for (var c = 0; c < 3; c++)
            comments.push({ __typename: "Comment", id: round * 10 + c + pid * 100, text: "c" + Math.floor(rand() * 5), author: users[Math.floor(rand() * users.length)] });
        posts.push({ __typename: "Post", id: pid, title: "t" + Math.floor(rand() * 4), author: users[Math.floor(rand() * users.length)], comments: comments, meta: { likes: Math.floor(rand() * 9), tags: ["a", "b" + round % 2] } });
    }
    return { __typename: "Query", viewer: users[0], feed: posts };
}

function test() {
    var rand = rng(4242);
    var store = new Store();
    var notes = [];
    var h = 0;
    store.subscribe("Query", function (ids) { notes.push("Q" + ids.length); });
    store.subscribe("User:1", function (ids) { notes.push("U1[" + ids.join(",") + "]"); });
    store.subscribe("Post:3", function (ids) { notes.push("P3:" + ids.length); });
    var totalChanged = 0;
    for (var round = 0; round < 8; round++) {
        var payload = genPayload(rand, round);
        store.normalize(payload, "Query");
        var changed = store.publish();
        totalChanged += changed.length;
        h = hashStr(h, changed.join(";"));
    }
    var ids = Object.keys(store.records).sort();
    for (var i = 0; i < ids.length; i++)
        h = hashStr(h, ids[i] + JSON.stringify(store.records[ids[i]]));
    return [ids.length, totalChanged, store.writes, notes.length, notes.slice(0, 6).join(" "), h >>> 0, JSON.stringify(store.records["User:1"])];
}
