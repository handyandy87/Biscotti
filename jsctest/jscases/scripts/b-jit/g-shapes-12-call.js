var hot = 100;

class S0 { constructor() { this.n = 0; } f(x) { return x * 2 + this.n; } }
class S1 { constructor() { this.n = 1; } f(x) { return x * 3 + this.n; } }
class S2 { constructor() { this.n = 2; } f(x) { return x * 4 + this.n; } }
class S3 { constructor() { this.n = 3; } f(x) { return x * 5 + this.n; } }
class S4 { constructor() { this.n = 4; } f(x) { return x * 6 + this.n; } }
class S5 { constructor() { this.n = 5; } f(x) { return x * 7 + this.n; } }
class S6 { constructor() { this.n = 6; } f(x) { return x * 8 + this.n; } }
class S7 { constructor() { this.n = 7; } f(x) { return x * 9 + this.n; } }
class S8 { constructor() { this.n = 8; } f(x) { return x * 10 + this.n; } }
class S9 { constructor() { this.n = 9; } f(x) { return x * 11 + this.n; } }
class S10 { constructor() { this.n = 10; } f(x) { return x * 12 + this.n; } }
class S11 { constructor() { this.n = 11; } f(x) { return x * 13 + this.n; } }

var made = [S0, S1, S2, S3, S4, S5, S6, S7, S8, S9, S10, S11];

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
