// Runs one JS case script and records the value it gives. jsctest calls runJSCasesSource once per
// script on the console, and mac-driver.js does the same under macOS's jsc, so both record the
// same text for the same engine behavior.
//
// A script declares test(), which returns the value (or a promise of it), and may declare hot, how
// many more times test() gets called after the first (2,000 when it doesn't say). Every call's
// value has to equal the first one's. The record, in jsCasesRecord once the script is done:
//   <name> <first value>
//   <name> <first value> !hot <call> <value of that call>   (the first call that differed)
//   <name> threw <constructor name>                          (test() threw on its first call)
// Values are shown by show() below, and one longer than 160 characters is recorded as
// #<length>:<FNV-1a hash>. jsCasesFull is the record with the values in full and anything but
// printable ASCII as \uXXXX, for the log when a record doesn't match. jsCasesMs is how long the
// script took, which never goes in the record.

var jsCasesRecord = "";
var jsCasesFull = "";
var jsCasesMs = 0;

var jsCasesNow = typeof now === "function" ? now : function () { return preciseTime() * 1000; };

function jsCasesShow(v, depth) {
    if (depth > 8)
        return "...";
    switch (typeof v) {
    case "number":
        return Object.is(v, -0) ? "-0" : String(v);
    case "bigint":
        return String(v) + "n";
    case "string":
        return JSON.stringify(v);
    case "symbol":
        return "Symbol(" + (v.description === undefined ? "" : v.description) + ")";
    case "function":
        return "function " + v.name;
    case "object":
        if (v === null)
            return "null";
        if (Array.isArray(v)) {
            var items = [];
            for (var i = 0; i < v.length; i++)
                items.push(i in v ? jsCasesShow(v[i], depth + 1) : "_");
            return "[" + items.join(",") + "]";
        }
        var keys = Object.keys(v);
        var fields = [];
        for (var k = 0; k < keys.length; k++)
            fields.push(keys[k] + ":" + jsCasesShow(v[keys[k]], depth + 1));
        return "{" + fields.join(",") + "}";
    default:
        return String(v);
    }
}

function jsCasesHash(text) {
    var h = 0x811c9dc5;
    for (var i = 0; i < text.length; i++) {
        h ^= text.charCodeAt(i);
        h = Math.imul(h, 0x01000193) >>> 0;
    }
    return ("0000000" + h.toString(16)).slice(-8);
}

function jsCasesAscii(text) {
    return text.replace(/[^\x20-\x7e]/g, function (c) { return "\\u" + ("000" + c.charCodeAt(0).toString(16)).slice(-4); });
}

function jsCasesShort(text) {
    return text.length > 160 ? "#" + text.length + ":" + jsCasesHash(text) : text;
}

function jsCasesErrorName(e) {
    return e && e.constructor && typeof e.constructor.name === "string" ? e.constructor.name : typeof e;
}

// Returns undefined when the script finished, or a promise that settles when its async test does.
function runJSCasesSource(name, source) {
    jsCasesRecord = "";
    jsCasesFull = "";
    var start = jsCasesNow();
    var finish = function (text, hotCall, hotText) {
        jsCasesRecord = name + " " + jsCasesShort(text);
        jsCasesFull = name + " " + jsCasesAscii(text);
        if (hotCall) {
            jsCasesRecord += " !hot " + hotCall + " " + jsCasesShort(hotText);
            jsCasesFull += " !hot " + hotCall + " " + jsCasesAscii(hotText);
        }
        jsCasesMs = jsCasesNow() - start;
    };
    var parts;
    try {
        parts = (0, eval)("(function () {\n" + source + "\n;return [typeof test === \"function\" ? test : null, typeof hot === \"number\" ? hot : 2000];\n})")();
    } catch (e) {
        finish("threw " + jsCasesErrorName(e) + " at load");
        return;
    }
    var test = parts[0], hot = parts[1];
    if (!test) {
        finish("no test()");
        return;
    }
    var first;
    try {
        first = test();
    } catch (e) {
        finish("threw " + jsCasesErrorName(e));
        return;
    }
    if (first && typeof first.then === "function") {
        return (async function () {
            var want;
            try {
                want = jsCasesShow(await first, 0);
            } catch (e) {
                finish("threw " + jsCasesErrorName(e));
                return;
            }
            for (var i = 1; i <= hot; i++) {
                var got;
                try {
                    got = jsCasesShow(await test(), 0);
                } catch (e) {
                    got = "threw " + jsCasesErrorName(e);
                }
                if (got !== want) {
                    finish(want, i, got);
                    return;
                }
            }
            finish(want);
        })();
    }
    var want = jsCasesShow(first, 0);
    for (var i = 1; i <= hot; i++) {
        var got;
        try {
            got = jsCasesShow(test(), 0);
        } catch (e) {
            got = "threw " + jsCasesErrorName(e);
        }
        if (got !== want) {
            finish(want, i, got);
            return;
        }
    }
    finish(want);
}
