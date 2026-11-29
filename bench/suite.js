// Small JS benchmarks for the engine on the console. Each test does a fixed amount of work and
// returns a checksum, so a run on the Wii U can be checked against a run on the Mac: a
// different checksum means the engine computed something wrong, not just slowly.
//
// The host provides now() (milliseconds, fractional) and print(string). run(scale) runs every
// test once, scale times its base size, and returns the results.

(function (global) {
    "use strict";

    function hashString(h, s) {
        for (let i = 0; i < s.length; i++)
            h = (Math.imul(h, 31) + s.charCodeAt(i)) | 0;
        return h;
    }

    // Allocation and property access, like building and reading a component tree's nodes.
    function objects(n) {
        let sum = 0;
        for (let i = 0; i < n; i++) {
            const node = { id: i, type: "div", props: { key: "k" + (i & 255), index: i }, child: null, sibling: null };
            node.child = { id: i + 1, parent: node, flags: i & 7 };
            sum = (sum + node.props.index + node.child.flags + node.id) | 0;
        }
        return sum;
    }

    // Plain calls and closures.
    function closures(n) {
        const makeAdder = k => x => (x + k) | 0;
        const adders = [];
        for (let i = 0; i < 16; i++)
            adders.push(makeAdder(i));
        let acc = 0;
        for (let i = 0; i < n; i++)
            acc = adders[i & 15](acc);
        return acc;
    }

    // Concatenation, templates, split and join.
    function strings(n) {
        let h = 0;
        for (let i = 0; i < n; i++) {
            const s = `item-${i}:` + (i % 7 ? "live" : "offline") + "|" + String(i * 3);
            const parts = s.split(/[-:|]/);
            h = hashString(h, parts.join("/").toUpperCase());
        }
        return h;
    }

    // A GQL-sized answer through stringify and parse.
    function json(n) {
        const edges = [];
        for (let i = 0; i < 40; i++) {
            edges.push({ node: { id: String(100000 + i), login: "user" + i, displayName: "User " + i,
                                 stream: { viewersCount: i * 137, title: "Stream title number " + i,
                                           game: { name: "Game " + (i % 9), boxArtURL: "https://example.invalid/" + i + ".jpg" } } } });
        }
        const doc = { data: { shelves: { edges: edges } } };
        let h = 0;
        for (let i = 0; i < n; i++) {
            const text = JSON.stringify(doc);
            const back = JSON.parse(text);
            h = hashString(h, back.data.shelves.edges[i % 40].node.stream.title) ^ text.length;
        }
        return h;
    }

    // map, filter, reduce and sort.
    function arrays(n) {
        let h = 0;
        for (let r = 0; r < n; r++) {
            const a = [];
            for (let i = 0; i < 200; i++)
                a.push({ v: (i * 7919 + r) % 1000, name: "n" + i });
            const out = a.filter(x => x.v & 1).map(x => x.v * 2).sort((x, y) => x - y);
            h = (h + out.reduce((s, x) => (s + x) | 0, 0) + out.length) | 0;
        }
        return h;
    }

    // Build two trees of virtual nodes and diff them, roughly what a UI library does per update.
    function vdom(n) {
        function build(depth, width, seed) {
            const children = [];
            if (depth > 0) {
                for (let i = 0; i < width; i++)
                    children.push(build(depth - 1, width, seed + i));
            }
            return { tag: depth & 1 ? "div" : "span", key: seed, text: depth ? null : "t" + (seed % 5), children: children };
        }
        function diff(a, b, patches) {
            if (a.tag !== b.tag || a.text !== b.text)
                patches.push(b.key);
            const len = Math.min(a.children.length, b.children.length);
            for (let i = 0; i < len; i++)
                diff(a.children[i], b.children[i], patches);
            return patches;
        }
        let h = 0;
        for (let i = 0; i < n; i++) {
            const before = build(4, 4, i);
            const after = build(4, 4, i + 1);
            h = (h + diff(before, after, []).length) | 0;
        }
        return h;
    }

    // The regular expression interpreter, since there's no JIT for it either.
    function regexp(n) {
        const re = /(\w+)@(\w+)\.(com|tv|net)/g;
        const text = "mail ann@twitch.tv, bob@example.com and cat@stream.net then dee@host.com ".repeat(4);
        let h = 0;
        for (let i = 0; i < n; i++) {
            let m;
            re.lastIndex = 0;
            while ((m = re.exec(text)))
                h = hashString(h, m[2]);
            h = hashString(h, text.replace(/\s+/g, "_").slice(i & 31, (i & 31) + 8));
        }
        return h;
    }

    // Classes, inheritance and calls that go to more than one method.
    function classes(n) {
        class Shape { constructor(s) { this.s = s; } area() { return 0; } }
        class Square extends Shape { area() { return this.s * this.s; } }
        class Tri extends Shape { area() { return (this.s * this.s) >> 1; } }
        class Line extends Shape { area() { return this.s; } }
        const kinds = [Square, Tri, Line];
        let sum = 0;
        for (let i = 0; i < n; i++) {
            const shape = new kinds[i % 3](i & 63);
            sum = (sum + shape.area()) | 0;
        }
        return sum;
    }

    // Floating point in a loop.
    function math(n) {
        let x = 0.5;
        for (let i = 0; i < n; i++)
            x = Math.sin(x) * Math.cos(x * 1.0001) + Math.sqrt(i & 1023) / 1024;
        return Math.round(x * 1e9);
    }

    // Typed array element loops, one element kind each, read and written in place. The checksums
    // don't depend on how the elements are stored.
    function typedInt32(n) {
        const a = new Int32Array(4096);
        for (let i = 0; i < a.length; i++)
            a[i] = Math.imul(i, 0x9e3779b1);
        let h = 0;
        for (let r = 0; r < n; r++) {
            for (let i = 0; i < a.length; i++) {
                h = (h + a[i]) | 0;
                a[i] = a[i] ^ r;
            }
        }
        return h;
    }

    function typedFloat32(n) {
        const a = new Float32Array(4096);
        for (let i = 0; i < a.length; i++)
            a[i] = i * 0.25;
        let sum = 0;
        for (let r = 0; r < n; r++) {
            for (let i = 0; i < a.length; i++) {
                sum += a[i];
                a[i] = a[i] * 0.5 + 1;
            }
        }
        return Math.round(sum);
    }

    function typedFloat64(n) {
        const a = new Float64Array(4096);
        for (let i = 0; i < a.length; i++)
            a[i] = i * 0.25;
        let sum = 0;
        for (let r = 0; r < n; r++) {
            for (let i = 0; i < a.length; i++) {
                sum += a[i];
                a[i] = a[i] * 0.5 + 1;
            }
        }
        return Math.round(sum);
    }

    const tests = [
        ["objects", objects, 60000],
        ["closures", closures, 200000],
        ["strings", strings, 6000],
        ["json", json, 60],
        ["arrays", arrays, 120],
        ["vdom", vdom, 40],
        ["regexp", regexp, 400],
        ["classes", classes, 60000],
        ["math", math, 100000],
        ["typed-int32", typedInt32, 40],
        ["typed-float32", typedFloat32, 40],
        ["typed-float64", typedFloat64, 40],
    ];

    global.runSuite = function (scale) {
        const results = [];
        for (const [name, fn, base] of tests) {
            const size = Math.max(1, Math.round(base * scale));
            const t0 = now();
            const check = fn(size);
            const ms = now() - t0;
            results.push({ name: name, size: size, ms: ms, check: check });
            print(name + " size " + size + " " + ms.toFixed(1) + " ms check " + check);
            if (name.indexOf("typed-") === 0)
                print("[bench] " + name + " " + ms.toFixed(1));
        }
        return results;
    };
})(this);
