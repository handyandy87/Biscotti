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

function Trie() {
    this.root = { kids: {}, end: false, weight: 0 };
    this.size = 0;
}
Trie.prototype.insert = function (word, weight) {
    var n = this.root;
    for (var i = 0; i < word.length; i++) {
        var c = word[i];
        n = n.kids[c] || (n.kids[c] = { kids: {}, end: false, weight: 0 });
    }
    if (!n.end)
        this.size++;
    n.end = true;
    n.weight = weight;
};
Trie.prototype.find = function (prefix) {
    var n = this.root;
    for (var i = 0; i < prefix.length && n; i++)
        n = n.kids[prefix[i]];
    return n;
};
Trie.prototype.complete = function (prefix, limit) {
    var n = this.find(prefix);
    var found = [];
    if (!n)
        return found;
    (function walk(node, acc) {
        if (node.end)
            found.push([prefix + acc, node.weight]);
        Object.keys(node.kids).sort().forEach(function (c) { walk(node.kids[c], acc + c); });
    })(n, "");
    found.sort(function (a, b) { return b[1] - a[1] || (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); });
    return found.slice(0, limit).map(function (f) { return f[0]; });
};
Trie.prototype.remove = function (word) {
    var path = [];
    var n = this.root;
    for (var i = 0; i < word.length; i++) {
        path.push([n, word[i]]);
        n = n.kids[word[i]];
        if (!n)
            return false;
    }
    if (!n.end)
        return false;
    n.end = false;
    this.size--;
    for (i = path.length - 1; i >= 0; i--) {
        var child = path[i][0].kids[path[i][1]];
        if (child.end || Object.keys(child.kids).length)
            break;
        delete path[i][0].kids[path[i][1]];
    }
    return true;
};

function countNodes(n) {
    var c = 1;
    for (var k in n.kids)
        c += countNodes(n.kids[k]);
    return c;
}

function test() {
    var rand = rng(808);
    var syl = ["ka", "ri", "to", "mu", "sen", "dra", "lo", "vi", "an", "ex"];
    var words = [];
    var t = new Trie();
    for (var i = 0; i < 400; i++) {
        var w = "";
        var n = 1 + Math.floor(rand() * 3);
        for (var j = 0; j < n; j++)
            w += syl[Math.floor(rand() * syl.length)];
        words.push(w);
        t.insert(w, Math.floor(rand() * 100));
    }
    var r = [t.size, countNodes(t.root)];
    ["ka", "ri", "sen", "x", "", "zz", "dralo"].forEach(function (p) {
        var c = t.complete(p, 5);
        r.push(p + ">" + c.length + ":" + c.join(","));
    });
    var removed = 0;
    for (i = 0; i < 400; i += 3)
        if (t.remove(words[i]))
            removed++;
    r.push(removed, t.size, countNodes(t.root), t.remove("nothing"), t.complete("ka", 3).join(","));
    return r;
}
