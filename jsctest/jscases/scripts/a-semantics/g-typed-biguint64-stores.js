var hot = 50;

var values = [-777943365244988573096n, 1066920084850344260374n, -21612316355273853427n, -33409104031335581960n, -138896872086717501543n, 1153646900914740052721n, 0n, -1n, 9223372036854775807n, -9223372036854775808n, 18446744073709551615n];

function test() {
    var a = new BigUint64Array(values.length);
    for (var i = 0; i < values.length; i++)
        a[i] = values[i];
    var r = [];
    for (var j = 0; j < a.length; j++)
        r.push(a[j]);
    return r;
}
