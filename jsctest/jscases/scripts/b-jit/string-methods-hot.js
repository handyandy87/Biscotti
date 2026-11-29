var hot = 200;

function test() {
    var s = 0;
    var out = [];
    for (var i = 0; i < 50; i++) {
        var t = "item-" + i + "-x";
        s += t.indexOf("-") + t.split("-").length + t.substring(2, 5).length + t.toUpperCase().charCodeAt(0) + t.replace("x", "yy").length + t.padStart(10, "0").length + (t.startsWith("item") ? 1 : 0);
        if (i % 25 === 0)
            out.push(t.slice(-3), t.padEnd(9, "ab"), t.repeat(2));
    }
    return [s, out.join("|")];
}
