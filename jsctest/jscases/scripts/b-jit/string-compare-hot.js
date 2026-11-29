var hot = 300;

function test() {
    var words = ["apple", "apples", "Apple", "", "b", "a", "\u00e9", "zz", "10", "9", "a\u0000", "abc"];
    var s = 0;
    var row = [];
    for (var i = 0; i < words.length; i++) {
        for (var j = 0; j < words.length; j++) {
            var a = words[i], b = words[j];
            s += ((a < b ? 1 : 0) + (a <= b ? 2 : 0) + (a === b ? 4 : 0) + (a > b ? 8 : 0)) * (j + 1);
            if (i === 0)
                row.push(a < b ? "<" : a === b ? "=" : ">");
        }
    }
    var cat = 0;
    for (var i = 0; i < 40; i++)
        cat += ("x" + i === "x" + (i | 0)) ? 1 : 0;
    return [s, row.join(""), cat];
}
