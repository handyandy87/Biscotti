var hot = 100;

function test() {
    var arr = [];
    for (var i = 0; i < 40; i++)
        arr.push(i);
    var m = new Map(), st = new Set();
    for (var i = 0; i < 40; i++) {
        m.set("k" + i, i);
        st.add(i % 13);
    }
    var s = 0;
    for (var x of arr)
        s += x;
    for (var [k, v] of m)
        s += k.length + v;
    for (var v of st)
        s += v * 2;
    for (var ch of "hello w\u00f6rld")
        s += ch.charCodeAt(0);
    for (var e of arr.entries())
        s += e[0] * e[1];
    for (var k of Object.keys({ a: 1, b: 2 }))
        s += k.length;
    return [s, st.size, m.size];
}
