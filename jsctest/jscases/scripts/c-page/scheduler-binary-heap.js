var hot = 30;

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

function Heap(less) {
    this.a = [];
    this.less = less;
}
Heap.prototype.push = function (x) {
    var a = this.a;
    var i = a.length;
    a.push(x);
    while (i > 0) {
        var p = (i - 1) >> 1;
        if (!this.less(a[i], a[p]))
            break;
        var t = a[i]; a[i] = a[p]; a[p] = t;
        i = p;
    }
};
Heap.prototype.pop = function () {
    var a = this.a;
    var top = a[0];
    var last = a.pop();
    if (a.length) {
        a[0] = last;
        var i = 0;
        for (;;) {
            var l = 2 * i + 1, r = l + 1, m = i;
            if (l < a.length && this.less(a[l], a[m]))
                m = l;
            if (r < a.length && this.less(a[r], a[m]))
                m = r;
            if (m === i)
                break;
            var t = a[i]; a[i] = a[m]; a[m] = t;
            i = m;
        }
    }
    return top;
};

function test() {
    var rand = rng(606);
    var seq = 0;
    var heap = new Heap(function (a, b) {
        return a.priority !== b.priority ? a.priority < b.priority : a.seq < b.seq;
    });
    var clock = 0;
    var done = [];
    var started = 0;
    function submit(name, priority, cost, spawns) {
        heap.push({ name: name, priority: priority, cost: cost, spawns: spawns, seq: seq++, at: clock });
    }
    for (var i = 0; i < 120; i++)
        submit("t" + i, Math.floor(rand() * 5), 1 + Math.floor(rand() * 4), rand() < 0.15 ? 2 : 0);
    var maxWait = 0;
    var order = [];
    while (heap.a.length) {
        var task = heap.pop();
        started++;
        maxWait = Math.max(maxWait, clock - task.at);
        clock += task.cost;
        order.push(task.name);
        for (var k = 0; k < task.spawns; k++)
            submit(task.name + "." + k, Math.floor(rand() * 5), 1 + Math.floor(rand() * 2), 0);
        if (started % 17 === 0)
            submit("late" + started, 0, 1, 0);
        done.push(task.priority);
    }
    var sortedOk = true;
    var h2 = new Heap(function (a, b) { return a < b; });
    var nums = [];
    for (i = 0; i < 200; i++) {
        var v = Math.floor(rand() * 1000);
        nums.push(v);
        h2.push(v);
    }
    var out = [];
    while (h2.a.length)
        out.push(h2.pop());
    var ref = nums.slice().sort(function (a, b) { return a - b; });
    for (i = 0; i < ref.length; i++)
        if (ref[i] !== out[i])
            sortedOk = false;
    var h = 0;
    for (i = 0; i < order.length; i++)
        for (var c = 0; c < order[i].length; c++)
            h = Math.imul(h ^ order[i].charCodeAt(c), 16777619);
    return [order.length, clock, maxWait, order.slice(0, 8).join(","), h >>> 0, sortedOk, done.slice(0, 20).join("")];
}
