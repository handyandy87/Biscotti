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

function genResponse(rand) {
    var edges = [];
    for (var i = 0; i < 40; i++) {
        var tags = [];
        var nt = Math.floor(rand() * 4);
        for (var t = 0; t < nt; t++)
            tags.push({ node: { id: "tag" + Math.floor(rand() * 6), name: ["fps", "rpg", "chill", "music", "speedrun", "irl"][Math.floor(rand() * 6)] } });
        edges.push({
            cursor: "c" + i,
            node: {
                __typename: rand() < 0.8 ? "Stream" : "Rerun",
                id: "s" + i,
                title: rand() < 0.1 ? null : "Stream " + i,
                viewersCount: Math.floor(rand() * 20000),
                broadcaster: { id: "u" + Math.floor(rand() * 15), displayName: "User" + Math.floor(rand() * 15), followers: { totalCount: Math.floor(rand() * 90000) }, isPartner: rand() < 0.4 },
                game: rand() < 0.15 ? null : { id: "g" + Math.floor(rand() * 5), name: "Game" + Math.floor(rand() * 5) },
                tags: { edges: tags },
                previewURL: "https://img.example/live_user_" + i + "-{width}x{height}.jpg"
            }
        });
    }
    return { data: { streams: { edges: edges, pageInfo: { hasNextPage: true, endCursor: "c39" } } }, errors: null, extensions: { durationMs: 12 } };
}

function mapDeep(v, fn) {
    if (Array.isArray(v))
        return v.map(function (x) { return mapDeep(x, fn); });
    if (v !== null && typeof v === "object") {
        var o = {};
        Object.keys(v).forEach(function (k) { o[k] = mapDeep(v[k], fn); });
        return o;
    }
    return fn(v);
}

function flattenEdges(v) {
    if (Array.isArray(v))
        return v.map(flattenEdges);
    if (v !== null && typeof v === "object") {
        var keys = Object.keys(v);
        if (keys.length === 1 && keys[0] === "edges" && Array.isArray(v.edges))
            return v.edges.map(function (e) { return flattenEdges(e.node); });
        var o = {};
        keys.forEach(function (k) {
            if (k !== "cursor")
                o[k] = flattenEdges(v[k]);
        });
        return o;
    }
    return v;
}

function test() {
    var rand = rng(11);
    var resp = genResponse(rand);
    var streams = flattenEdges({ edges: resp.data.streams.edges });
    var thumbs = mapDeep(streams, function (x) {
        return typeof x === "string" ? x.replace("{width}", "320").replace("{height}", "180") : x;
    });
    var live = streams.filter(function (s) { return s.__typename === "Stream" && s.viewersCount > 1000; });
    var byGame = live.reduce(function (acc, s) {
        var g = s.game ? s.game.name : "none";
        acc[g] = acc[g] || { count: 0, viewers: 0, partners: 0 };
        acc[g].count++;
        acc[g].viewers += s.viewersCount;
        if (s.broadcaster.isPartner)
            acc[g].partners++;
        return acc;
    }, {});
    var tagCounts = {};
    streams.forEach(function (s) {
        s.tags.forEach(function (t) { tagCounts[t.name] = (tagCounts[t.name] || 0) + 1; });
    });
    var nulls = 0, strs = 0, nums = 0;
    mapDeep(resp, function (x) {
        if (x === null) nulls++;
        else if (typeof x === "string") strs++;
        else if (typeof x === "number") nums++;
        return x;
    });
    var json = JSON.stringify(resp);
    var round = JSON.parse(json, function (k, v) { return k === "viewersCount" ? v + 1 : v; });
    var cleaned = JSON.stringify(resp.data.streams.edges[0].node, ["id", "title", "game"]);
    var h = 0;
    for (var i = 0; i < json.length; i += 5)
        h = Math.imul(h ^ json.charCodeAt(i), 16777619);
    return [streams.length, live.length, thumbs[3].previewURL, Object.keys(byGame).sort().map(function (k) { return k + ":" + byGame[k].count + "/" + byGame[k].viewers + "/" + byGame[k].partners; }).join(" "),
        Object.keys(tagCounts).sort().map(function (k) { return k + tagCounts[k]; }).join(","), nulls, strs, nums, json.length, round.data.streams.edges[0].node.viewersCount - resp.data.streams.edges[0].node.viewersCount,
        cleaned, h >>> 0];
}
