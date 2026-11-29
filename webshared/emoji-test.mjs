// Runs emoji.js on real strings and checks its table against the engine's own Unicode data: every
// Emoji_Presentation code point goes, and the only Extended_Pictographic ones that stay are KEEP,
// the ones Figtree or CafeStd draw.
//
//   node emoji-test.mjs
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const box = { window: {} };
vm.runInNewContext(fs.readFileSync(path.join(here, 'emoji.js'), 'utf8'), box);
const strip = box.window.Emoji.strip;

const KEEP = [0xA9, 0xAE, 0x2122, 0x2196, 0x2197, 0x2198, 0x2199, 0x2600, 0x2601, 0x2602, 0x2603, 0x260E,
    0x261D, 0x2640, 0x2642, 0x2660, 0x2663, 0x2665, 0x2666, 0x27A1, 0x3299];

let failed = 0;
function eq(got, want, what) {
    if (got !== want) {
        failed++;
        console.log(`FAIL ${what}: got ${JSON.stringify(got)}, want ${JSON.stringify(want)}`);
    }
}

const cases = [
    ['Home is where the main stage is \u{1F499}\u{1F499} featuring Martin Garrix',
        'Home is where the main stage is featuring Martin Garrix'],
    ['\u{1F1FA}\u{1F1F8} vs \u{1F1EF}\u{1F1F5} final', 'vs final'],
    ['family \u{1F468}\u200D\u{1F469}\u200D\u{1F467}\u200D\u{1F466} night', 'family night'],
    ['nice \u{1F44D}\u{1F3FD} one', 'nice one'],
    ['1\uFE0F\u20E32\uFE0F\u20E3#\uFE0F\u20E3 top three', 'top three'],
    ['fi\u{1F525}re', 'fire'],
    ['\u{1F525} both ends \u{1F525}', 'both ends'],
    ['\u{1F534}\u{1F534}2 vs 100 THIEVES | VALORANT', '2 vs 100 THIEVES | VALORANT'],
    ['\u2764\uFE0F love \u2764', 'love'],
    ['\u{1F3C3}\u200D\u2640\uFE0F run', 'run'],
    ['\u{1F3F4}\u{E0067}\u{E0062}\u{E0073}\u{E0063}\u{E0074}\u{E007F} Scotland', 'Scotland'],
    ['stray\uFE0F zero\u200Dwidth\uFE0E', 'stray zerowidth'],
    ['one\n\u{1F389} two\n three \u{1F389}', 'one\ntwo\nthree'],
    ['Café Naïve 東京 Москва \u00A9 2013 \u2122 \u00AE',
        'Café Naïve 東京 Москва \u00A9 2013 \u2122 \u00AE'],
    ['\u2665\u2660\u2663\u2666 \u266A\u266B \u2022 \u00B7 \u2190\u2192\u2197', '\u2665\u2660\u2663\u2666 \u266A\u266B \u2022 \u00B7 \u2190\u2192\u2197'],
    ['untouched  spacing ', 'untouched  spacing '],
    ['\u{1F600}', ''],
    ['', ''],
];
for (const [input, want] of cases) eq(strip(input), want, JSON.stringify(input));
eq(strip(null), null, 'null');
eq(strip(undefined), undefined, 'undefined');

const keep = new Set(KEEP);
let pres = 0, pict = 0;
for (let c = 0; c < 0x110000; c++) {
    if (c >= 0xD800 && c < 0xE000) continue;
    const s = String.fromCodePoint(c);
    const gone = strip('a' + s + 'b') === 'ab';
    if (/\p{Emoji_Presentation}/u.test(s)) {
        pres++;
        if (!gone) eq(strip('a' + s + 'b'), 'ab', `Emoji_Presentation U+${c.toString(16)}`);
    } else if (/\p{Extended_Pictographic}/u.test(s)) {
        pict++;
        if (gone === keep.has(c)) eq(gone, !keep.has(c), `Extended_Pictographic U+${c.toString(16)} removed`);
    }
}
for (const c of KEEP) eq(strip('a ' + String.fromCodePoint(c) + ' b'), 'a ' + String.fromCodePoint(c) + ' b', `keeps U+${c.toString(16)}`);

console.log(`${cases.length} strings, ${pres} Emoji_Presentation and ${pict} other pictographic code points checked`);
if (failed) {
    console.log(`${failed} failed`);
    process.exit(1);
}
console.log('emoji-test: ok');
