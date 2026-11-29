var hot = 300;

function test() {
    var a = 0x12345;
    var b = 0x6789;
    var out = [];
    var h = 0;
    for (var i = 0; i < 70; i++) {
        h = (Math.imul(h, 31) + i) | 0;
        a = a * 7;
        b = (b * 65599) | 0;
        if (i === 10 || i === 25 || i === 60)
            out.push(a, b);
    }
    return [h, out.join(), 65536 * 65536, 46341 * 46341, -46341 * 46341, 0x7fffffff * 0x7fffffff];
}
