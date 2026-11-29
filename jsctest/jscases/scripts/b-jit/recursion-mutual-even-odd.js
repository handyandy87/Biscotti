var hot = 25;

function isEven(n) { return n === 0 ? true : isOdd(n - 1); }
function isOdd(n) { return n === 0 ? false : isEven(n - 1); }

function test() {
    var r = [];
    for (var i = 0; i < 30; i++)
        r.push(isEven(i) ? 1 : 0);
    return [r.join(""), isEven(10000), isOdd(9999), isEven(7777), isOdd(1001)];
}
