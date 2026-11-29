var hot = 50;

function test() {
    var r = [];
    var buf = new ArrayBuffer(8, { maxByteLength: 32 });
    r.push(buf.resizable, buf.byteLength, buf.maxByteLength);
    var tracking = new Uint8Array(buf);
    var fixed = new Uint8Array(buf, 0, 4);
    var wide = new Uint16Array(buf, 2);
    for (var i = 0; i < tracking.length; i++)
        tracking[i] = i + 1;
    r.push(tracking.length, fixed.length, wide.length, wide.byteLength);
    buf.resize(20);
    r.push(buf.byteLength, tracking.length, fixed.length, wide.length, tracking[7], tracking[19], tracking.at(-1));
    for (var j = 8; j < tracking.length; j++)
        tracking[j] = 100 + j;
    r.push(Array.from(tracking).join("."));
    r.push(Array.from(wide).join("."));
    buf.resize(3);
    r.push(buf.byteLength, tracking.length, fixed.length, fixed.byteLength, fixed.byteOffset, wide.length, wide.byteOffset);
    r.push(tracking[5], fixed[0], Array.from(tracking).join("."));
    buf.resize(32);
    r.push(tracking.length, fixed.length, wide.length, tracking[2], tracking[3]);
    try {
        buf.resize(33);
    } catch (e) {
        r.push(e.name);
    }
    var sum = 0;
    for (var m = 0; m < tracking.length; m++)
        sum += tracking[m];
    r.push(sum);
    var plain = new ArrayBuffer(4);
    r.push(plain.resizable, plain.maxByteLength);
    var moved = buf.transfer(8);
    r.push(buf.detached, buf.byteLength, tracking.length, moved.byteLength, moved.resizable);
    var shared = new SharedArrayBuffer(4, { maxByteLength: 16 });
    var sview = new Uint8Array(shared);
    shared.grow(12);
    r.push(shared.growable, shared.byteLength, sview.length);
    return r;
}
