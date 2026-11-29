var hot = 200;

function outer() {
    var args = arguments;
    return function () {
        var t = 0;
        for (var i = 0; i < args.length; i++)
            t += args[i];
        return t;
    };
}

function sumArgs() {
    var t = 0;
    for (var i = 0; i < arguments.length; i++)
        t += arguments[i];
    return t;
}

function forward() {
    return sumArgs.apply(null, arguments) + sumArgs.apply(this, [arguments.length]);
}

function test() {
    var s = 0;
    for (var i = 0; i < 40; i++) {
        s += outer(i, 1, 2)();
        s += forward(i, i, i);
        s += sumArgs.apply(null, [1, 2, 3, i]);
        s += Array.prototype.slice.call(arguments).length;
    }
    return [s, outer()(), forward(), Array.from(outer.apply(null, [1, 2]) ? [1] : []).length];
}
