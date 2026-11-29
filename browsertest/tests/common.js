// Tells browsertest where an element is: "rect <name> x y width height" in view pixels.
function reportRect(name, element) {
    var box = element.getBoundingClientRect();
    console.log("rect " + name + " " + Math.round(box.left) + " " + Math.round(box.top) + " " + Math.round(box.width) + " " + Math.round(box.height));
}
