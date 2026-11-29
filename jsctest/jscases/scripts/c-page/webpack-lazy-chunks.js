var hot = 60;

function test() {
    var chunkQueue = [];
    var installed = { main: 0 };
    var modules = {};
    var cache = {};
    var log = [];
    function require(id) {
        if (cache[id])
            return cache[id].exports;
        if (!modules[id])
            throw new Error("no module " + id);
        var m = cache[id] = { exports: {} };
        modules[id](m, m.exports, require);
        return m.exports;
    }
    function onChunk(data) {
        var ids = data[0], more = data[1], run = data[2];
        for (var id in more) {
            if (Object.prototype.hasOwnProperty.call(more, id))
                modules[id] = more[id];
        }
        var resolves = [];
        for (var i = 0; i < ids.length; i++) {
            var cid = ids[i];
            if (installed[cid] && installed[cid] !== 0 && installed[cid][0])
                resolves.push(installed[cid][0]);
            installed[cid] = 0;
        }
        if (run)
            run(require);
        for (var j = 0; j < resolves.length; j++)
            resolves[j]();
        log.push("chunk " + ids.join("+") + " modules=" + Object.keys(more).sort().join(","));
    }
    var jsonp = {
        push: function (data) {
            log.push("push " + data[0].join("+"));
            onChunk(data);
            return chunkQueue.length;
        }
    };
    var origPush = jsonp.push;
    var hooked = 0;
    jsonp.push = function () {
        hooked++;
        return origPush.apply(jsonp, arguments);
    };
    function load(chunkId, source) {
        if (installed[chunkId] === 0)
            return Promise.resolve();
        if (installed[chunkId])
            return installed[chunkId][2];
        var p = new Promise(function (resolve, reject) {
            installed[chunkId] = [resolve, reject];
        });
        installed[chunkId][2] = p;
        chunkQueue.push(function () { jsonp.push(source); });
        return p;
    }
    function flush() {
        var f;
        while ((f = chunkQueue.shift()))
            f();
    }
    var sources = {
        player: [["player"], {
            p1: function (m, e, r) { e.play = function (x) { return "play:" + x + ":" + r("u1").up(x); }; },
            u1: function (m, e, r) { e.up = function (s) { return String(s).toUpperCase(); }; }
        }],
        chat: [["chat", "emoji"], {
            c1: function (m, e, r) { e.say = function (s) { return "<" + r("e1").map(s) + ">"; }; },
            e1: function (m, e, r) { e.map = function (s) { return s.replace(/:(\w+):/g, function (_, n) { return "[" + n.length + "]"; }); }; }
        }, function (r) { log.push("run chat " + typeof r("c1").say); }]
    };
    var results = [];
    var p1 = load("player", sources.player).then(function () { results.push(require("p1").play("x")); });
    var p2 = load("player", sources.player).then(function () { results.push("second waiter"); });
    var p3 = load("chat", sources.chat).then(function () { results.push(require("c1").say("hi :smile: :a:")); });
    flush();
    return Promise.all([p1, p2, p3]).then(function () {
        var again = load("chat", sources.chat);
        var missing = "";
        try { require("zz"); } catch (e) { missing = e.message; }
        return [results.join("|"), log.join(";"), hooked, Object.keys(installed).join(","), chunkQueue.length, missing, again instanceof Promise];
    });
}
