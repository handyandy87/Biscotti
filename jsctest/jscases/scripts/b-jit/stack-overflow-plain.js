var hot = 3;

function down(n) {
    return down(n + 1) + 1;
}

function test() {
    var caught = [];
    for (var i = 0; i < 3; i++) {
        try {
            down(0);
        } catch (e) {
            caught.push(e instanceof RangeError);
        }
    }
    var s = 0;
    for (var j = 0; j < 1000; j++)
        s += j;
    return [caught, s];
}
