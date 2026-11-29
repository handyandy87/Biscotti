var hot = 300;

function test() {
    var a = 2147483630;
    var b = -2147483630;
    var out = [];
    for (var i = 0; i < 40; i++) {
        a++;
        b--;
        if (i >= 15 && i <= 20)
            out.push(a, b);
    }
    var c = 2147483647;
    var d = c++;
    var e = -2147483648;
    var f = e--;
    var m = 4294967290;
    for (var i = 0; i < 12; i++)
        m++;
    return [out.join(), a, b, c, d, e, f, m];
}
