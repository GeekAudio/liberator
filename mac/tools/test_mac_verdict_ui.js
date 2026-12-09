// The hardware-check screen shows the honest verdict for a real Intel Mac model, and nothing for other machines.
const fs = require('fs');
const vm = require('vm');
const assert = require('assert');
const elements = new Map();
function element(id) {
  if (!elements.has(id)) elements.set(id, { hidden: false, disabled: false, value: '', textContent: '', innerHTML: '', options: [], dataset: {kept: '', none: ''}, style: {}, closest() { return {hidden: false, style: {}}; }, classList: { toggle() {}, add() {}, remove() {} } });
  return elements.get(id);
}
const sandbox = {document: {getElementById: element, querySelectorAll() {return []}}, window: {webkit: {messageHandlers: {nm: {postMessage() {}}}}}};
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(__dirname + '/../Resources/localization.js', 'utf8'), sandbox);
vm.runInContext(fs.readFileSync(__dirname + '/../Resources/app.js', 'utf8'), sandbox);
const machine = (extra) => Object.assign({arch:'x86_64', translated:false, macos:'26.0', major:26, gpus:[], kexts:0, metal:[], files:false,
  gpuHiding:[], hiddenNvidia:[], packages:[], opencore:'1.0.9', nativeMacPro:false, hwModel:'', facts:{}}, extra);
const shown = (extra) => { sandbox.window.NM.on({event:'scan', data:machine(extra)}); return element('mac').innerHTML; };
assert(shown({hwModel:'MacBook1,1'}).includes('This Mac model'));
assert(shown({hwModel:'MacBook1,1'}).includes('32-bit CPU'));
assert(shown({hwModel:'MacPro1,1'}).includes('32-bit EFI'));
assert(shown({hwModel:'MacPro5,1'}).includes('Polaris'));
assert(shown({hwModel:'MacBook4,1'}).includes('no Metal GPU'));
assert(shown({hwModel:'MacPro6,1'}).includes('runs the newest macOS'));
// not a researched Mac, an empty model, and Apple silicon get no row
assert(!shown({hwModel:'MyPC'}).includes('This Mac model'));
assert(!shown({hwModel:''}).includes('This Mac model'));
assert(!shown({hwModel:'MacBook1,1', arch:'arm64'}).includes('This Mac model'));
console.log('The hardware check names the honest verdict for a researched Mac model.');
