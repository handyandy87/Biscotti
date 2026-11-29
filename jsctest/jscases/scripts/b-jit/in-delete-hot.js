var hot = 200;

function test() {
    var o = { a: 1, b: 2, c: 3 };
    var arr = [1, 2, , 4];
    var s = 0;
    for (var i = 0; i < 80; i++) {
        var k = ["a", "b", "c", "d", "toString", 0, 2, 3][i % 8];
        s += (k in o ? 1 : 0) + (k in arr ? 2 : 0);
        if (i % 10 === 5)
            delete o[["a", "b", "c"][((i / 10) | 0) % 3]];
        if (i % 16 === 0)
            o.d = i;
        if (i % 9 === 0)
            delete arr[i % 4];
    }
    return [s, Object.keys(o).join(), arr.length, 2 in arr, delete o.nothing, delete arr[100]];
}
