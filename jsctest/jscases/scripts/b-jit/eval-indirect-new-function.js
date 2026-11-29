var hot = 200;

var topLevelMarker = "outer";

function test() {
    var topLevelMarker = "inner";
    var indirect = (0, eval);
    var made = new Function("a", "b", "return a * b + 1;");
    var s = 0, tags = [];
    for (var i = 0; i < 40; i++) {
        s += made(i, 2);
        s += indirect("1 + 2");
        s += new Function("x", "return x + " + i + ";")(1);
        s += eval("i * 2");
        if (i === 0)
            tags.push(typeof indirect("typeof topLevelMarker"), eval("topLevelMarker"), new Function("return typeof topLevelMarker")());
    }
    return [s, tags];
}
