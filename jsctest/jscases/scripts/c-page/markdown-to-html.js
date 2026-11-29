var hot = 20;

function esc(s) {
    return s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
}

function inline(s) {
    s = esc(s);
    var codes = [];
    s = s.replace(/`([^`]+)`/g, function (_, c) { codes.push(c); return "\u0000" + (codes.length - 1) + "\u0000"; });
    s = s.replace(/!\[([^\]]*)\]\(([^)\s]+)\)/g, "<img alt=\"$1\" src=\"$2\">");
    s = s.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, "<a href=\"$2\">$1</a>");
    s = s.replace(/\*\*([^*]+)\*\*/g, "<strong>$1</strong>");
    s = s.replace(/(^|[^*])\*([^*\s][^*]*)\*/g, "$1<em>$2</em>");
    s = s.replace(/~~([^~]+)~~/g, "<del>$1</del>");
    return s.replace(/\u0000(\d+)\u0000/g, function (_, i) { return "<code>" + codes[+i] + "</code>"; });
}

function convert(md) {
    var lines = md.split("\n");
    var out = [];
    var i = 0;
    while (i < lines.length) {
        var line = lines[i];
        var m;
        if (/^\s*$/.test(line)) {
            i++;
        } else if ((m = /^(#{1,6})\s+(.*?)\s*#*$/.exec(line))) {
            out.push("<h" + m[1].length + ">" + inline(m[2]) + "</h" + m[1].length + ">");
            i++;
        } else if (/^```/.test(line)) {
            var lang = line.slice(3).trim();
            var buf = [];
            i++;
            while (i < lines.length && !/^```/.test(lines[i]))
                buf.push(esc(lines[i++]));
            i++;
            out.push("<pre><code" + (lang ? " class=\"lang-" + lang + "\"" : "") + ">" + buf.join("\n") + "</code></pre>");
        } else if (/^>\s?/.test(line)) {
            var q = [];
            while (i < lines.length && /^>\s?/.test(lines[i]))
                q.push(lines[i++].replace(/^>\s?/, ""));
            out.push("<blockquote>" + convert(q.join("\n")) + "</blockquote>");
        } else if (/^(\s*)([-*+]|\d+\.)\s+/.test(line)) {
            var ordered = /^\s*\d+\./.test(line);
            var items = [];
            while (i < lines.length && /^(\s*)([-*+]|\d+\.)\s+/.test(lines[i])) {
                var mm = /^(\s*)([-*+]|\d+\.)\s+(.*)$/.exec(lines[i]);
                var indent = mm[1].length;
                if (indent >= 2 && items.length)
                    items[items.length - 1].sub.push(mm[3]);
                else
                    items.push({ text: mm[3], sub: [] });
                i++;
            }
            var tag = ordered ? "ol" : "ul";
            out.push("<" + tag + ">" + items.map(function (it) {
                return "<li>" + inline(it.text) + (it.sub.length ? "<ul>" + it.sub.map(function (s) { return "<li>" + inline(s) + "</li>"; }).join("") + "</ul>" : "") + "</li>";
            }).join("") + "</" + tag + ">");
        } else if (/^(-{3,}|\*{3,})\s*$/.test(line)) {
            out.push("<hr>");
            i++;
        } else {
            var para = [];
            while (i < lines.length && !/^\s*$/.test(lines[i]) && !/^(#{1,6}\s|```|>|[-*+]\s|\d+\.\s)/.test(lines[i]))
                para.push(lines[i++]);
            if (!para.length) {
                para.push(lines[i++]);
            }
            out.push("<p>" + para.map(inline).join("<br>") + "</p>");
        }
    }
    return out.join("\n");
}

function test() {
    var md = [
        "# Title with `code` & <tags>", "", "Some *emphasis*, **strong**, ~~gone~~ and a [link](http://x.y/z?a=1&b=2).", "second line", "",
        "- one", "- two **bold**", "  - nested", "- three", "", "1. first", "2. second", "", "> quoted *text*", "> more", "",
        "```js", "var a = 1 < 2;", "```", "", "---", "![alt](img.png) trailing", "### Deep ###", "*star* at start and 2 * 3 * 4"
    ].join("\n");
    var html = convert(md);
    var r = [html];
    var big = [];
    for (var i = 0; i < 40; i++)
        big.push("## Section " + i + "\n\nText *" + i + "* with `c" + i + "` and [l](u" + i + ").\n\n- a" + i + "\n- b\n");
    var bigHtml = convert(big.join("\n"));
    var h = 0;
    for (i = 0; i < bigHtml.length; i++)
        h = Math.imul(h ^ bigHtml.charCodeAt(i), 16777619);
    r.push(bigHtml.length, h >>> 0, (bigHtml.match(/<h2>/g) || []).length, (bigHtml.match(/<li>/g) || []).length);
    return r;
}
