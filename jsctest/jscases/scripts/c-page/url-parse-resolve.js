var hot = 20;

var URL_RE = /^(?:([a-zA-Z][a-zA-Z0-9+.-]*):)?(?:\/\/(?:([^\/?#@]*)@)?(\[[^\]]*\]|[^\/?#:]*)(?::(\d*))?)?([^?#]*)(?:\?([^#]*))?(?:#(.*))?$/;
var DEFAULT_PORTS = { http: "80", https: "443", ws: "80", wss: "443", ftp: "21" };

function parse(u) {
    var m = URL_RE.exec(u);
    if (!m)
        return null;
    var o = {
        scheme: m[1] !== undefined ? m[1].toLowerCase() : null,
        userinfo: m[2] !== undefined ? m[2] : null,
        host: m[3] !== undefined ? m[3].toLowerCase() : null,
        port: m[4] !== undefined && m[4] !== "" ? m[4] : null,
        path: m[5],
        query: m[6] !== undefined ? m[6] : null,
        fragment: m[7] !== undefined ? m[7] : null
    };
    if (o.port !== null && DEFAULT_PORTS[o.scheme] === o.port)
        o.port = null;
    return o;
}

function removeDots(path) {
    var out = [];
    var segs = path.split("/");
    for (var i = 0; i < segs.length; i++) {
        var s = segs[i];
        if (s === ".") {
            if (i === segs.length - 1)
                out.push("");
        } else if (s === "..") {
            if (out.length > 1 || (out.length === 1 && out[0] !== ""))
                out.pop();
            if (i === segs.length - 1)
                out.push("");
        } else
            out.push(s);
    }
    var res = out.join("/");
    return path.charAt(0) === "/" && res.charAt(0) !== "/" ? "/" + res : res;
}

function format(o) {
    var s = "";
    if (o.scheme !== null)
        s += o.scheme + ":";
    if (o.host !== null)
        s += "//" + (o.userinfo !== null ? o.userinfo + "@" : "") + o.host + (o.port !== null ? ":" + o.port : "");
    s += o.path;
    if (o.query !== null)
        s += "?" + o.query;
    if (o.fragment !== null)
        s += "#" + o.fragment;
    return s;
}

function resolve(base, ref) {
    var b = parse(base), r = parse(ref);
    var t = { scheme: null, userinfo: null, host: null, port: null, path: "", query: null, fragment: r.fragment };
    if (r.scheme !== null) {
        t.scheme = r.scheme; t.userinfo = r.userinfo; t.host = r.host; t.port = r.port;
        t.path = removeDots(r.path); t.query = r.query;
    } else {
        if (r.host !== null) {
            t.userinfo = r.userinfo; t.host = r.host; t.port = r.port;
            t.path = removeDots(r.path); t.query = r.query;
        } else {
            if (r.path === "") {
                t.path = b.path;
                t.query = r.query !== null ? r.query : b.query;
            } else {
                if (r.path.charAt(0) === "/")
                    t.path = removeDots(r.path);
                else {
                    var merged = b.host !== null && b.path === "" ? "/" + r.path : b.path.slice(0, b.path.lastIndexOf("/") + 1) + r.path;
                    t.path = removeDots(merged);
                }
                t.query = r.query;
            }
            t.userinfo = b.userinfo; t.host = b.host; t.port = b.port;
        }
        t.scheme = b.scheme;
    }
    return format(t);
}

function test() {
    var base = "http://a/b/c/d;p?q";
    var refs = ["g:h", "g", "./g", "g/", "/g", "//g", "?y", "g?y", "#s", "g#s", "g?y#s", ";x", "g;x", "", ".", "./", "..", "../", "../g", "../..", "../../", "../../g",
        "../../../g", "/./g", "/../g", "g.", ".g", "g..", "..g", "./../g", "./g/.", "g/./h", "g/../h", "g;x=1/./y", "g;x=1/../y"];
    var out = refs.map(function (r) { return resolve(base, r); });
    var urls = ["HTTPS://User:" + "pw@Example.COM:443/a/b?x=1&y=2#frag", "http://host:8080", "//cdn.x.com/lib.js", "mailto:someone@example.com", "/rel/path?q#h", "http://[::1]:3000/p",
        "file:///etc/hosts", "ws://h:80/s", "x"];
    var parsed = urls.map(function (u) {
        var p = parse(u);
        return [p.scheme, p.host, p.port, p.path, p.query, p.fragment].join("|");
    });
    var h = 0;
    for (var i = 0; i < 300; i++) {
        var seg = ["a", "..", ".", "bb", "c"];
        var path = "/" + seg[i % 5] + "/" + seg[(i * 3) % 5] + "/" + seg[(i * 7) % 5] + "/" + seg[(i >> 2) % 5];
        var n = removeDots(path);
        for (var k = 0; k < n.length; k++)
            h = Math.imul(h ^ n.charCodeAt(k), 16777619);
    }
    return [out.join(" "), parsed.join(" ; "), urls.map(function (u) { return format(parse(u)) === u; }).join(","), h >>> 0];
}
