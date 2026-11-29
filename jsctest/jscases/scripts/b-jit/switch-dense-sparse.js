var hot = 200;

function dense(n) {
    switch (n) {
    case 0: return 10;
    case 1: return 11;
    case 2: return 12;
    case 3: return 13;
    case 4: return 14;
    case 5: return 15;
    case 6: return 16;
    case 7: return 17;
    default: return -1;
    }
}

function sparse(n) {
    switch (n) {
    case -1000000: return "a";
    case 3: return "b";
    case 77: return "c";
    case 100000: return "d";
    case 0x7fffffff: return "e";
    default: return "z";
    }
}

function fall(n) {
    var r = "";
    switch (n) {
    case 1: r += "1";
    case 2: r += "2"; break;
    default: r += "d";
    case 3: r += "3";
    }
    return r;
}

function test() {
    var s = 0, t = "", u = "";
    var probes = [-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 3.5, "3", null, undefined, 77, 100000, 0x7fffffff, -1000000, 2.5e9];
    for (var i = 0; i < 80; i++) {
        var p = probes[i % probes.length];
        s += dense(p);
        t += sparse(p);
        u += fall(p);
    }
    return [s, t.length, t.slice(0, 20), u.slice(0, 20), u.length];
}
