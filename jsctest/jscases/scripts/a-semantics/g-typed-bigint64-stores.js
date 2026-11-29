var hot = 50;

var values = [-897791987191267452439n, 776150808875549851131n, -261789684155592989036n, -736902707504989043403n, -704296042732345403849n, 634139254081602072330n, 0n, -1n, 9223372036854775807n, -9223372036854775808n, 18446744073709551615n];

function test() {
    var a = new BigInt64Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
