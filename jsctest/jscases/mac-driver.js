// jsc runner.js mac-driver.js -- <scripts folder> <name> ...: prints what jsctest records for each
// script, in the order given, each followed by a "# full" line with the values in full, then a
// "# ms" line per script.
(async function () {
    var dir = arguments[0];
    var times = [];
    for (var i = 1; i < arguments.length; i++) {
        var pending = runJSCasesSource(arguments[i], read(dir + "/" + arguments[i]));
        if (pending)
            await pending;
        print(jsCasesRecord);
        print("# full " + jsCasesFull);
        times.push("# ms " + jsCasesMs.toFixed(1) + " " + arguments[i]);
    }
    print(times.join("\n"));
}).apply(null, arguments);
