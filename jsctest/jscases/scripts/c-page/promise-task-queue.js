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

function Queue(limit) {
    this.limit = limit;
    this.running = 0;
    this.waiting = [];
    this.maxRunning = 0;
    this.log = [];
}
Queue.prototype.add = function (name, fn) {
    var self = this;
    return new Promise(function (resolve, reject) {
        self.waiting.push({ name: name, fn: fn, resolve: resolve, reject: reject });
        self.pump();
    });
};
Queue.prototype.pump = function () {
    var self = this;
    while (this.running < this.limit && this.waiting.length) {
        var job = this.waiting.shift();
        this.running++;
        this.maxRunning = Math.max(this.maxRunning, this.running);
        this.log.push("start " + job.name);
        (function (job) {
            Promise.resolve().then(job.fn).then(function (v) {
                self.log.push("done " + job.name);
                job.resolve(v);
            }, function (e) {
                self.log.push("fail " + job.name);
                job.reject(e);
            }).then(function () {
                self.running--;
                self.pump();
            });
        })(job);
    }
};

function ticks(n) {
    var p = Promise.resolve();
    for (var i = 0; i < n; i++)
        p = p.then(function () {});
    return p;
}

async function test() {
    var rand = rng(9);
    var q = new Queue(3);
    var jobs = [];
    var shared = 0;
    for (var i = 0; i < 12; i++) {
        (function (i) {
            var delay = Math.floor(rand() * 6);
            var fail = i % 5 === 4;
            jobs.push(q.add("j" + i, async function () {
                await ticks(delay);
                shared += i;
                if (fail)
                    throw new Error("e" + i);
                return i * i;
            }));
        })(i);
    }
    var settled = await Promise.allSettled(jobs);
    var summary = settled.map(function (s) { return s.status === "fulfilled" ? s.value : "x" + s.reason.message; });
    var q2 = new Queue(1);
    var order = [];
    var all = await Promise.all([1, 2, 3, 4].map(function (n) {
        return q2.add("s" + n, function () { order.push(n); return n; });
    }));
    var race = await Promise.race([ticks(3).then(function () { return "slow"; }), ticks(1).then(function () { return "fast"; })]);
    var any = await Promise.any([Promise.reject(1), ticks(2).then(function () { return "ok"; })]);
    return [summary.join(","), q.maxRunning, shared, q.log.slice(0, 8).join(";"), q.log.length, all.join(""), order.join(""), q2.maxRunning, race, any];
}
