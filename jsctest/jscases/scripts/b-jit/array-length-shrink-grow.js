var hot = 300;

function test() {
    var a = [];
    var out = [];
    for (var i = 0; i < 60; i++) {
        a.push(i);
        if (i % 10 === 9)
            a.length = a.length - 5;
        if (i === 40)
            a.length = 50;
        out.push(a.length);
    }
    var s = 0;
    for (var i = 0; i < a.length; i++)
        s += a[i] === undefined ? -1 : a[i];
    return [out.slice(-6).join(), s, a.length];
}
