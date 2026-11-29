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

var TAGS = ["div", "span", "ul", "li", "a", "p"];

function genTree(rand, depth, keyBase) {
    var n = { tag: TAGS[Math.floor(rand() * TAGS.length)], props: {}, children: [] };
    var np = Math.floor(rand() * 3);
    for (var i = 0; i < np; i++)
        n.props["p" + Math.floor(rand() * 4)] = "v" + Math.floor(rand() * 5);
    if (depth > 0) {
        var nc = Math.floor(rand() * 5);
        var keys = {};
        for (var c = 0; c < nc; c++) {
            var child = genTree(rand, depth - 1, keyBase);
            if (rand() < 0.75) {
                var k = Math.floor(rand() * 8);
                if (!keys[k]) {
                    keys[k] = true;
                    child.key = k;
                }
            }
            n.children.push(child);
        }
    }
    return n;
}

function mutate(rand, node, depth) {
    var n = { tag: node.tag, props: Object.assign({}, node.props), children: [], key: node.key };
    if (n.key === undefined)
        delete n.key;
    if (rand() < 0.2)
        n.props["p" + Math.floor(rand() * 4)] = "w" + Math.floor(rand() * 3);
    if (rand() < 0.1) {
        var ks = Object.keys(n.props);
        if (ks.length)
            delete n.props[ks[0]];
    }
    var kids = node.children.map(function (c) { return mutate(rand, c, depth - 1); });
    if (rand() < 0.8 && kids.length > 1) {
        var a = Math.floor(rand() * kids.length), b = Math.floor(rand() * kids.length);
        var t = kids[a]; kids[a] = kids[b]; kids[b] = t;
    }
    if (rand() < 0.3 && kids.length > 2)
        kids.push(kids.shift());
    if (rand() < 0.3 && kids.length)
        kids.splice(Math.floor(rand() * kids.length), 1);
    if (rand() < 0.3 && depth > 0) {
        var fresh = genTree(rand, 1, 0);
        fresh.key = 20 + Math.floor(rand() * 3);
        kids.splice(Math.floor(rand() * (kids.length + 1)), 0, fresh);
    }
    if (rand() < 0.1 && kids.length)
        kids[0].tag = kids[0].tag === "div" ? "span" : "div";
    var seen = {};
    n.children = kids.filter(function (c) {
        if (c.key === undefined)
            return true;
        if (seen[c.key])
            return false;
        seen[c.key] = true;
        return true;
    });
    return n;
}

var nextId;
function mount(v, ops, parentId, index) {
    v._id = nextId++;
    var spec = { id: v._id, tag: v.tag, props: Object.assign({}, v.props) };
    ops.push({ op: "insert", parent: parentId, index: index, spec: spec });
    for (var i = 0; i < v.children.length; i++)
        mount(v.children[i], ops, v._id, i);
}
function keyOf(c, i) { return c.key !== undefined ? "k" + c.key : "i" + i; }

function diff(a, b, ops, counts) {
    b._id = a._id;
    var k;
    for (k in b.props) {
        if (a.props[k] !== b.props[k]) {
            ops.push({ op: "set", id: a._id, k: k, v: b.props[k] });
            counts.set++;
        }
    }
    for (k in a.props) {
        if (!(k in b.props)) {
            ops.push({ op: "del", id: a._id, k: k });
            counts.del++;
        }
    }
    var oldMap = {};
    var cur = [];
    a.children.forEach(function (c, i) { oldMap[keyOf(c, i)] = c; });
    var newMap = {};
    b.children.forEach(function (c, i) { newMap[keyOf(c, i)] = c; });
    a.children.forEach(function (c, i) {
        var key = keyOf(c, i);
        var m = newMap[key];
        if (!m || m.tag !== c.tag) {
            ops.push({ op: "remove", parent: a._id, id: c._id });
            counts.remove++;
            delete oldMap[key];
        } else
            cur.push(c._id);
    });
    b.children.forEach(function (c, i) {
        var key = keyOf(c, i);
        var o = oldMap[key];
        if (o && o.tag === c.tag) {
            if (cur[i] !== o._id) {
                ops.push({ op: "move", parent: a._id, id: o._id, index: i });
                counts.move++;
                cur.splice(cur.indexOf(o._id), 1);
                cur.splice(i, 0, o._id);
            }
            diff(o, c, ops, counts);
        } else {
            var start = ops.length;
            mount(c, ops, a._id, i);
            counts.insert += ops.length - start;
            cur.splice(i, 0, c._id);
        }
    });
}

function applyOps(ops) {
    var dom = {};
    var root = null;
    for (var i = 0; i < ops.length; i++) {
        var o = ops[i];
        if (o.op === "insert") {
            var node = { id: o.spec.id, tag: o.spec.tag, props: o.spec.props, kids: [] };
            dom[node.id] = node;
            if (o.parent === null)
                root = node;
            else
                dom[o.parent].kids.splice(o.index, 0, node);
        } else if (o.op === "remove") {
            var kids = dom[o.parent].kids;
            kids.splice(kids.indexOf(dom[o.id]), 1);
        } else if (o.op === "move") {
            var ks = dom[o.parent].kids;
            var n = dom[o.id];
            ks.splice(ks.indexOf(n), 1);
            ks.splice(o.index, 0, n);
        } else if (o.op === "set")
            dom[o.id].props[o.k] = o.v;
        else if (o.op === "del")
            delete dom[o.id].props[o.k];
    }
    return root;
}
function ser(n, kidsName) {
    var ps = Object.keys(n.props).sort().map(function (k) { return k + "=" + n.props[k]; }).join(" ");
    return "<" + n.tag + (ps ? " " + ps : "") + ">" + n[kidsName].map(function (c) { return ser(c, kidsName); }).join("") + "</" + n.tag + ">";
}
function hashStr(s) {
    var h = 0x811c9dc5;
    for (var i = 0; i < s.length; i++)
        h = Math.imul(h ^ s.charCodeAt(i), 16777619);
    return h >>> 0;
}

function test() {
    var rand = rng(99);
    var counts = { insert: 0, remove: 0, move: 0, set: 0, del: 0 };
    var allOk = 0;
    var h = 0;
    var total = 0;
    for (var round = 0; round < 7; round++) {
        nextId = 1;
        var a = genTree(rand, 3, round);
        var b = mutate(rand, a, 3);
        var ops = [];
        mount(a, ops, null, 0);
        var dom = applyOps(ops);
        var ok1 = ser(dom, "kids") === ser(a, "children");
        var patch = [];
        diff(a, b, patch, counts);
        var dom2 = applyOps(ops.concat(patch));
        var want = ser(b, "children");
        if (ser(dom2, "kids") === want && ok1)
            allOk++;
        total += patch.length;
        h = (h ^ hashStr(want)) >>> 0;
    }
    return [allOk, total, counts.insert, counts.remove, counts.move, counts.set, counts.del, h];
}
