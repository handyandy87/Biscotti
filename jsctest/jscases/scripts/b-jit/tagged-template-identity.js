var hot = 200;

function tag(strings) {
    return strings;
}

function site() {
    return tag`a${1}b${2}c`;
}

function raw(s, ...v) {
    return s.raw.join("|") + ":" + s.join("|") + ":" + v.join();
}

function test() {
    var first = site();
    var same = 0, rawOut = null;
    for (var i = 0; i < 40; i++) {
        if (site() === first)
            same++;
        var t1 = tag`x`, t2 = tag`x`;
        if (t1 !== t2)
            same += 100;
        rawOut = raw`l1\n${i}\tA${"z"}`;
    }
    return [same, first.length, Object.isFrozen(first), Object.isFrozen(first.raw), rawOut];
}
