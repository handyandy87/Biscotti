var hot = 20;

function test() {
    var s = "";
    for (var i = 0; i < 4000; i++)
        s += i % 10;
    var cnt = 0;
    for (var i = 0; i < s.length; i++)
        if (s.charCodeAt(i) === 53)
            cnt++;
    var parts = [];
    for (var i = 0; i < 2000; i++)
        parts.push(i & 7);
    return [s.length, cnt, parts.join("").length, s.slice(-5)];
}
