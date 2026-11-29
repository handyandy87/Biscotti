var hot = 300;

function get(a, i) {
    return a[i];
}

function test() {
    var a = [0, 1, 2, 3, 4, 5, 6, 7];
    var out = [];
    for (var i = 0; i < 80; i++) {
        if (i === 30)
            delete a[3];
        if (i === 50)
            a.length = 12;
        if (i === 60)
            a[10] = "ten";
        out.push(String(get(a, i % 12)));
    }
    return [out.slice(0, 12).join(), out.slice(48, 60).join(), out.slice(60, 72).join(), 3 in a, 9 in a];
}
