var hot = 100;

class S0 { constructor() { this.n = 0; } f(x) { return x * 2 + this.n; } }
class S1 { constructor() { this.n = 1; } f(x) { return x * 3 + this.n; } }
class S2 { constructor() { this.n = 2; } f(x) { return x * 4 + this.n; } }
class S3 { constructor() { this.n = 3; } f(x) { return x * 5 + this.n; } }
class S4 { constructor() { this.n = 4; } f(x) { return x * 6 + this.n; } }

var made = [S0, S1, S2, S3, S4];

function test() {
    var objects = [];
    for (var i = 0; i < 40; i++)
        objects.push(new made[(i * 7) % made.length]());
    var sum = 0;
    for (var round = 0; round < 5; round++) {
        for (var j = 0; j < objects.length; j++)
            sum = (sum + objects[j].f(j + round)) | 0;
    }
    return sum;
}
