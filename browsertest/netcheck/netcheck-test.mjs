// Runs the netcheck page against server.mjs in a headless WebKit. Every row passes in the Mac's
// WebKit, the console lines match the table, and a server that drops WebSockets shows as fail
// rather than a hang.
//
//   PLAYWRIGHT_DIR=<dir with node_modules/playwright-core> node netcheck-test.mjs
import { createRequire } from 'node:module';
import { start } from './server.mjs';

const require = createRequire((process.env.PLAYWRIGHT_DIR || process.cwd()) + '/');
const { webkit } = require('playwright-core');

const failures = [];
let checks = 0;
function check(name, ok, detail) {
    checks++;
    if (!ok) {
        failures.push(name);
        console.log('FAIL ' + name + (detail === undefined ? '' : ': ' + JSON.stringify(detail)));
    }
}

async function run(browser, base, dropSockets) {
    const context = await browser.newContext();
    if (dropSockets)
        await context.routeWebSocket(/.*/, (ws) => ws.close());
    const page = await context.newPage();
    const lines = [];
    page.on('console', (message) => lines.push(message.text()));
    await page.goto(base);
    await page.waitForFunction(() => window.netcheck && window.netcheck.done, null, { timeout: 120000 });
    const rows = await page.evaluate(() => window.netcheck.rows);
    await context.close();
    return { rows, lines };
}

const server = await start(0);
const base = 'http://127.0.0.1:' + server.address().port + '/';
const browser = await webkit.launch();
try {
    const { rows, lines } = await run(browser, base, false);
    check('twelve rows', rows.length === 12, rows.length);
    for (const [name, state, note] of rows) {
        if (name === 'WebSocket six at once')
            check(name + ' is a note', state === 'note' && /^6 of 6/.test(note), [state, note]);
        else if (name === 'AbortSignal.timeout')
            check(name + ' times out', state === 'pass' || (state === 'note' && /signal.reason is TimeoutError/.test(note)), [state, note]);
        else
            check(name, state === 'pass', [state, note]);
    }
    check('summary line', lines.some((line) => /^netcheck: 12 rows, \d+ pass, 0 fail, [12] note$/.test(line)), lines.filter((line) => line.startsWith('netcheck:')));
    check('a row line per row', lines.filter((line) => line.startsWith('netcheck row: ')).length === rows.length);

    const dropped = await run(browser, base, true);
    const socketRows = dropped.rows.filter(([name]) => name.startsWith('WebSocket') && name !== 'WebSocket six at once');
    check('dropped sockets fail', socketRows.length === 5 && socketRows.every(([, state]) => state === 'fail'), socketRows);
    check('fetch rows don\'t fail without sockets', dropped.rows.filter(([name]) => !name.startsWith('WebSocket')).every(([, state]) => state !== 'fail'));
} finally {
    await browser.close();
    server.close();
}

console.log(checks + ' checks, ' + failures.length + ' failed');
process.exit(failures.length ? 1 : 0);
