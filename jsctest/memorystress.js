// jsctest's memory stress (JSCTEST_MEMORY_STRESS=1). Keeps 1 MiB more every step and makes 4 MiB of
// garbage next to it, with memoryPoll() giving the watchdog's releases a turn every 10 ms. Kept
// memory never goes, so the soft line comes first, then the hard line, and a hard release can't get
// back under it, which is the exhausted case. Stops there, or at 400 MiB kept when nothing trips.
// A step takes at least 250 ms so the watchdog's once-a-second check sees the climb.
var kept = [];
var soft = 0, hard = 0, exhausted = 0, inUseKiB = 0;
var started = now();

function poll() {
    var parts = memoryPoll().split(' ');
    var s = +parts[0], h = +parts[1], e = +parts[2];
    inUseKiB = +parts[3];
    if (s != soft || h != hard || e != exhausted) {
        print('stress: ' + ((now() - started) / 1000).toFixed(1) + ' s, kept ' + kept.length + ' MiB, in use ' + (inUseKiB / 1024).toFixed(1) +
            ' MiB, soft ' + s + ', hard ' + h + ', exhausted ' + e + ', collections ' + gcCount());
    }
    soft = s;
    hard = h;
    exhausted = e;
}

function garbage() {
    var total = 0;
    for (var i = 0; i < 4; i++) {
        var bytes = new Uint8Array(1024 * 1024);
        bytes[i] = i;
        total += bytes.length;
    }
    return total;
}

print('stress: start, ' + memoryPoll());
while (!exhausted && kept.length < 400) {
    var step = now();
    var block = new Uint8Array(1024 * 1024);
    for (var j = 0; j < block.length; j += 4096)
        block[j] = j & 255;
    kept.push(block);
    garbage();
    while (now() - step < 250) {
        poll();
        var wait = now();
        while (now() - wait < 10) { }
    }
    if (kept.length % 10 == 0)
        print('stress: kept ' + kept.length + ' MiB, in use ' + (inUseKiB / 1024).toFixed(1) + ' MiB, collections ' + gcCount() + ', ' + gcStats());
}
print('stress: stopped at ' + kept.length + ' MiB kept, soft ' + soft + ', hard ' + hard + ', exhausted ' + exhausted);
kept = [];
gc();
poll();
print('stress: after letting go, in use ' + (inUseKiB / 1024).toFixed(1) + ' MiB, collections ' + gcCount());
