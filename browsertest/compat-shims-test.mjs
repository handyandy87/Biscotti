// Runs WebCompat.h's shims in a headless WebKit. Mac WebKit has every API they stand in for, so
// one page takes the APIs away first and checks each shim fills its name and answers no, and
// another leaves them and checks no shim replaces the real one.
//
//   PLAYWRIGHT_DIR=<dir with node_modules/playwright-core> node compat-shims-test.mjs <compat-test binary>
import { createRequire } from 'node:module';
import { execFileSync } from 'node:child_process';

const require = createRequire((process.env.PLAYWRIGHT_DIR || process.cwd()) + '/');
const { webkit } = require('playwright-core');

const binary = process.argv[2];
const script = execFileSync(binary, ['--script', 'all'], { encoding: 'utf8' });

const failures = [];
let checks = 0;
function check(name, ok, detail) {
    checks++;
    if (!ok) {
        failures.push(name);
        console.log('FAIL ' + name + (detail === undefined ? '' : ': ' + JSON.stringify(detail)));
    }
}

const removeAll = `
    delete window.Notification;
    delete Navigator.prototype.geolocation;
    delete window.speechSynthesis;
    delete window.SpeechSynthesisUtterance;
    delete Navigator.prototype.mediaDevices;
`;

const probe = async () => {
    const out = { errors: [] };
    const wait = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

    out.notificationType = typeof Notification;
    out.permission = Notification.permission;
    out.requested = await Notification.requestPermission();
    let callbackAnswer = null;
    Notification.requestPermission((answer) => { callbackAnswer = answer; });
    const notification = new Notification('hi', { body: 'there', data: 7 });
    let errors = 0;
    notification.onerror = () => errors++;
    notification.addEventListener('error', () => errors++);
    out.notificationFields = [notification.title, notification.body, notification.data];

    let geoError = null;
    navigator.geolocation.getCurrentPosition(() => { geoError = 'success'; }, (error) => { geoError = error; });
    out.watchId = navigator.geolocation.watchPosition(() => { }, () => { });
    navigator.geolocation.clearWatch(out.watchId);
    navigator.geolocation.getCurrentPosition(() => { });
    out.geoInNavigator = 'geolocation' in navigator;

    out.voices = speechSynthesis.getVoices().length;
    const utterance = new SpeechSynthesisUtterance('hello');
    let speechError = null;
    utterance.onerror = (event) => { speechError = event.error; };
    speechSynthesis.speak(utterance);
    speechSynthesis.cancel();

    out.devices = (await navigator.mediaDevices.enumerateDevices()).length;
    try {
        await navigator.mediaDevices.getUserMedia({ video: true });
        out.userMedia = 'resolved';
    } catch (e) {
        out.userMedia = e.name;
    }

    await wait(50);
    out.callbackAnswer = callbackAnswer;
    out.notificationErrors = errors;
    out.geoCode = geoError && geoError.code;
    out.speechError = speechError;
    return out;
};

// Pages come from an https address so they're a secure context, as the APIs need.
async function open(page, html) {
    await page.route('https://compat.test/**', (route) => route.fulfill({ contentType: 'text/html', body: html }));
    await page.goto('https://compat.test/');
}

const browser = await webkit.launch();
try {
    const page = await browser.newPage();
    const pageErrors = [];
    page.on('pageerror', (e) => pageErrors.push(String(e)));
    await page.addInitScript(removeAll);
    await page.addInitScript(script);
    await open(page, '<!doctype html><title>compat</title>');
    const out = await page.evaluate(probe);
    check('Notification is a function', out.notificationType === 'function', out.notificationType);
    check('permission is denied', out.permission === 'denied', out.permission);
    check('requestPermission resolves denied', out.requested === 'denied', out.requested);
    check('requestPermission calls back denied', out.callbackAnswer === 'denied', out.callbackAnswer);
    check('a notification keeps its fields', JSON.stringify(out.notificationFields) === '["hi","there",7]', out.notificationFields);
    check('a notification fires error to onerror and listeners', out.notificationErrors === 2, out.notificationErrors);
    check('geolocation is in navigator', out.geoInNavigator === true);
    check('getCurrentPosition is denied', out.geoCode === 1, out.geoCode);
    check('watchPosition gives an id', typeof out.watchId === 'number' && out.watchId > 0, out.watchId);
    check('no voices', out.voices === 0, out.voices);
    check('speaking fires synthesis-unavailable', out.speechError === 'synthesis-unavailable', out.speechError);
    check('no media devices', out.devices === 0, out.devices);
    check('getUserMedia is NotFoundError', out.userMedia === 'NotFoundError', out.userMedia);
    check('no page errors with shims', pageErrors.length === 0, pageErrors);

    // A frame gets them too, since the script goes in every frame.
    await page.unrouteAll();
    await open(page, '<!doctype html><iframe srcdoc="<p>x"></iframe>');
    await page.waitForTimeout(100);
    const frame = page.frames()[1];
    check('a frame has the Notification stand-in', frame && await frame.evaluate(() => Notification.permission) === 'denied');

    // With the real APIs there, nothing is replaced.
    const real = await browser.newPage();
    await real.addInitScript(script);
    await open(real, '<!doctype html><title>real</title>');
    const kept = await real.evaluate(() => ({
        notification: Function.prototype.toString.call(Notification).includes('[native code]'),
        geolocation: Object.prototype.toString.call(navigator.geolocation),
        speech: Object.prototype.toString.call(speechSynthesis),
        devices: Object.prototype.toString.call(navigator.mediaDevices),
    }));
    check('the real Notification stays', kept.notification === true);
    check('the real geolocation stays', kept.geolocation === '[object Geolocation]', kept.geolocation);
    check('the real speechSynthesis stays', kept.speech === '[object SpeechSynthesis]', kept.speech);
    check('the real mediaDevices stays', kept.devices === '[object MediaDevices]', kept.devices);

    // A page that checks before it calls sees what it saw before when the switch is off.
    const off = await browser.newPage();
    await off.addInitScript(removeAll);
    await open(off, '<!doctype html><title>off</title>');
    const missing = await off.evaluate(() => [typeof Notification, typeof navigator.geolocation, typeof speechSynthesis, typeof navigator.mediaDevices]);
    check('without the script the names stay missing', JSON.stringify(missing) === '["undefined","undefined","undefined","undefined"]', missing);
} finally {
    await browser.close();
}

console.log(checks + ' checks, ' + failures.length + ' failed');
process.exit(failures.length ? 1 : 0);
