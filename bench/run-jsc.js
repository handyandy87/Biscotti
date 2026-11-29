// The same run the console app does, for the jsc shell on the Mac:
//   jsc bench/run-jsc.js -- <scale> [file.js | file.json]...
// Runs suite.js at the given scale, then loads each .js file in order and parses each .json
// file, timing every one. Webpack chunks loaded without their runtime only register their
// modules, so a bundle's chunks can be timed with no DOM around.

var now = function () { return preciseTime() * 1000; };
var self = this;
var window = this;

var scale = Number(arguments[0] || 1);
load("bench/suite.js");

var total = 0;
var results = runSuite(scale);
for (var i = 0; i < results.length; i++)
    total += results[i].ms;
print("suite total " + total.toFixed(1) + " ms");

var loadTotal = 0;
for (var j = 1; j < arguments.length; j++) {
    var path = arguments[j];
    var t0 = now();
    if (/\.json$/.test(path))
        JSON.parse(readFile(path));
    else
        load(path);
    var ms = now() - t0;
    loadTotal += ms;
    print("load " + path.split("/").pop() + " " + ms.toFixed(1) + " ms");
}
if (arguments.length > 1)
    print("load total " + loadTotal.toFixed(1) + " ms");
