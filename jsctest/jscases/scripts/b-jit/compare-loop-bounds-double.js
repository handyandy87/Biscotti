var hot = 300;

function test() {
    var n = 0;
    for (var i = 0; i < 20.5; i++)
        n++;
    var m = 0;
    for (var i = 0; i <= 40; i += 0.5)
        m++;
    var k = 0;
    for (var i = 100; i > 0; i = i / 2)
        k++;
    var l = 0;
    for (var i = "0"; i < 30; i++)
        l++;
    return [n, m, k, l];
}
