// Date and Intl in named time zones: fixed offsets for a zone without daylight saving, a northern
// and a southern one, both change days, and the local zone the engine runs in. Runs in any jsc, or
// on a page, and prints "zones: pass <zone>" or "zones: fail <what>". A zone after -- is the one
// the local zone has to be, with its offsets and change days when it's in the table below.
//   TZ=America/Chicago jsc icu/zones.js -- America/Chicago
(function () {
    'use strict';
    var say = typeof print === 'function' ? print : function (text) { console.log(text); };
    var failed = [];
    function check(ok, name) {
        if (!ok)
            failed.push(name);
    }
    function fields(zone, ms) {
        var result = {};
        new Intl.DateTimeFormat('en-US', {
            timeZone: zone, year: 'numeric', month: '2-digit', day: '2-digit',
            hour: '2-digit', minute: '2-digit', second: '2-digit', hourCycle: 'h23'
        }).formatToParts(new Date(ms)).forEach(function (part) {
            if (part.type !== 'literal')
                result[part.type] = Number(part.value);
        });
        return result;
    }
    // Minutes east of UTC that zone shows at ms.
    function offset(zone, ms) {
        var p = fields(zone, ms);
        return (Date.UTC(p.year, p.month - 1, p.day, p.hour, p.minute, p.second) - ms) / 60000;
    }

    var january = Date.UTC(2026, 0, 15, 12);
    var july = Date.UTC(2026, 6, 15, 12);
    // Zone, its offset in January and in July, and the local wall times of its two changes in 2026:
    // the skipped half hour, the UTC it gives, the repeated half hour and its earlier UTC.
    var zones = [
        ['America/Chicago', -360, -300, [2026, 2, 8, 2, 30], Date.UTC(2026, 2, 8, 8, 30),
            [2026, 10, 1, 1, 30], Date.UTC(2026, 10, 1, 6, 30)],
        ['America/New_York', -300, -240],
        ['Europe/Berlin', 60, 120],
        ['Australia/Sydney', 660, 600, [2026, 9, 4, 2, 30], Date.UTC(2026, 9, 3, 16, 30),
            [2026, 3, 5, 2, 30], Date.UTC(2026, 3, 4, 15, 30)],
        ['Asia/Kolkata', 330, 330],
        ['Asia/Tokyo', 540, 540],
        ['UTC', 0, 0]
    ];
    zones.forEach(function (row) {
        check(offset(row[0], january) === row[1], row[0] + ' January');
        check(offset(row[0], july) === row[2], row[0] + ' July');
    });

    check(offset('America/Chicago', Date.UTC(2026, 2, 8, 7, 59)) === -360, 'Chicago before spring forward');
    check(offset('America/Chicago', Date.UTC(2026, 2, 8, 8)) === -300, 'Chicago after spring forward');
    check(offset('America/Chicago', Date.UTC(2026, 10, 1, 6, 59)) === -300, 'Chicago before fall back');
    check(offset('America/Chicago', Date.UTC(2026, 10, 1, 7)) === -360, 'Chicago after fall back');
    check(offset('Australia/Sydney', Date.UTC(2026, 3, 4, 15, 59)) === 660, 'Sydney before April change');
    check(offset('Australia/Sydney', Date.UTC(2026, 3, 4, 16)) === 600, 'Sydney after April change');
    check(offset('Australia/Sydney', Date.UTC(2026, 9, 3, 15, 59)) === 600, 'Sydney before October change');
    check(offset('Australia/Sydney', Date.UTC(2026, 9, 3, 16)) === 660, 'Sydney after October change');

    // The local zone: Date's local fields match Intl's for that zone, in both halves of the year and
    // an older date, and a known zone gets its offsets and change days.
    var zone = new Intl.DateTimeFormat().resolvedOptions().timeZone;
    var aliases = { 'Asia/Calcutta': 'Asia/Kolkata', 'Etc/UTC': 'UTC' };
    var local = aliases[zone] || zone;
    var shellArguments = globalThis.arguments;
    var wanted = shellArguments && shellArguments.length ? shellArguments[0] : null;
    if (wanted)
        check(local === (aliases[wanted] || wanted), 'local zone is ' + zone + ', not ' + wanted);
    [january, july, Date.UTC(2010, 0, 15, 12), Date.UTC(2010, 6, 15, 12)].forEach(function (ms) {
        var date = new Date(ms);
        var p = fields(zone, ms);
        check(date.getFullYear() === p.year && date.getMonth() + 1 === p.month && date.getDate() === p.day
            && date.getHours() === p.hour && date.getMinutes() === p.minute,
            'Date and Intl disagree at ' + new Date(ms).toISOString());
    });
    zones.forEach(function (row) {
        if (row[0] !== local)
            return;
        check(-new Date(january).getTimezoneOffset() === row[1], 'local January offset');
        check(-new Date(july).getTimezoneOffset() === row[2], 'local July offset');
        if (!row[3])
            return;
        var gap = row[3];
        var fold = row[5];
        check(new Date(gap[0], gap[1], gap[2], gap[3], gap[4]).getTime() === row[4], 'skipped time moves forward');
        check(new Date(fold[0], fold[1], fold[2], fold[3], fold[4]).getTime() === row[6], 'repeated time takes the earlier');
    });

    var rejected = false;
    try {
        new Intl.DateTimeFormat('en', { timeZone: 'Mars/Olympus' });
    } catch (e) {
        rejected = e instanceof RangeError;
    }
    check(rejected, 'unknown timeZone accepted');

    if (failed.length)
        say('zones: fail ' + zone + ': ' + failed.join(', '));
    else
        say('zones: pass ' + zone);
}());
