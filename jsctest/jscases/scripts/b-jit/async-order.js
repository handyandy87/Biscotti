var hot = 200;

async function test() {
    var log = [];
    var p = Promise.resolve().then(function () { log.push("then1"); });
    log.push("sync");
    await null;
    log.push("after await");
    await p;
    log.push("after p");
    return log.join(",");
}
