// On macOS 27 the update steps show whatever the graphics: a Mac whose NVIDIA driver runs and a Mac with no supported
// NVIDIA card both get them (Beta 8 and 9 hid them, issue 47). Without a kit pin, or on macOS 26 with no card, they stay hidden.
const fs = require('fs');
const vm = require('vm');
const assert = require('assert');
const elements = new Map();
function element(id) {
  if (!elements.has(id)) elements.set(id, { hidden: false, disabled: false, value: '', textContent: '', innerHTML: '', options: [], dataset: {kept: '', none: '', update27: 'UPDATE27', on27: 'ON27', off27: 'OFF27'}, style: {}, closest() { return {hidden: false, style: {}}; }, classList: { toggle() {}, add() {}, remove() {} }, insertAdjacentHTML() {}, addEventListener() {}, set onclick(f) {}, set onchange(f) {} });
  return elements.get(id);
}
const sandbox = {document: {getElementById: element, querySelectorAll() {return []}}, window: {webkit: {messageHandlers: {nm: {postMessage() {}}}}}};
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(__dirname + '/../Resources/localization.js', 'utf8'), sandbox);
vm.runInContext(fs.readFileSync(__dirname + '/../Resources/app.js', 'utf8'), sandbox);
const machine = (extra) => Object.assign({arch:'x86_64', translated:false, macos:'27.2', major:27, gpus:[], kexts:0, metal:[], files:false,
  gpuHiding:[], hiddenNvidia:[], packages:[], opencore:'1.0.9', nativeMacPro:false, hwModel:'', facts:{}, goldenGate:true}, extra);
const scan = (extra) => { element('steps').hidden = true; sandbox.window.NM.on({event:'scan', data:machine(extra)}); return {steps: element('steps').hidden, verdict: element('verdict').innerHTML}; };
const rtx = [{vendor:'10DE', device:'2D05', supported:true, name:'RTX 5060'}];
let r = scan({gpus: rtx, kexts: 4, metal: ['NVIDIA GeForce RTX 5060']});
assert.strictEqual(r.steps, false, 'macOS 27 with the driver running shows the update steps');
assert(r.verdict.includes('ON27'), 'and says the driver runs: ' + r.verdict);
r = scan({gpus: []});
assert.strictEqual(r.steps, false, 'macOS 27 with no NVIDIA card shows the update steps');
assert(r.verdict.includes('UPDATE27') && !r.verdict.includes("can't be used"), 'and says why the NVIDIA part does not apply: ' + r.verdict);
r = scan({gpus: [{vendor:'10DE', device:'1F82', supported:false, name:'GTX 1650'}]});
assert.strictEqual(r.steps, false, 'macOS 27 with an unsupported NVIDIA card shows the update steps');
r = scan({gpus: [], goldenGate: false});
assert.strictEqual(r.steps, true, 'control: macOS 27 with no kit pin keeps them hidden');
r = scan({gpus: [], major: 26, macos: '26.7', goldenGate: false});
assert(r.verdict.includes("can't be used") && r.steps === true, 'control: macOS 26, no card, no Golden Gate is still refused: ' + r.verdict);
console.log('On macOS 27 the update steps show for every kind of graphics; without a kit pin they stay hidden.');
