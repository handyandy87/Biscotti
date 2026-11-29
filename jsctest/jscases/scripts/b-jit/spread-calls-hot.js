var hot = 80;

function add3(a, b, c) { return a + b * 2 + c * 3; }
function count() { return arguments.length; }
function Ctor(a, b) { this.s = a + b; }

function test() {
    var arr = [1, 2, 3];
    var s = 0;
    for (var i = 0; i < 40; i++) {
        s += add3(...arr);
        s += add3(i, ...[1, 2]);
        s += count(...arr, ...arr, i);
        s += count(...[], ...new Set([1, 2, 2, 3]));
        s += new Ctor(...[i, 1]).s;
        s += Math.max(...arr, i);
        s += [...arr, ...arr.map(function (x) { return x * i; })].length;
        s += [..."h\u00e9llo"].length;
    }
    return [s, count(...arr, ...arr), Math.max(...[]), [..."ab", ...[1]].join()];
}
