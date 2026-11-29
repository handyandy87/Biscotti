function test() {
    var r = [];
    var buf = new ArrayBuffer(16);
    var u8 = new Uint8Array(buf);
    for (var i = 0; i < 16; i++)
        u8[i] = i;
    var sub = u8.subarray(4, 10);
    sub[0] = 99;
    r.push(u8[4], sub.length, sub.byteOffset, sub.buffer === buf, u8.subarray(-4).join(), u8.subarray(2, -2).length, u8.subarray(10, 4).length, u8.subarray(20).length, u8.subarray().length);
    var sl = u8.slice(4, 8);
    sl[0] = 1;
    r.push(sl.join(), u8[4], sl.buffer === buf, u8.slice(-3).join(), u8.slice(5, 2).length);
    var o = new Uint8Array([0, 1, 2, 3, 4, 5, 6, 7]);
    o.set(o.subarray(0, 4), 2);
    r.push(o.join());
    o = new Uint8Array([0, 1, 2, 3, 4, 5, 6, 7]);
    o.set(o.subarray(2, 6), 0);
    r.push(o.join());
    o = new Uint8Array([0, 1, 2, 3, 4, 5, 6, 7]);
    o.set(o.subarray(1, 5), 3);
    r.push(o.join());
    var f = new Float64Array([1.5, 2.5, 3.5]);
    var i16 = new Int16Array(5);
    i16.set(f, 1);
    i16.set([300000, -300000], 3);
    r.push(i16.join());
    try { new Uint8Array(4).set([1, 2, 3], 2); } catch (e) { r.push(e.constructor.name); }
    try { new Uint8Array(4).set([1], -1); } catch (e) { r.push(e.constructor.name); }
    var w = new Uint16Array(buf, 2, 4);
    r.push(w.length, w.byteOffset, w.byteLength, w.subarray(1, 3).byteOffset, new Uint8Array(buf, 8).length, new Uint32Array(buf, 4, 2).byteLength);
    try { new Uint16Array(buf, 1); } catch (e) { r.push(e.constructor.name); }
    try { new Uint32Array(new ArrayBuffer(7)); } catch (e) { r.push(e.constructor.name); }
    r.push(new Uint8Array(buf.slice(4, 8)).join(), buf.slice(-2).byteLength, buf.byteLength, new Uint8Array([1, 2, 3]).fill(7, 1).join(), new Uint8Array([1, 2, 3, 4]).copyWithin(0, 2).join(), Uint8Array.from([1, 2, 3], function (x) { return x * 100; }).join(), Uint8Array.of(1, 2, 300).join());
    r.push(new Uint8Array([5, 6, 7]).map(function (x, i) { return x * i; }).join(), new Int8Array([1, 2, 3]).reverse().join(), new Uint8Array([1, 2, 3]).indexOf(3), new Uint8Array([1, 2, 3]).includes(2), new Float32Array([NaN]).includes(NaN), new Float32Array([NaN]).indexOf(NaN), new Uint8Array([1, 2, 3]).join("-"), new Uint8Array(3).toString(), new Int16Array([1, 2, 3]).at(-1), Array.prototype.slice.call(new Uint8Array([4, 5])).join());
    return r;
}
var hot = 60;
