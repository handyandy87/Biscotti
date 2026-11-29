async function test() {
    var log = [];
    var done = [];
    function mark(s) { log.push(s); }
    mark("start");
    Promise.resolve().then(function () { mark("p1"); }).then(function () { mark("p2"); }).then(function () { mark("p3"); });
    (async function () {
        mark("a-start");
        await undefined;
        mark("a-after1");
        await null;
        mark("a-after2");
    })();
    Promise.resolve().then(function () { mark("q1"); }).then(function () { mark("q2"); });
    (async function () { return 1; })().then(function () { mark("ret-plain"); });
    (async function () { return Promise.resolve(1); })().then(function () { mark("ret-promise"); });
    Promise.resolve().then(function () { return Promise.resolve(); }).then(function () { mark("then-returns-promise"); });
    new Promise(function (res) { mark("executor"); res(); }).then(function () { mark("ctor-then"); });
    var thenable = { then: function (res) { mark("thenable.then"); res(5); } };
    Promise.resolve(thenable).then(function (v) { mark("thenable-resolved" + v); });
    (async function () { var v = await thenable; mark("await-thenable" + v); })();
    Promise.reject(new Error("x")).catch(function () { mark("caught"); }).finally(function () { mark("finally"); });
    mark("sync-end");
    for (var i = 0; i < 12; i++)
        await null;
    return log.join(",");
}
var hot = 100;
