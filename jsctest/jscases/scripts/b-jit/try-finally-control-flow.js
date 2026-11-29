var hot = 300;

function f(i) {
    var log = 0;
    for (var j = 0; j < 5; j++) {
        try {
            if (j === 1)
                continue;
            if (j === i % 5 + 2)
                break;
            log += 10;
        } finally {
            log += 1;
        }
    }
    return log;
}

function g(i) {
    try {
        if (i % 2)
            return "odd";
        return "even";
    } finally {
        if (i % 4 === 0)
            return "four";
    }
}

function test() {
    var s = 0, gs = [];
    for (var i = 0; i < 40; i++) {
        s += f(i);
        gs.push(g(i)[0]);
    }
    return [s, gs.slice(0, 8).join(""), gs.join("").length];
}
