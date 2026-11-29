// The language features behind JavaScriptCore flags, and the ones on by its own default. Each row
// prints on, off or wrong: on when the feature is there and gives the right answer, off when it isn't
// there, wrong when it's there and answers wrong. The last line counts them.
(function () {
    const say = typeof print === "function" ? print : console.log;
    const counts = { on: 0, off: 0, wrong: 0 };

    function row(name, present, check) {
        let state = "off";
        if (present()) {
            try {
                state = check() ? "on" : "wrong";
            } catch (error) {
                state = "wrong";
            }
        }
        ++counts[state];
        say("features: " + name + " " + state);
    }

    function same(a, b) {
        return JSON.stringify(a) === JSON.stringify(b);
    }

    // Syntax the parser only takes behind a flag, compiled at run time so the script still loads.
    function parses(source) {
        try {
            Function(source);
            return true;
        } catch (error) {
            return false;
        }
    }

    row("Set.prototype.union", () => typeof Set.prototype.union === "function",
        () => same([...new Set([1, 2]).union(new Set([2, 3]))], [1, 2, 3]));
    row("Iterator.prototype.map", () => typeof Iterator === "function" && typeof Iterator.prototype.map === "function",
        () => same([...[1, 2, 3].values().map((x) => x * 2)], [2, 4, 6]));
    row("Array.fromAsync", () => typeof Array.fromAsync === "function", () => Array.fromAsync([1]) instanceof Promise);
    row("Promise.try", () => typeof Promise.try === "function", () => Promise.try(() => 1) instanceof Promise);
    row("RegExp.escape", () => typeof RegExp.escape === "function", () => RegExp.escape("a.b") === "\\x61\\.b");
    row("RegExp duplicate named groups", () => parses("/(?<y>a)|(?<y>b)/"),
        () => "b".match(new RegExp("(?<y>a)|(?<y>b)")).groups.y === "b");
    row("RegExp modifiers", () => parses("/(?i:a)b/"), () => new RegExp("(?i:a)b").test("Ab") && !new RegExp("(?i:a)b").test("AB"));
    row("Float16Array", () => typeof Float16Array === "function", () => new Float16Array([1.5])[0] === 1.5);
    row("Math.sumPrecise", () => typeof Math.sumPrecise === "function", () => Math.sumPrecise([1e20, 0.1, -1e20]) === 0.1);
    row("Map.prototype.getOrInsert", () => typeof Map.prototype.getOrInsert === "function",
        () => new Map().getOrInsert("a", 1) === 1);
    row("Iterator.concat", () => typeof Iterator === "function" && typeof Iterator.concat === "function",
        () => same([...Iterator.concat([1, 2], new Set([3]))], [1, 2, 3]));
    row("Temporal", () => typeof Temporal === "object",
        () => Temporal.PlainDate.from("2026-10-06").add({ days: 30 }).toString() === "2026-11-05"
            && Temporal.Duration.from({ hours: 90 }).round({ largestUnit: "day" }).days === 3);
    row("DisposableStack", () => typeof DisposableStack === "function",
        () => {
            const log = [];
            const stack = new DisposableStack();
            stack.defer(() => log.push("a"));
            stack.defer(() => log.push("b"));
            stack.dispose();
            return same(log, ["b", "a"]) && stack.disposed;
        });
    row("using", () => parses("{ using x = null; }"),
        () => {
            const log = [];
            Function("log", "{ using a = { [Symbol.dispose]() { log.push('a'); } }; using b = { [Symbol.dispose]() { log.push('b'); } }; log.push('body'); }")(log);
            return same(log, ["body", "b", "a"]);
        });
    row("ShadowRealm", () => typeof ShadowRealm === "function", () => new ShadowRealm().evaluate("1 + 1") === 2);
    row("SharedArrayBuffer", () => typeof SharedArrayBuffer === "function", () => new SharedArrayBuffer(8).byteLength === 8);

    say("features: " + counts.on + " on, " + counts.off + " off, " + counts.wrong + " wrong");
})();
