var hot = 3;

function test() {
    var o = {
        toString: function () { return "" + this; }
    };
    var name = "none";
    try {
        String(o);
    } catch (e) {
        name = e.constructor.name;
    }
    var arr = [];
    arr[0] = arr;
    var s = arr.join();
    var t = 0;
    for (var i = 0; i < 100; i++)
        t += String(i).length;
    return [name, s, t];
}
