var hot = 300;

function test() {
    var kinds = {};
    var n = undefined, u = undefined, o = {};
    for (var i = 0; i < 80; i++) {
        var fn;
        switch (i % 6) {
        case 0: fn = function () { return n.x; }; break;
        case 1: fn = function () { return u(); }; break;
        case 2: fn = function () { return o.f(); }; break;
        case 3: fn = function () { return new Array(-1); }; break;
        case 4: fn = function () { return (1).toFixed(101); }; break;
        default: fn = function () { return undefinedVariableXyz; };
        }
        try {
            fn();
        } catch (e) {
            kinds[e.constructor.name] = (kinds[e.constructor.name] || 0) + 1;
        }
    }
    return kinds;
}
