var hot = 60;

function setIn(obj, path, value) {
    if (path.length === 0)
        return value;
    var k = path[0];
    var child = obj === undefined || obj === null ? undefined : obj[k];
    var next = setIn(child, path.slice(1), value);
    if (next === child)
        return obj;
    if (Array.isArray(obj)) {
        var copy = obj.slice();
        copy[k] = next;
        return copy;
    }
    if (obj === undefined || obj === null)
        return typeof k === "number" ? Object.assign([], { [k]: next }) : { [k]: next };
    return Object.assign({}, obj, { [k]: next });
}
function updateIn(obj, path, fn) {
    var cur = path.reduce(function (o, k) { return o == null ? undefined : o[k]; }, obj);
    return setIn(obj, path, fn(cur));
}
function deepFreeze(o) {
    Object.getOwnPropertyNames(o).forEach(function (k) {
        if (o[k] !== null && typeof o[k] === "object")
            deepFreeze(o[k]);
    });
    return Object.freeze(o);
}
function sameRefs(a, b, keys) {
    return keys.map(function (k) { return a[k] === b[k] ? "=" : "!"; }).join("");
}

function test() {
    "use strict";
    var state = deepFreeze({
        user: { name: "ann", prefs: { theme: "dark", langs: ["en", "fr"] } },
        feed: [{ id: 1, likes: 0, tags: ["a"] }, { id: 2, likes: 5, tags: [] }],
        ui: { open: false }
    });
    var r = [];
    var s1 = setIn(state, ["user", "prefs", "theme"], "light");
    r.push(sameRefs(state, s1, ["user", "feed", "ui"]), sameRefs(state.user, s1.user, ["name", "prefs"]), s1.user.prefs.theme, state.user.prefs.theme);
    var s2 = setIn(state, ["user", "prefs", "theme"], "dark");
    r.push(s2 === state);
    var s3 = updateIn(state, ["feed", 1, "likes"], function (n) { return n + 1; });
    r.push(sameRefs(state.feed, s3.feed, [0, 1]), s3.feed[1].likes, Array.isArray(s3.feed), Object.isFrozen(s3.feed));
    var s4 = setIn(state, ["ui", "panels", 2, "title"], "x");
    r.push(JSON.stringify(s4.ui), Array.isArray(s4.ui.panels), s4.ui.panels.length, 0 in s4.ui.panels);
    var thrown = [];
    try { state.ui.open = true; } catch (e) { thrown.push(e instanceof TypeError ? "T" : "?"); }
    try { state.feed.push(1); } catch (e) { thrown.push(e instanceof TypeError ? "T" : "?"); }
    try { delete state.user.name; } catch (e) { thrown.push(e instanceof TypeError ? "T" : "?"); }
    try { state.nope = 1; } catch (e) { thrown.push(e instanceof TypeError ? "T" : "?"); }
    r.push(thrown.join(""), Object.isFrozen(state.feed[0].tags), Object.isFrozen(s1), Object.isFrozen(s1.user.prefs.langs));
    var cur = state;
    var changed = 0;
    for (var i = 0; i < 60; i++) {
        var next = i % 4 === 0 ? setIn(cur, ["feed", i % 2, "likes"], i) : i % 4 === 1 ? setIn(cur, ["ui", "open"], i % 2 === 1) : i % 4 === 2 ? updateIn(cur, ["feed", 0, "tags"], function (t) { return t.length > 3 ? [] : t.concat("t"); }) : setIn(cur, ["user", "name"], "ann");
        if (next !== cur)
            changed++;
        cur = next;
    }
    r.push(changed, JSON.stringify(cur.feed), cur.ui.open, cur.user === state.user, cur.user.prefs === state.user.prefs);
    return r;
}
