var hot = 200;

function hash(str) {
    var h = 5381;
    for (var i = 0; i < str.length; i++)
        h = ((h << 5) + h + str.charCodeAt(i)) | 0;
    return h;
}

function test() {
    var str = "";
    for (var i = 0; i < 100; i++)
        str += String.fromCharCode(32 + (i * 7) % 90);
    var r = [hash(str), hash(""), hash("a"), hash(str + "\u1234\u00ff")];
    var cnt = 0;
    for (var i = 0; i < str.length; i++)
        if (str.charCodeAt(i) > 80)
            cnt++;
    return [r, cnt, str.charCodeAt(1000), str.charAt(1000) === ""];
}
