var hot = 20;

function compile(pattern) {
    var names = [];
    var src = pattern.split("/").map(function (seg, i) {
        if (seg === "")
            return "";
        var m = /^:(\w+)(\(([^)]+)\))?([?*+])?$/.exec(seg);
        if (m) {
            names.push(m[1]);
            var body = m[3] || "[^/]+";
            var q = m[4];
            if (q === "?")
                return "(?:/(?<" + m[1] + ">" + body + "))?";
            if (q === "*")
                return "(?:/(?<" + m[1] + ">" + body + "(?:/" + body + ")*))?";
            if (q === "+")
                return "/(?<" + m[1] + ">" + body + "(?:/" + body + ")*)";
            return "/(?<" + m[1] + ">" + body + ")";
        }
        if (seg === "*") {
            names.push("splat");
            return "/(?<splat>.*)";
        }
        return "/" + seg.replace(/[.+^${}()|[\]\\]/g, "\\$&");
    }).join("");
    return { re: new RegExp("^" + (src || "/") + "/?$", "i"), names: names, pattern: pattern };
}

function match(routes, path) {
    var q = path.indexOf("?");
    var search = q >= 0 ? path.slice(q + 1) : "";
    var p = q >= 0 ? path.slice(0, q) : path;
    for (var i = 0; i < routes.length; i++) {
        var m = routes[i].re.exec(p);
        if (m) {
            var params = {};
            routes[i].names.forEach(function (n) {
                if (m.groups[n] !== undefined)
                    params[n] = decodeURIComponent(m.groups[n]);
            });
            return { route: routes[i].pattern, params: params, search: search };
        }
    }
    return null;
}

function test() {
    var routes = ["/", "/login", "/user/:id(\\d+)", "/user/:name", "/user/:id(\\d+)/videos/:vid?", "/search/:terms*", "/dir/:path+", "/static/*", "/file.:ext(js|css)", "/a+b/c"].map(compile);
    var paths = ["/", "/login", "/login/", "/LOGIN", "/user/42", "/user/bob", "/user/42/videos", "/user/42/videos/7", "/user/4x2", "/search", "/search/a/b/c", "/dir", "/dir/x/y",
        "/static/css/main.css", "/file.js", "/file.png", "/a+b/c", "/user/caf%C3%A9?x=1&y=2", "/nope", "/user/42/videos/7/extra"];
    var out = paths.map(function (p) {
        var m = match(routes, p);
        return m ? m.route + " " + JSON.stringify(m.params) + (m.search ? "?" + m.search : "") : "none";
    });
    var h = 0;
    for (var i = 0; i < 200; i++) {
        var m = match(routes, "/user/" + i + (i % 3 ? "/videos/" + i : ""));
        h = (Math.imul(h, 31) + m.route.length + (m.params.vid ? +m.params.vid : 0)) | 0;
    }
    return [out.join(" | "), h, routes[2].re.source];
}
