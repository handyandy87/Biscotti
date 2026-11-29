var hot = 50;

var values = [6596838998, -8241358070, 5614005117, 3387091268, 7581550839, -734522432, -1, 255, 256, -129, 65535, 2147483648, 1.5, -1.5, 254.5, NaN];

function test() {
    var a = new Uint8Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
