var hot = 300;

function K() { this.n = 5; }
K.prototype.f = function () { return this.n + 1; };

function call(o) {
    return o.f();
}

function test() {
    K.prototype.f = function () { return this.n + 1; };
    var o = new K();
    var other = new K();
    var out = [];
    for (var i = 0; i < 80; i++) {
        if (i === 30)
            K.prototype.f = function () { return this.n + 100; };
        if (i === 45)
            other.f = function () { return -1; };
        if (i === 60)
            K.prototype.f = function () { return this.n + 1000; };
        out.push(call(o) + call(other) * 0);
    }
    var s = 0;
    for (var i = 0; i < out.length; i++)
        s += out[i];
    return [s, out[29], out[30], out[60], call(other)];
}
