var hot = 300;

function put(o, k, v) {
    o[k] = v;
    return o[k];
}

function test() {
    var a = { p: 1 }, b = { p: 1 }, c = { p: 1 };
    var out = [];
    for (var i = 0; i < 50; i++) {
        if (i === 25) {
            Object.seal(a);
            Object.preventExtensions(b);
            Object.defineProperty(c, "p", { writable: false });
        }
        out.push(put(a, "p", i), put(a, "q", i), put(b, "p", i), put(b, "q", i), put(c, "p", i));
    }
    return [out.slice(0, 5).join(), out.slice(-5).join(), Object.keys(a).join(), Object.keys(b).join()];
}
