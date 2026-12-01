// Android on-device autotest: draw, eraser, layers, save/export, PSD round trip.
// (Undo/redo are checked through the MCP interface by the agent test: scripts may not undo after editing.)
var D = "/data/data/org.qtproject.example.patchy/files/";
var ok = true;
function check(name, cond) { console.log((cond ? "[PASS] " : "[FAIL] ") + name); if (!cond) ok = false; }
try {
  var doc = app.newDocument(640, 480, {name: "autotest"});
  check("new document 640x480", doc.width === 640 && doc.height === 480);
  var l1 = doc.addLayer("Paint");
  check("add layer", doc.layers.length === 2);
  l1.drawStrokes([{tool: "brush", color: "#d02020", size: 24, points: [{x: 40, y: 60}, {x: 300, y: 200}, {x: 600, y: 80}]}]);
  console.log("brush stroke drawn");
  var l2 = doc.addLayer("Second");
  l2.fillRect(100, 300, 200, 100, "#2040d0");
  check("three layers", doc.layers.length === 3);
  l2.drawStrokes([{tool: "eraser", size: 40, points: [{x: 150, y: 350}, {x: 250, y: 350}]}]);
  console.log("eraser stroke drawn");
  check("save pre.psd (layers)", doc.saveAs(D + "pre.psd"));
  check("export pre.png", doc.exportAs(D + "pre.png"));
  check("export pre.jpg", doc.exportAs(D + "pre.jpg"));
  var d2 = app.open(D + "pre.psd");
  check("reopen psd keeps 3 layers", d2.layers.length === 3);
  check("reopen psd size", d2.width === 640 && d2.height === 480);
} catch (e) {
  console.log("[FAIL] exception: " + e);
  ok = false;
}
console.log(ok ? "AUTOTEST OK" : "AUTOTEST FAILED");
