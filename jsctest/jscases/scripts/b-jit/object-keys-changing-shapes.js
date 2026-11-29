var hot = 200;

function test() {
    var s = 0;
    var seen = [];
    for (var i = 0; i < 60; i++) {
        var o = {};
        for (var j = 0; j < i % 6; j++)
            o["k" + ((i + j) % 6)] = j;
        o[3] = "idx";
        o[1] = "idx2";
        var keys = Object.keys(o);
        s += keys.length * (i % 4 + 1) + Object.values(o).length + Object.entries(o).length;
        var forIn = "";
        for (var k in o)
            forIn += k;
        if (i < 6)
            seen.push(keys.join("") + "/" + forIn);
        s += forIn.length;
    }
    return [s, seen];
}
