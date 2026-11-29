// The template's page: what the feature probe found, window.wiiu, where the app's files go and the
// log. Plain ES2017, so it runs on the engine's oldest path too. The app's console lines reach
// log.txt and the system log.
(function () {
    'use strict';

    var params = new URLSearchParams(location.search);
    var lines = 0;

    function log(text) {
        console.log('webapp: ' + text);
        var item = document.createElement('li');
        item.textContent = text;
        document.getElementById('lines').appendChild(item);
        lines++;
    }

    // The app puts its version and its folders in the start page's address.
    function showStorage() {
        var rows = [
            ['App folder', params.get('folder')],
            ['Engine data', params.get('data')],
            ['Disk cache', params.get('cache')]
        ];
        var list = document.getElementById('storage');
        rows.forEach(function (row) {
            var name = document.createElement('dt');
            name.textContent = row[0];
            var value = document.createElement('dd');
            value.textContent = row[1] || 'not given';
            list.appendChild(name);
            list.appendChild(value);
        });
        if (params.has('version'))
            document.getElementById('version').textContent = 'version ' + params.get('version');
    }

    function showBridge() {
        var wiiu = window.wiiu;
        var exit = document.getElementById('exit');
        if (!wiiu) {
            log('no window.wiiu on this page');
            return;
        }
        var parts = ['version ' + (wiiu.version ? String(wiiu.version) : 'unknown')];
        if (typeof wiiu.has === 'function') {
            ['gamepad', 'keyboard', 'storage', 'video'].forEach(function (name) {
                parts.push(name + (wiiu.has(name) ? ' yes' : ' no'));
            });
        }
        document.getElementById('bridge').textContent = parts.join(', ');
        log('window.wiiu ' + parts.join(', '));
        if (typeof wiiu.exit === 'function') {
            exit.disabled = false;
            exit.addEventListener('click', function () {
                log('leaving for the Wii U Menu');
                wiiu.exit();
            });
        }
    }

    // features.html runs in the hidden frame and leaves its report on its window when it's done.
    function watchProbe() {
        var frame = document.getElementById('probe');
        var started = Date.now();
        var timer = setInterval(function () {
            var report = null;
            try {
                report = frame.contentWindow && frame.contentWindow.biscottiFeatures;
            } catch (e) {
                report = null;
            }
            var text;
            if (report) {
                var counts = {};
                report.rows.forEach(function (row) {
                    counts[row.status] = (counts[row.status] || 0) + 1;
                });
                text = report.rows.length + ' rows: ' + ['have', 'partial', 'missing', 'broken'].map(function (status) {
                    return (counts[status] || 0) + ' ' + status;
                }).join(', ') + '. WebKit ' + report.webkit + ', ' + report.byteOrder + ' endian.';
            } else if (Date.now() - started > 20000) {
                text = "The probe didn't finish. The whole table shows how far it got.";
            } else {
                return;
            }
            clearInterval(timer);
            document.getElementById('features').textContent = text;
            log('features: ' + text);
        }, 250);
    }

    document.getElementById('log').addEventListener('click', function () {
        log('a line from the page, number ' + (lines + 1));
    });

    showStorage();
    showBridge();
    watchProbe();
    log('page up');
}());
