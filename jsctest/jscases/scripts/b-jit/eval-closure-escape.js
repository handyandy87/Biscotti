var hot = 200;

function make(n) {
    var v = n;
    eval("var w = 100;");
    return function () { v++; return v + w; };
}

function test() {
    var fs = [];
    for (var i = 0; i < 30; i++)
        fs.push(make(i));
    var s = 0;
    for (var r = 0; r < 3; r++)
        for (var i = 0; i < fs.length; i++)
            s += fs[i]();
    return [s, fs[0](), fs[29]()];
}
