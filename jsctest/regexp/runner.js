// Runs regexp cases and returns the results as text, one line per pattern and per subject.
// jsctest runs it on the console and mac-driver.js runs it under macOS's jsc, so both print the
// same lines for the same engine behavior.
//
// The input is JSON lines: {"k": set, "p": pattern, "f": flags, "s": [subject, ...]}. A subject
// is a string, [string, start offset], or {"pre": "", "x": "ab", "n": 3, "post": "", "o": 0}
// for pre + x repeated n times + post. The output is:
//   P <index> <set> <flags or -> <first 60 characters of the pattern, escaped>
//   <index>.<subject index> <result>
//   <index> E                       (the pattern doesn't compile)
// A result is - for no match, X when exec threw, or matches joined by ;. A match is start-end
// followed by /start-end for each capture group, u for one that didn't take part. A pattern with
// g or y gets up to 16 matches per subject, any other gets the first match from the start offset.
// No subject text is ever in the output.
function runRegexps(text) {
    var out = [];
    var lines = text.split("\n");
    var index = 0;
    for (var l = 0; l < lines.length; l++) {
        if (!lines[l])
            continue;
        var rec = JSON.parse(lines[l]);
        var flags = rec.f || "";
        var head = "P " + index + " " + rec.k + " " + (flags || "-") + " " + JSON.stringify(rec.p.slice(0, 60)).slice(1, -1);
        out.push(head);
        var iterate = flags.indexOf("g") >= 0 || flags.indexOf("y") >= 0;
        var run = flags;
        if (run.indexOf("d") < 0)
            run += "d";
        if (!iterate)
            run += "g";
        var re;
        try {
            re = new RegExp(rec.p, run);
        } catch (e) {
            out.push(index + " E");
            index++;
            continue;
        }
        for (var i = 0; i < rec.s.length; i++) {
            var s = rec.s[i], start = 0;
            if (typeof s !== "string") {
                if (Array.isArray(s)) {
                    start = s[1];
                    s = s[0];
                } else {
                    start = s.o || 0;
                    var mid = "";
                    for (var n = 0; n < s.n; n++)
                        mid += s.x;
                    s = (s.pre || "") + mid + (s.post || "");
                }
            }
            out.push(index + "." + i + " " + exec(re, s, start, iterate ? 16 : 1));
        }
        index++;
    }
    return out.join("\n");
}

function exec(re, s, start, limit) {
    var matches = [];
    re.lastIndex = start;
    try {
        for (var n = 0; n < limit; n++) {
            var m = re.exec(s);
            if (!m)
                break;
            var parts = [];
            for (var c = 0; c < m.indices.length; c++)
                parts.push(m.indices[c] ? m.indices[c][0] + "-" + m.indices[c][1] : "u");
            matches.push(parts.join("/"));
            if (m[0].length == 0)
                re.lastIndex = m.index + 1;
        }
    } catch (e) {
        return "X";
    }
    return matches.length ? matches.join(";") : "-";
}
