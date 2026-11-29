var hot = 300;

function get(a, i) {
    return a[i];
}

function test() {
    var a = [1, , 3, , 5];
    var out = [];
    for (var i = 0; i < 50; i++) {
        if (i === 20)
            Array.prototype[1] = "p1";
        try {
            out.push(get(a, i % 5));
        } finally {
            if (i === 35)
                delete Array.prototype[1];
        }
    }
    delete Array.prototype[1];
    return [out.slice(0, 5).join(), out.slice(20, 25).join(), out.slice(40, 45).join()];
}
