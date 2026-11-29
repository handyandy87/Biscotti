var hot = 25;

var ESC = { "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;", "'": "&#39;" };
function esc(s) {
    return String(s).replace(/[&<>"']/g, function (c) { return ESC[c]; });
}

function parse(tpl) {
    var re = /\{\{\{\s*([^}]+?)\s*\}\}\}|\{\{\s*([#\/!]?)\s*([^}]*?)\s*\}\}/g;
    var root = { type: "root", kids: [] };
    var stack = [{ node: root, target: root.kids }];
    var last = 0;
    var m;
    while ((m = re.exec(tpl))) {
        var top = stack[stack.length - 1];
        if (m.index > last)
            top.target.push({ type: "text", value: tpl.slice(last, m.index) });
        last = re.lastIndex;
        if (m[1] !== undefined)
            top.target.push({ type: "raw", path: m[1] });
        else if (m[2] === "#") {
            var parts = m[3].split(/\s+/);
            var node = { type: parts[0], path: parts[1], kids: [], elseKids: null };
            top.target.push(node);
            stack.push({ node: node, target: node.kids });
        } else if (m[2] === "/") {
            var closed = stack.pop().node;
            if (closed.type !== m[3])
                throw new Error("mismatch " + closed.type + " vs " + m[3]);
        } else if (m[2] === "!") {
            continue;
        } else if (m[3] === "else") {
            top.node.elseKids = [];
            top.target = top.node.elseKids;
        } else {
            var f = m[3].split("|");
            top.target.push({ type: "var", path: f[0].trim(), filters: f.slice(1).map(function (x) { return x.trim(); }) });
        }
    }
    if (last < tpl.length)
        stack[stack.length - 1].target.push({ type: "text", value: tpl.slice(last) });
    if (stack.length !== 1)
        throw new Error("unclosed " + stack[stack.length - 1].node.type);
    return root;
}

var FILTERS = {
    upper: function (s) { return String(s).toUpperCase(); },
    trim: function (s) { return String(s).trim(); },
    len: function (s) { return s.length; },
    pad: function (s) { return ("00000" + s).slice(-5); },
    json: function (s) { return JSON.stringify(s); }
};

function lookup(ctx, path) {
    if (path === ".")
        return ctx[ctx.length - 1];
    var parts = path.split(".");
    for (var c = ctx.length - 1; c >= 0; c--) {
        var v = ctx[c];
        if (v !== null && typeof v === "object" && parts[0] in v) {
            for (var i = 0; i < parts.length && v !== undefined && v !== null; i++)
                v = v[parts[i]];
            return v;
        }
    }
    return undefined;
}

function render(node, ctx) {
    var out = "";
    var kids = node.kids;
    for (var i = 0; i < kids.length; i++) {
        var k = kids[i];
        switch (k.type) {
        case "text": out += k.value; break;
        case "var": {
            var v = lookup(ctx, k.path);
            for (var f = 0; f < k.filters.length; f++)
                v = FILTERS[k.filters[f]](v);
            out += v === undefined || v === null ? "" : esc(v);
            break;
        }
        case "raw": {
            var rv = lookup(ctx, k.path);
            out += rv === undefined ? "" : rv;
            break;
        }
        case "if": {
            var cond = lookup(ctx, k.path);
            if (Array.isArray(cond) ? cond.length : cond)
                out += render(k, ctx);
            else if (k.elseKids)
                out += render({ kids: k.elseKids }, ctx);
            break;
        }
        case "each": {
            var list = lookup(ctx, k.path) || [];
            for (var j = 0; j < list.length; j++) {
                var item = list[j];
                var scope = typeof item === "object" && item !== null ? Object.assign({ "@index": j }, item) : item;
                out += render(k, ctx.concat([scope]));
            }
            break;
        }
        }
    }
    return out;
}

function test() {
    var tpl = "<h1>{{ title | upper }}</h1>{{! comment }}\n{{#if user}}<p>Hi {{user.name}} ({{user.tags | len}})</p>{{else}}<p>anon</p>{{/if}}\n" +
        "<ul>{{#each items}}<li class=\"{{cls}}\">{{ @index }}:{{label}}{{#if sub}} [{{#each sub}}{{.}},{{/each}}]{{/if}}</li>{{/each}}</ul>{{{ rawHtml }}}|{{missing}}|{{num | pad}}|{{ obj | json }}";
    var tree = parse(tpl);
    var data = {
        title: "  my <title> ",
        user: { name: "A&B \"q\"", tags: ["x", "y", "z"] },
        items: [{ label: "one", cls: "a'b" }, { label: "<two>", cls: "c", sub: [1, 2, 3] }, { label: "three", cls: "", sub: [] }],
        rawHtml: "<b>raw</b>",
        num: 42,
        obj: { k: [1, "2"] }
    };
    var r = [render(tree, [data])];
    r.push(render(tree, [Object.assign({}, data, { user: null, items: [] })]));
    var errs = [];
    ["{{#if a}}x", "{{#if a}}x{{/each}}"].forEach(function (bad) {
        try { parse(bad); errs.push("ok"); } catch (e) { errs.push(e.message); }
    });
    r.push(errs.join("|"));
    var many = "";
    for (var i = 0; i < 12; i++)
        many += "{{#each rows}}<td>{{a}}-{{b | pad}}</td>{{/each}}";
    var rows = [];
    for (i = 0; i < 20; i++)
        rows.push({ a: "r" + i, b: i * 7 });
    var big = render(parse(many), [{ rows: rows }]);
    var h = 0;
    for (i = 0; i < big.length; i++)
        h = Math.imul(h ^ big.charCodeAt(i), 16777619);
    r.push(big.length, h >>> 0);
    return r;
}
