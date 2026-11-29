var hot = 50;

function test() {
    var r = [];
    var types = [Int8Array, Uint8Array, Int16Array, Uint16Array, Int32Array, Uint32Array];
    for (var t = 0; t < types.length; t++) {
        var T = types[t];
        var a = new T(new SharedArrayBuffer(4 * T.BYTES_PER_ELEMENT));
        r.push(Atomics.store(a, 0, 200));
        r.push(Atomics.add(a, 0, 100), Atomics.load(a, 0));
        r.push(Atomics.sub(a, 0, 400), Atomics.load(a, 0));
        r.push(Atomics.and(a, 0, 0x5555), Atomics.load(a, 0));
        r.push(Atomics.or(a, 0, 0x1234), Atomics.load(a, 0));
        r.push(Atomics.xor(a, 0, 0xff0f), Atomics.load(a, 0));
        r.push(Atomics.exchange(a, 1, -5), Atomics.load(a, 1));
        r.push(Atomics.compareExchange(a, 1, -5, 77), Atomics.compareExchange(a, 1, -5, 3), Atomics.load(a, 1));
        r.push(Atomics.store(a, 2, 1.9), Atomics.store(a, 3, -1), a[2], a[3]);
        r.push(Atomics.isLockFree(T.BYTES_PER_ELEMENT));
    }
    var plain = new Int32Array(4);
    r.push(Atomics.add(plain, 0, 7), Atomics.exchange(plain, 0, 9), Atomics.load(plain, 0));
    var big = new BigInt64Array(new SharedArrayBuffer(16));
    r.push(String(Atomics.store(big, 0, 5n)), String(Atomics.add(big, 0, 2n)), String(Atomics.compareExchange(big, 0, 7n, -1n)), String(Atomics.load(big, 0)));
    var bytes = new Uint8Array(new SharedArrayBuffer(8));
    var words = new Int32Array(bytes.buffer);
    Atomics.store(words, 0, 0x01020304);
    r.push(Array.from(bytes).join("."));
    try {
        Atomics.add(words, 99, 1);
    } catch (e) {
        r.push(e.name);
    }
    return r;
}
