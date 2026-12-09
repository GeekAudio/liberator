// A Mac the Golden Gate card accepts never gets the "Liberator can't be used here" banner for a missing NVIDIA card,
// and a Mac that really cannot go (Apple silicon, an unsupported macOS, or no Golden Gate kit) still does.
const fs = require('fs');
const vm = require('vm');
const assert = require('assert');
const html = fs.readFileSync(__dirname + '/../Resources/index.html', 'utf8');
const attr = (n) => { const m = html.match(new RegExp('data-' + n + '="([^"]*)"')); assert(m, 'index.html lacks data-' + n); return m[1]; };
const elements = new Map();
function element(id) {
  if (!elements.has(id)) elements.set(id, { hidden: false, disabled: false, value: '', textContent: '', innerHTML: '', options: [], dataset: {kept: '', none: ''}, style: {}, closest() { return {hidden: false, style: {}}; }, classList: { toggle() {}, add() {}, remove() {} }, addEventListener() {}, setAttribute() {}, insertAdjacentHTML() {} });
  return elements.get(id);
}
const sandbox = {document: {getElementById: element, querySelectorAll() {return []}}, window: {webkit: {messageHandlers: {nm: {postMessage() {}}}}}};
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(__dirname + '/../Resources/localization.js', 'utf8'), sandbox);
vm.runInContext(fs.readFileSync(__dirname + '/../Resources/app.js', 'utf8'), sandbox);
Object.assign(element('verdict').dataset, {otherOs: attr('other-os'), ready: attr('ready'), noNvidiaGg: attr('no-nvidia-gg'), driverHere: attr('driver-here')});
const machine = (extra) => Object.assign({arch:'x86_64', translated:false, macos:'26.0', major:26, gpus:[], kexts:0, metal:[], files:false,
  gpuHiding:[], hiddenNvidia:[], packages:[], opencore:'1.0.9', nativeMacPro:false, hwModel:'MacBookPro11,1', facts:{}, goldenGate:true, ggKit:'none'}, extra);
const verdict = (extra) => { sandbox.window.NM.on({event:'scan', data:machine(extra)}); return element('verdict').innerHTML; };
const REFUSAL = "can't be used here";

// no NVIDIA card, a laptop, and Golden Gate accepts it: a note, with the reason, and no refusal
let v = verdict({});
assert(!v.includes(REFUSAL), 'a Mac Golden Gate accepts got the refusal banner: ' + v);
assert(v.includes('Golden Gate below can still make the move') && v.includes('No NVIDIA card was found'), v);
// the same for a desktop PC with no supported card and a card the driver does not list
assert(!verdict({hwModel: 'MyPC'}).includes(REFUSAL));
assert(!verdict({hwModel: 'MyPC', gpus: [{name: 'GeForce GTX 660', vendor: '10DE', supported: false}]}).includes(REFUSAL));
// negative controls: what really rules the Mac out still shows the refusal
assert(verdict({arch: 'arm64'}).includes(REFUSAL), 'Apple silicon must still be refused');
assert(verdict({major: 14, macos: '14.0'}).includes(REFUSAL), 'an unsupported macOS must still be refused');
assert(verdict({goldenGate: false}).includes(REFUSAL), 'with no Golden Gate kit the missing card is still a refusal');
assert(verdict({goldenGate: false}).includes('No NVIDIA card was found'));
console.log('A Mac the Golden Gate card accepts gets a note, not the refusal banner; the cases that cannot go still do.');
