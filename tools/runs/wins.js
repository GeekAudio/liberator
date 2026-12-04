// Prints "pid<TAB>owner<TAB>count" for each process's on-screen windows (layer 0). Read-only: it asks the window list
// and never captures the screen. Used by R3, R4 and R8 through: osascript -l JavaScript - < wins.js
ObjC.import('CoreGraphics');
var list = ObjC.deepUnwrap(ObjC.castRefToObject($.CGWindowListCopyWindowInfo($.kCGWindowListOptionOnScreenOnly, 0)));
var seen = {};
list.forEach(function (w) {
    if (w.kCGWindowLayer !== 0) return;
    var k = w.kCGWindowOwnerPID + '\t' + w.kCGWindowOwnerName;
    seen[k] = (seen[k] || 0) + 1;
});
Object.keys(seen).sort().forEach(function (k) { console.log(k + '\t' + seen[k]); });
