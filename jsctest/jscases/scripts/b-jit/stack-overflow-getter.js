var hot = 3;

function test() {
    var o = {
        get x() { return this.x + 1; }
    };
    var name = "none";
    try {
        o.x;
    } catch (e) {
        name = e.constructor.name;
    }
    var p = { get y() { return 5; } };
    var s = 0;
    for (var i = 0; i < 50; i++)
        s += p.y;
    return [name, s];
}
