var hot = 300;

function set(o, v) {
    "use strict";
    o.x = v;
}

function add(o, v) {
    "use strict";
    o.z = v;
}

function test() {
    var o = { x: 0 };
    var thrown = 0, kinds = "";
    for (var i = 0; i < 60; i++) {
        if (i === 30)
            Object.freeze(o);
        try {
            set(o, i);
        } catch (e) {
            thrown++;
            kinds = e.constructor.name;
        }
        try {
            add(o, i);
        } catch (e) {
            thrown += 100;
        }
    }
    return [o.x, thrown, kinds, o.z];
}
