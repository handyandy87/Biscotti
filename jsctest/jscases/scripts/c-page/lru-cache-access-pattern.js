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

function LRU(cap) {
    this.cap = cap;
    this.map = new Map();
    this.head = { k: null, prev: null, next: null };
    this.tail = { k: null, prev: this.head, next: null };
    this.head.next = this.tail;
    this.evicted = [];
}
LRU.prototype.unlink = function (n) {
    n.prev.next = n.next;
    n.next.prev = n.prev;
};
LRU.prototype.front = function (n) {
    n.next = this.head.next;
    n.prev = this.head;
    this.head.next.prev = n;
    this.head.next = n;
};
LRU.prototype.get = function (k) {
    var n = this.map.get(k);
    if (!n)
        return undefined;
    this.unlink(n);
    this.front(n);
    return n.v;
};
LRU.prototype.set = function (k, v) {
    var n = this.map.get(k);
    if (n) {
        n.v = v;
        this.unlink(n);
        this.front(n);
        return;
    }
    n = { k: k, v: v, prev: null, next: null };
    this.map.set(k, n);
    this.front(n);
    if (this.map.size > this.cap) {
        var old = this.tail.prev;
        this.unlink(old);
        this.map["delete"](old.k);
        this.evicted.push(old.k);
    }
};
LRU.prototype.keys = function () {
    var out = [];
    for (var n = this.head.next; n !== this.tail; n = n.next)
        out.push(n.k);
    return out;
};

function test() {
    var rand = rng(1234);
    var results = [];
    [8, 32, 100].forEach(function (cap) {
        var cache = new LRU(cap);
        var hits = 0, misses = 0;
        for (var i = 0; i < 500; i++) {
            var p = rand();
            var key = p < 0.6 ? "hot" + Math.floor(rand() * 10) : p < 0.9 ? "warm" + Math.floor(rand() * 60) : "cold" + Math.floor(rand() * 5000);
            if (cache.get(key) !== undefined)
                hits++;
            else {
                misses++;
                cache.set(key, i);
            }
        }
        results.push(cap + ":" + hits + "/" + misses + ":" + cache.evicted.length + ":" + cache.keys().slice(0, 3).join("+"));
    });
    var small = new LRU(2);
    small.set("a", 1); small.set("b", 2); small.get("a"); small.set("c", 3);
    small.set("a", 9); small.set("d", 4);
    results.push(small.keys().join(""), small.evicted.join(""), small.get("a"), small.get("b"));
    return results;
}
