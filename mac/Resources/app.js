// the older-card kits (setup --gpukit): what each is for, and the macOS releases its installer accepts
const GPUKIT_NAME = {amdgcn: "AMD GCN 1-3", kepler: "NVIDIA Kepler", legacyrm: "NVIDIA Maxwell / Pascal", inteligpu: "Intel HD 4000 - Iris Pro 6200"};
const GPUKIT_MACOS = {amdgcn: [15, 26], kepler: [26], legacyrm: [26], inteligpu: [26]};
let gpuKit = "";
// generated from p1401/own_gpu.py DRIVERS: the cards each experimental GPU driver is for
const EXP_GPU_IDS = {"navi2x":["1002-73C0","1002-73C1","1002-73C3","1002-73DA","1002-73DB","1002-73DC","1002-73DD","1002-73DE","1002-73DF","1002-7420","1002-7421","1002-7422","1002-7423","1002-7424","1002-743F"],"rdna2i":["1002-1681","1002-164E","1002-13C0","1002-1506"],"vegaapu":["1002-15DD","1002-15D8","1002-15E7","1002-1636","1002-1638","1002-164C"],"rdna3":["1002-7448","1002-7449","1002-744A","1002-744B","1002-744C","1002-744D","1002-744E","1002-744F","1002-7450","1002-7451","1002-7452","1002-7453","1002-7454","1002-7455","1002-7456","1002-7457","1002-7458","1002-7459","1002-745A","1002-745B","1002-745C","1002-745D","1002-745E","1002-745F","1002-7470","1002-7471","1002-7472","1002-7473","1002-7474","1002-7475","1002-7476","1002-7477","1002-7478","1002-7479","1002-747A","1002-747B","1002-747C","1002-747D","1002-747E","1002-747F","1002-7480","1002-7481","1002-7482","1002-7483","1002-7484","1002-7485","1002-7486","1002-7487","1002-7488","1002-7489","1002-748A","1002-748B","1002-748C","1002-748D","1002-748E","1002-748F","1002-7490","1002-7491","1002-7492","1002-7493","1002-7494","1002-7495","1002-7496","1002-7497","1002-7498","1002-7499","1002-749A","1002-749B","1002-749C","1002-749D","1002-749E","1002-749F","1002-15BF","1002-15C8","1002-1900","1002-1901","1002-150E","1002-1586","1002-1114","1002-1902"],"rkl":["8086-4C80","8086-4C8A","8086-4C8B","8086-4C8C","8086-4C90","8086-4C9A"]};
"use strict";
const $ = (id) => document.getElementById(id);
const post = (m) => window.webkit.messageHandlers.nm.postMessage(m);
const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
const h = (source, ...values) => esc(t(source, ...values));
const technicalValue = (value) => `<span class="tech-value">${esc(value)}</span>`;

const S = { mac: null, pkg: "", kit: false, previewed: false, installed: false, driverUpdate: false };
// The systems the move starts from, and every system this app runs on (those and the one it moves to).
const OS_FROM = [15, 26], OS_OK = [15, 26, 27];
// The sentences of the verdict card are in the page (index.html), not here.
const V = $("verdict").dataset;

function row(k, v) { return `<tr><th>${esc(k)}</th><td>${v}</td></tr>`; }
function step(n, state) { const li = $("s" + n); li.classList.toggle("done", state === "done"); li.classList.toggle("now", state === "now"); }

const A = { on: false, ok: false, running: false, last: "" };
function armButtons() {
  $("armon").hidden = A.on; $("armoff").hidden = !A.on; $("armchk").hidden = !A.on;
  $("armon").disabled = false;
  $("armtr").hidden = !A.on; $("armtr").disabled = !(A.on && A.ok) || A.running;
  $("armprog").hidden = !A.running;
  $("armbrew").hidden = !A.on; $("armbrewgo").disabled = !A.on || A.running;
}
// nm-arm brew status: {"arm": {"installed", "ruby", "programs"}, "intel": {"installed"}} or {"why"}
function armBrewText(b) {
  if (!b) return "";
  if (b.why) return `<span class="warn">${esc(b.why)}</span>`;
  const side = (s, name, cmd) => s && s.installed ? `<span class="good">${h("%@ ready", name)}</span> (${cmd})` : `${h("%@ not set up", name)}`;
  let status = side(b.arm, "ARM Homebrew", "abrew") + " &middot; " + side(b.intel, "Intel Homebrew", "ibrew");
  const p = b.arm && b.arm.programs;
  if (p) status += `<br>${h("Translated programs: %@. Waiting for their first run: %@.", p.translated || 0, p.stub || 0)}`;
  if (b.arm && b.arm.installed && b.arm.ruby && !b.arm.ruby.launcher) status += `<br><span class="warn">${h("The ARM Homebrew Ruby is not ready. Run abrew once in Terminal.")}</span>`;
  return status;
}
function armEvent(d) {
  if (d.kind === "status") {
    A.on = !!d.installed; A.running = !!d.translating;
    const c = d.check || {};
    A.ok = A.on && c.ok === true;
    let status = (A.last ? A.last + "<br>" : "") + (d.note ? `<span class="good">${esc(d.note)}</span><br>` : "");
    A.last = "";
    if (!A.on) status += h("Off. Nothing is installed.");
    else if (c.ok === true) status += `<span class="good">${h("This Mac can run translated apps")}</span>` + (c.target ? ` (${esc(c.target)})` : "") + ".";
    else status += `<span class="warn">${h(c.why || "This Mac did not pass the check.")}</span>`;
    // nm-arm check's "note": a sentence for the user when the system seems to hide CPU features (a VM, for example)
    if (A.on && c.note) status += `<br><span class="small">${esc(c.note)}</span>`;
    if (d.listWhy) status += `<br><span class="warn">${esc(d.listWhy)}</span>`;
    $("armr").innerHTML = status;
    $("armclt").hidden = !(A.on && c.prerequisites && c.prerequisites.clt === false);
    $("armbrewr").innerHTML = A.on ? armBrewText(d.brew) : "";
    const apps = d.apps || [];
    $("armapps").innerHTML = !A.on ? "" : apps.length
      ? "<table>" + apps.map((a) => `<tr><th>${esc(a.name)}</th><td><button type="button" class="b" data-op="open" data-path="${esc(a.path)}">${h("Open")}</button> <button type="button" class="b" data-op="remove" data-name="${esc(a.name)}">${h("Remove")}</button></td></tr>`).join("") + "</table>"
      : `<p class="small">${h("No translated apps yet.")}</p>`;
    armButtons();
    return;
  }
  if (d.kind === "request") {
    // 1401 for Windows asked for ARM apps: open Tools with this card first, the banner on top of it
    $("armreqt").textContent = t(d.text);
    $("armreqon").hidden = !d.canRun;
    $("armreq").hidden = false;
    const tab = document.querySelector('.tab[data-t="tools"]');
    if (tab) tab.click();
    const sec = $("t-tools"), card = $("armcard"), first = sec.querySelector(".card");
    if (first && first !== card) sec.insertBefore(card, first);
    card.scrollIntoView({ block: "start" });
    return;
  }
  if (d.kind === "busy") { A.last = ""; $("armr").textContent = t(d.text); return; }
  if (d.kind === "error") { A.last = `<span class="warn">${h(d.why)}</span>`; $("armr").innerHTML = A.last; armButtons(); return; }
  if (d.kind === "progress") {
    A.running = true; armButtons(); $("armcancel").disabled = false;
    if (typeof d.pct === "number") $("armbar").value = d.pct; else $("armbar").removeAttribute("value");
    $("armmsg").textContent = `${d.app}: ${t(d.msg || d.stage || "")}`;
    return;
  }
  if (d.kind === "done") {
    A.running = false; armButtons();
    if (d.what === "brew")
      A.last = d.ok ? `<span class="good">${h(d.msg || "Homebrew is set up. Open a new Terminal window.")}</span>`
                    : `<span class="warn">Homebrew: ${h(d.why || "the setup did not finish")}</span>`;
    else
      A.last = d.ok ? `<span class="good">${h("%@ is translated. Find it in Applications > NullMoth ARM.", d.app)}</span>`
                    : `<span class="warn">${esc(d.app)}: ${h(d.why || "the translation did not finish")}</span>`;
    $("armr").innerHTML = A.last;
  }
}

function gmEvent(d) {
  $("gmon").hidden = !!d.installed; $("gmoff").hidden = !d.installed;
  $("gmon").disabled = false; $("gmoff").disabled = false;
  $("gmr").innerHTML = d.why ? `<span class="warn">${h(d.why)}</span>`
    : d.installed ? (d.running ? h("On: it switches itself on when a game is full screen.") : h("Installed but not running: restart the Mac, or turn it off and on.")) : "";
}

function render(m) {
  S.mac = m;
  // The community GPU cards appear only on a Mac whose scan shows the GPU they are for.
  $("ytcard").hidden = !m.yt6801; $("xecard").hidden = !m.gpus.some((g) => g.xe); $("rdna4card").hidden = !m.gpus.some((g) => g.rdna4);
  // first start on an Intel Xe Mac whose Intel GPU has no Metal yet: say the one step left, right under the verdict
  { const xe = m.gpus.some((g) => g.xe) && !m.gpus.some((g) => g.vendor === "10DE" || g.vendor === "1002"), metalIntel = (m.metal || []).some((n) => /Intel|Iris|UHD/i.test(n));
    const v = m.xeLoaded || "", step = !v ? t("Turn on Intel Xe graphics in the panel below (WhateverXe), then restart.")
      : v !== "0.8.7" ? t("WhateverXe %@ is loaded; Metal needs 0.8.7 and its graphics package. Press Turn it on in the Intel Xe panel below: it updates WhateverXe, then restart and press it once more.", v)
      : !m.xePkg ? t("WhateverXe is loaded; its graphics package (which gives Metal) is not installed yet. Press Turn it on in the Intel Xe panel below, then restart.") : "";
    $("xebanner").hidden = !(xe && !metalIntel && step); $("xebannertext").textContent = step; }
  // older cards Apple dropped: the kit for the first such GPU, on a macOS that kit is for (setup --gpukit)
  { const g = m.gpus.find((x) => x.gpukit); const k = g && g.gpukit; const on = (m.gpukitsOn || []).includes(k);
    // a card that already has a Metal device of its own make is driven already (OpenCore Legacy Patcher on a real Mac, or
    // macOS itself): installing the kit too would put a second copy of the same drivers beside the ones that work
    const vendorMetal = {"1002": /AMD|Radeon|FirePro/i, "10DE": /NVIDIA|GeForce|Quadro/i, "8086": /Intel|Iris|HD Graphics/i}[g && g.vendor];
    const driven = !on && !!vendorMetal && (m.metal || []).some((n) => vendorMetal.test(n));
    const ok = k && !driven && (GPUKIT_MACOS[k] || []).includes(m.major);
    $("gpukitcard").hidden = !ok; gpuKit = ok ? k : "";
    // the one step this Mac's graphics still needs, at the top: one press does the download, build, install and OpenCore
    // settings (setup --gpukit), then a restart
    // No banner for Maxwell / Pascal: that kit is the kernel driver alone (no Metal until the legacy Vulkan driver ships),
    // so there is nothing to gain yet from sending every such card to it. Its card below still offers it.
    $("gkbanner").hidden = !ok || on || k === "legacyrm";
    if (ok && !on) $("gkbannertext").textContent = t("%@ needs NullMoth's %@ drivers. One press installs them (only the files they need, from Apple, checked file by file); then restart. These drivers are built from Apple's own and checked against this macOS, but NullMoth has not run them on this card yet. If the Mac does not reach the desktop afterwards: hold Shift while it starts (Safe Mode leaves them out), open Liberator and remove them under Older graphics card drivers.", g.name, GPUKIT_NAME[k]);
    if (ok) { $("gkname").textContent = g.name + " (" + GPUKIT_NAME[k] + ")";
      $("gknote").textContent = k === "legacyrm" ? t("This gives the card its kernel driver; Metal on it also needs the legacy Vulkan driver a later NullMoth driver release carries.") : ""; } }
  // Code signing (setup --code-signing): offered only once this Mac's own running system shows NMTrust working
  { const c = m.codesign || {};
    $("csbanner").hidden = !c.ready;
    if (c.ready) $("csbannertext").textContent = t("macOS's own code-signing checks are switched off on this Mac, because the NVIDIA driver used to need that. It no longer does: NullMoth's NMTrust is working on this Mac (it checked %@ driver files on this start) and lets macOS load the driver's own files while it checks everything else again. One press takes amfi_get_out_of_my_way, amfi=0x80 and ipc_control_port_options out of the boot arguments; then restart. You can switch back here.", c.listed);
    $("cson").hidden = !(c.on || c.pending || c.broken);
    $("csontext").textContent = c.broken ? t("Code signing is on, but NMTrust is not running on this start, so macOS refuses the NVIDIA driver's files. Switch off and restart to get the driver back.") : c.pending ? t("Code signing switches on at the next start. Restart to finish.") : t("macOS checks code signatures on this Mac, as Apple ships it; NMTrust lets the NVIDIA driver's own files load. Switch off only if something else on this Mac needs the checks off."); }
  // the experimental GPU drivers (p1401/own_gpu.py places them in the EFI switched off): only on a Mac with the card
  for (const [id, ids] of Object.entries(EXP_GPU_IDS)) { const p = $("exp-" + id).closest("p");
    p.hidden = !m.gpus.some((g) => ids.includes(String(g.vendor).toUpperCase() + "-" + String(g.device).toUpperCase())); }
  $("ver").textContent = m.version;
  const card = m.gpus.find((g) => g.supported) || m.gpus.find((g) => g.vendor === "10DE");
  const on = m.kexts >= 4 && m.metal.some((n) => /NVIDIA|GeForce|RTX/i.test(n));
  // The facts the kext publishes on the card: the BAR window it got and what the card offers, Above 4G, and the link power state
  function nvrmFactRows(m) {
    const g = m.gpus.find((x) => x.nvrm && Object.keys(x.nvrm).length); if (!g) return "";
    const f = g.nvrm, mb = (v) => (v === undefined || v === null ? t("unknown") : Number(v) >= 1024 ? (Number(v) / 1024) + " GB" : Number(v) + " MB");
    const rb = f["nvrm-rebar"] === "on" ? "on" : f["nvrm-rebar"] === "off" ? "supported, off" : f["nvrm-rebar"] === "none" ? "not offered by the card" : "unknown";
    return row(t("Memory window (BAR1)"), h("Current: %@. Firmware: %@.", mb(f["nvrm-bar1-mb"]), mb(f["nvrm-bar1-firmware-mb"]))) +
      row(t("Resizable BAR"), h(rb) + (Number(f["nvrm-rebar-max-mb"]) ? h(", up to %@", mb(f["nvrm-rebar-max-mb"])) : "") + h("; Above 4G Decoding: %@", t(String(f["nvrm-above-4g"] || "unknown")))) +
      row(t("PCIe link power (ASPM)"), h(String(f["nvrm-aspm"] || "unknown")));
  }
  // Per-model verdicts, generated from p1401/mac_verdict.py: MAC_MODELS maps a model to an entry of MAC_REASONS [code, text].
  // Only MacPro6,1 is proven; every other entry names the blocker.
  const MAC_REASONS = [["cannot", "Core Solo/Duo cannot run the x86_64-only kernel (32-bit CPU)"], ["spi-untested", "SPI keyboard and trackpad carried from Tahoe, untested on hardware"], ["cannot", "no SSE4.1, which 27 needs; software emulation is too slow to use"], ["no-metal", "no Metal GPU, and 27 userspace needs Metal; software rendering is not working yet"], ["driver-carry-untested", "GPU driver must be carried from Tahoe and re-linked for 27; not run on this model"], ["t2-untested", "T2 chip with OpenCore is not working (OCLP #1136); T2 audio has no route"], ["gpu-swap", "stock GPU has no Metal; fit a Polaris card and follow the MacPro6,1 path (untested on this model)"], ["proven", "runs the newest macOS to the desktop (measured)"]];
  const MAC_MODELS = {"MacBook1,1":0,"MacBook10,1":1,"MacBook2,1":2,"MacBook3,1":2,"MacBook4,1":3,"MacBook5,1":3,"MacBook5,2":3,"MacBook6,1":3,"MacBook7,1":3,"MacBook8,1":1,"MacBook9,1":1,"MacBookAir1,1":2,"MacBookAir2,1":3,"MacBookAir3,1":3,"MacBookAir3,2":3,"MacBookAir4,1":3,"MacBookAir4,2":3,"MacBookAir5,1":4,"MacBookAir5,2":4,"MacBookAir6,1":4,"MacBookAir6,2":4,"MacBookAir7,1":4,"MacBookAir7,2":4,"MacBookAir8,1":5,"MacBookAir8,2":5,"MacBookAir9,1":5,"MacBookPro1,1":0,"MacBookPro1,2":0,"MacBookPro10,1":4,"MacBookPro10,2":4,"MacBookPro11,1":4,"MacBookPro11,2":4,"MacBookPro11,3":4,"MacBookPro11,4":4,"MacBookPro11,5":4,"MacBookPro12,1":1,"MacBookPro13,1":1,"MacBookPro13,2":1,"MacBookPro13,3":1,"MacBookPro14,1":1,"MacBookPro14,2":1,"MacBookPro14,3":1,"MacBookPro15,1":5,"MacBookPro15,2":5,"MacBookPro15,3":5,"MacBookPro15,4":5,"MacBookPro16,1":5,"MacBookPro16,2":5,"MacBookPro16,3":5,"MacBookPro16,4":5,"MacBookPro2,1":2,"MacBookPro2,2":2,"MacBookPro3,1":2,"MacBookPro4,1":3,"MacBookPro5,1":3,"MacBookPro5,2":3,"MacBookPro5,3":3,"MacBookPro5,4":3,"MacBookPro5,5":3,"MacBookPro6,1":3,"MacBookPro6,2":3,"MacBookPro7,1":3,"MacBookPro8,1":3,"MacBookPro8,2":3,"MacBookPro8,3":3,"MacBookPro9,1":4,"MacBookPro9,2":4,"MacPro1,1":2,"MacPro2,1":2,"MacPro3,1":6,"MacPro4,1":6,"MacPro5,1":6,"MacPro6,1":7,"MacPro7,1":5,"Macmini1,1":0,"Macmini2,1":2,"Macmini3,1":3,"Macmini4,1":3,"Macmini5,1":3,"Macmini5,2":3,"Macmini5,3":3,"Macmini6,1":4,"Macmini6,2":4,"Macmini7,1":4,"Macmini8,1":5,"Xserve1,1":2,"Xserve2,1":6,"Xserve3,1":6,"iMac10,1":3,"iMac11,1":3,"iMac11,2":3,"iMac11,3":3,"iMac12,1":3,"iMac12,2":3,"iMac13,1":4,"iMac13,2":4,"iMac13,3":4,"iMac14,1":4,"iMac14,2":4,"iMac14,3":4,"iMac14,4":4,"iMac15,1":4,"iMac16,1":4,"iMac16,2":4,"iMac17,1":4,"iMac18,1":1,"iMac18,2":1,"iMac18,3":1,"iMac19,1":4,"iMac19,2":4,"iMac20,1":5,"iMac20,2":5,"iMac4,1":0,"iMac4,2":0,"iMac5,1":2,"iMac5,2":2,"iMac6,1":2,"iMac7,1":2,"iMac8,1":3,"iMac9,1":3,"iMacPro1,1":5};
  const MAC_GATE = {"MacBook1,1": "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel", "MacBookPro1,1": "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel", "MacBookPro1,2": "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel", "iMac4,1": "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel", "iMac4,2": "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel", "Macmini1,1": "32-bit CPU and 32-bit EFI: 27 has no 32-bit kernel", "MacPro1,1": "64-bit CPU but 32-bit EFI: the installer's 64-bit OpenCore cannot be loaded, and its NVIDIA cards have no GOP", "MacPro2,1": "64-bit CPU but 32-bit EFI: the installer's 64-bit OpenCore cannot be loaded, and its NVIDIA cards have no GOP"};
  function macVerdict(model) {
    const i = MAC_MODELS[model]; if (i === undefined) return "";
    const reason = t(MAC_REASONS[i][1]);
    return MAC_GATE[model] ? t("%@. %@", t(MAC_GATE[model]), reason) : reason;
  }
  $("mac").innerHTML =
    row("macOS", technicalValue(m.macos) + (OS_OK.includes(m.major) ? "" : ` <span class="bad">${h("(not a macOS Liberator runs on)")}</span>`)) +
    row(t("Processor"), m.arch === "x86_64" && !m.translated ? "x86_64" : `<span class="bad">${h("Apple silicon - this driver is for Intel Macs and PCs")}</span>`) +
    (macVerdict(m.hwModel) && m.arch === "x86_64" && !m.translated ? row(t("This Mac model"), esc(macVerdict(m.hwModel))) : "") +
    row(t("Graphics"), m.gpus.length ? m.gpus.map((g) => technicalValue(g.name) + (g.supported ? (g.tested ? ` <span class="good">${h("listed device, model tested")}</span>` : ` <span class="warn">${h("listed by NVIDIA, model not tested yet")}</span>`) : g.vendor === "10DE" ? ` <span class="bad">${h("not supported (needs RTX 20 series or newer)")}</span>` : "")).join("<br>") : h("none found")) +
    nvrmFactRows(m) +
    row("OpenCore", m.opencore ? technicalValue(m.opencore) : m.nativeMacPro ? `${h("not needed: Mac Pro (2019) on Apple's firmware")} <span class="warn">${h("(experimental, needs SIP off)")}</span>` : `<span class="warn">${h("not detected")}</span>`) +
    row(t("Installed driver package"), m.installedDriverVersion ? technicalValue(m.installedDriverVersion) : h("No version record")) +
    row(t("NullMoth driver"), on ? `<span class="good">${h("running")}</span> (${m.metal.map(technicalValue).join(", ")})` : m.kexts >= 4 ? `<span class="warn">${h("loaded, no NVIDIA Metal device yet")}</span>` : m.files ? `<span class="warn">${h("installed, not running yet")}</span>` : h("not installed"));

  // Apple silicon and an unsupported macOS rule out every path. The other reasons are about installing the NVIDIA driver,
  // which Golden Gate does not need: when its card accepts this Mac they are shown as a note, not a refusal (see nvOnly below).
  let why = "";
  if (m.arch !== "x86_64" || m.translated) why = h("This Mac has Apple silicon. Its own graphics are already Apple's.");
  else if (!OS_OK.includes(m.major)) why = esc(V.otherOs.replace("%@", () => m.macos));
  else if (!card && (m.gpuHiding || []).some((a) => a !== "-wegnoigpu")) why = h("No NVIDIA card is visible because this Mac starts with %@, which hides discrete GPUs. Remove it from boot-args in OpenCore's config.plist, restart, and open Liberator again.", m.gpuHiding.filter((a) => a !== "-wegnoigpu").join(" "));
  else if (!card && (m.hiddenNvidia || []).length) why = h("The NVIDIA card (%@) is on the bus but switched off for macOS, usually by a disable-gpu property in OpenCore's DeviceProperties. Remove it, restart, and open Liberator again.", m.hiddenNvidia.join(", "));
  else if (!card && /^MacBook/.test(m.hwModel || "")) why = h("No NVIDIA card was found. On a laptop the card is often switched off before macOS starts: by the BIOS graphics mode (choose Hybrid/MSHybrid or Discrete, not iGPU only) or by a dGPU-off SSDT in OpenCore's ACPI folder. Fix that, restart, and open Liberator again.");
  else if (!card || !card.supported) why = h("No supported NVIDIA card was found. The driver needs a GeForce RTX 20 series or newer.");
  else if (!m.opencore && !m.nativeMacPro) why = h("This Mac does not report OpenCore. The driver's settings live in OpenCore's config, so Liberator will not work without it.");

  // Keep the checked package available when the driver is already running.
  const pk = m.packages.find((p) => p.ok === "yes"); if (pk) S.pkg = pk.path;
  // Golden Gate: the card exists only when this build carries a kit pin; its steps run only from the starting systems
  $("ggcard").hidden = !m.goldenGate;
  // the newest system runs apps built for Apple silicon itself; the translation card is for macOS 15 and 26
  $("armcard").hidden = m.major === 27;
  // Golden Gate is not the NVIDIA driver: a PC on AMD or Intel graphics, a laptop whose NVIDIA chip is off and a real
  // Mac are all its to take, and its own check says whether this machine can go (graphics path, OpenCore, space).
  // Only what rules out every path stops it here; the NVIDIA reasons above are about installing that driver.
  const ggWhy = (m.arch !== "x86_64" || m.translated) || !OS_FROM.includes(m.major);
  S.ggReady = !!m.goldenGate && !ggWhy;
  S.ggKit = m.ggKit || "none";
  const kept = $("ggkept"), mb = Number(m.ggKeptMB) || 0;
  kept.textContent = mb > 0 ? kept.dataset.kept.replace("{n}", (mb / 1000).toFixed(1)) : kept.dataset.none;
  ggButtons(false);
  // The words for the kit are in the page (index.html), not here.
  $("ggkit").textContent = S.ggKit === "other" ? $("ggkit").dataset.update : $("ggkit").dataset.get + (m.ggKitMB ? t(" (downloads %@ MB)", m.ggKitMB) : "");
  $("ggkitr").textContent = S.ggKit === "current" ? $("ggkitr").dataset.current : S.ggKit === "other" ? $("ggkitr").dataset.other : "";
  if (m.goldenGate && !S.ggReady && !$("ggt").textContent) $("ggt").textContent = OS_FROM.includes(m.major) ? $("ggt").dataset.need : $("ggt").dataset.from;
  $("steps").hidden = true;
  // the reasons above the first two are all about the NVIDIA driver; the first two rule out Golden Gate as well
  const nvOnly = !!why && m.arch === "x86_64" && !m.translated && OS_OK.includes(m.major);
  if (why && nvOnly && S.ggReady) {
    // the same verdict the Golden Gate card uses (ggWhy above): a Mac it accepts never gets the refusal banner
    $("verdict").innerHTML = `<p class="warn">${esc(V.noNvidiaGg)}</p><p>${why}</p>`;
    return;
  }
  // On the kit's macOS the install is the kit's update of the whole Mac (Intel, AMD and NVIDIA graphics alike), not the NVIDIA
  // driver: a Mac with no supported NVIDIA card, or one whose driver already runs, still gets the steps. Beta 8 and 9
  // hid them in both cases, so the in-app update to a new beta never showed (issue 47).
  const kit27 = m.major === 27 && m.arch === "x86_64" && !m.translated && !!m.goldenGate;
  if (why && !kit27) { $("verdict").innerHTML = `<p class="bad">${h("Liberator can't be used here.")}</p><p>${why}</p>`; return; }
  // On a starting system the driver there belongs to the other app; this one only makes the move.
  if (OS_FROM.includes(m.major)) {
    $("verdict").innerHTML = `<p class="good">${esc(V.ready)}</p>` + (on ? "" : `<p>${esc(V.driverHere)}</p>`);
    return;
  }

  // All four kexts loaded with no NVIDIA Metal device is not "not running": on a laptop whose built-in screen is wired to
  // the processor graphics (no MUX switch) the card draws only its own outputs. Telling that user to restart sent them
  // round in circles (1401 #98).
  $("verdict").innerHTML = why ? `<p class="warn">${esc(V.update27)}</p><p>${why}</p>`
    : on ? `<p class="good">${esc(V.on27)}</p>`
    : m.kexts >= 4 ? `<p class="warn">${esc(V.loaded27)}</p><p>${esc(V.noMux)}</p>` : `<p class="warn">${esc(V.off27)}</p>`;
  // The driver steps: on the new system the install is the kit's own, so there is no package to get. The app refuses
  // the install with its reason when the kit is not on this Mac.
  S.kit = !!m.goldenGate;
  $("steps").hidden = !S.kit;
  $("s1t").textContent = $("s1t").dataset.kit; step(1, "done");
  $("dry").disabled = !S.kit;
  goState();
  if (!S.previewed) step(2, "now");
}

// A greyed-out button with no reason sent users to Discord ("Install Driver is greyed out, what do I do"): the
// button says which step comes first.
function goState() {
  $("go").disabled = !S.kit || !S.previewed;
  $("go").textContent = !S.previewed ? t("Install the driver (press Show me the changes first)") : t("Install the driver");
  $("go").title = !S.previewed ? t("Step 2 lists every change first; then this button turns on.") : "";
}

function logLine(l) {
  const kind = l.split(" ")[0], detail = l.slice(kind.length + 1);
  const message = operationText(detail.trimStart()), rest = esc(message);
  const cls = { STEP: "s", CHANGE: "c", OK: "k", STOP: "x", RESULT: "s" }[kind];
  const txt = kind === "STEP" ? "== " + rest : kind === "CHANGE" ? h("will change: %@", message) : kind === "OK" ? h("ok  %@", message) : kind === "STOP" ? h("STOPPED: %@", message) : kind === "NOTE" ? "    " + rest : kind === "RESULT" ? (detail === "ok" ? h("done.") : h("stopped - nothing after the red line was changed.")) : esc(operationText(l));
  $("log").insertAdjacentHTML("beforeend", (cls ? `<span class="${cls}">${txt}</span>` : txt) + "\n");
  $("log").scrollTop = $("log").scrollHeight;
  const m = l.match(/^NOTE candidate (\S+)/);
  if (m) { $("efirow").hidden = false; if (![...$("efi").options].some((o) => o.value === m[1])) $("efi").insertAdjacentHTML("beforeend", `<option value="${esc(m[1])}">${esc(m[1])}</option>`); }
}

const NM = {
  on({ event, data }) {
    if (event === "scan") render(data);
    if (event === "lines") data.forEach(logLine);
    // A privileged run streams complete lines before replacing them with the final log.
    if (event === "live") { $("logwrap").hidden = false; data.forEach(logLine); }
    if (event === "liveclear") { $("log").textContent = ""; $("runstat").textContent = ""; }
    if (event === "livestat") {
      const duration = (seconds) => seconds >= 60 ? t("%@ min %@ s", Math.floor(seconds / 60), seconds % 60) : t("%@ s", seconds);
      $("runstat").textContent = data.quiet >= 30
        ? t("Running for %@. Still working. The last log line was %@ ago. Some steps take minutes between log lines.", duration(data.secs), duration(data.quiet))
        : t("Running for %@.", duration(data.secs));
    }
    if (event === "ggprogress") $("ggt").textContent = operationText(data.replace(/^NOTE +/, ""));
    if (event === "ggbar") ggBar(data.pct, data.text);
    if (event === "dl") {
      if (data.state === "progress") {
        // Update driver shows its own line; without this the progress went to step 1 and the update looked stuck.
        const mb = (n) => (n / 1048576).toFixed(1);
        const progress = data.total > 0 ? t("%@% (%@ of %@ MB)", Math.floor((100 * data.done) / data.total), mb(data.done), mb(data.total)) : `${mb(data.done)} MB`;
        if (S.driverUpdate) $("updr").textContent = t("Downloading the newest driver: %@", progress);
      }
      if (data.state === "start") ["updchk", "upddrv"].forEach((b) => ($(b).disabled = true));
      if (data.state === "error" || data.state === "done") ["updchk", "upddrv"].forEach((b) => ($(b).disabled = false));
      if (data.state === "error") {
        if (S.driverUpdate) { S.driverUpdate = false; $("updr").innerHTML = `<span class="bad">${h(data.why)}</span>`; }
      }
      if (data.state === "done") {
        if (S.driverUpdate) { $("updr").textContent = t("Download checked. Installing the driver..."); $("upddrv").disabled = true; }
        post({ act: "scan" });
      }
    }
    if (event === "upd") {
      if (data.state === "error") { $("updr").innerHTML = `<span class="bad">${h(data.why)}</span>`; $("upddrv").hidden = true; }
      if (data.state === "checked") {
        const kind = data.prerelease ? t("early release") : t("release");
        $("updr").innerHTML = !data.installed
          ? h("Liberator could not tell which driver version is installed. The newest %@ is %@; updating to it is safe either way.", kind, data.latest)
          : data.newer ? h("Installed %@, newest %@ %@ - ready to update.", data.installed, kind, data.latest) : h("Installed %@, you have the newest driver (%@).", data.installed, data.latest);
        // A driver release is for the starting systems, and those belong to the other app: it is named, never installed here.
        const offer = data.newer && !(S.mac && OS_FROM.includes(S.mac.major));
        $("upddrv").hidden = !offer;
        $("upddrv").disabled = !offer;
        if (data.app) $("updr").innerHTML += data.appNewer ? h(" App %@ -> %@ is ready.", data.appHave, data.app) : h(" The app (%@) is up to date.", data.appHave);
        $("updapp").hidden = !data.appNewer;
        $("updapp").disabled = !data.appNewer;
      }
    }
    if (event === "appupd") {
      if (data.state === "error") { $("updapp").disabled = false; $("updr").innerHTML = `<span class="bad">${h(data.why)}</span>`; }
      if (data.state === "start") $("updr").textContent = t("Downloading Liberator %@...", data.version);
      if (data.state === "restarting") $("updr").textContent = t("Liberator %@ checked - restarting into it...", data.version);
    }
    if (event === "run") {
      const busy = data.state === "start";
      ["dry", "go", "rm", "updchk", "upddrv", "gkbannergo", "csbannergo", "csoff"].forEach((b) => ($(b).disabled = busy));
      ggButtons(busy);
      if (busy) { $("logwrap").hidden = false; $("log").textContent = ""; return; }
      if (data.why) { $("logwrap").hidden = false; logLine(t(data.why)); }
      if (data.state === "cancelled") {
        if (S.driverUpdate) { S.driverUpdate = false; $("updr").textContent = t("Driver update cancelled."); }
        logLine("NOTE cancelled - nothing was changed"); post({ act: "scan" }); return;
      }
      if (S.driverUpdate && data.mode === "install") {
        S.driverUpdate = false;
        if (data.ok) {
          $("updr").textContent = t("Driver installed. Restart to load it.");
          $("upddrv").hidden = true;
          $("upddrv").disabled = true;
        } else { $("updr").textContent = t("Driver update stopped. Review the setup log below."); }
      }
      if (data.mode === "dry" && data.ok) { S.previewed = true; step(2, "done"); step(3, "now"); }
      if (data.mode === "install" && data.ok) { S.installed = true; step(3, "done"); step(4, "now"); $("rs").disabled = false; }
      if (data.mode === "goldengate" && data.ok && !$("ggbar").hidden) ggBar(100, t("100%  Done"));
      if (data.mode === "goldengate") $("ggt").textContent = data.ok ? GG_DONE[S.ggStep] || (S.ggStep === "kit" ? $("ggkit").dataset.done : S.ggStep === "all" ? $("ggprep").dataset.done : t("Done.")) : t("Stopped. Review the setup log above.");
      post({ act: "scan" });
    }
  },
};
window.NM = NM;

$("cfgpick").onclick = () => post({ act: "pickconfig" });
const efi = () => ($("efirow").hidden ? "auto" : $("efi").value);
$("efi").onchange = () => {
  S.previewed = false;
  goState();
  step(2, "now"); step(3, "waiting");
};
// The Golden Gate bar: one percentage for the whole run and one line under it, both worked out by the app from the
// progress lines of the scripts. It never moves back; a new run starts it again.
function ggBar(pct, text) {
  if (pct === null) { S.ggPct = 0; $("ggbar").hidden = $("ggbart").hidden = true; return; }
  S.ggPct = Math.max(S.ggPct || 0, Math.min(100, pct | 0));
  $("ggbar").hidden = $("ggbart").hidden = false;
  $("ggbarf").style.width = S.ggPct + "%";
  $("ggbar").setAttribute("aria-valuenow", S.ggPct);
  $("ggbart").textContent = text;
}
const GG_BUTTONS = ["ggprep", "ggkc", "gginst", "ggfin", "ggact", "ggcancel", "ggrm", "ggclr", "ggdoff", "ggdon"];
const GG_NO_KIT = ["ggcancel", "ggrm", "ggclr"];
// The forward steps need this build's kit on the Mac; getting the kit, cancelling, removing and clearing do not.
function ggButtons(busy) {
  GG_BUTTONS.forEach((b) => ($(b).disabled = busy || !S.ggReady || (b === "ggprep" ? S.ggKit === "none" : !GG_NO_KIT.includes(b) && S.ggKit !== "current")));
  ["ggkit", "ggkitf"].forEach((b) => ($(b).disabled = busy || !S.ggReady || S.ggKit === "none" || S.ggKit === "current"));
}
const GG_DONE = {
  prepare: t("Staged. This Mac still starts the same way. Next: make the kernel collections."),
  installer: t("The new system is on its own volumes. Next: set it up, before its first start."),
  collections: t("The kernel collections are made. Next: install the new system."),
  finish: t("The new system is set up. Next: start from the new startup files."),
  activate: t("This Mac now starts from the new startup files; the old ones are kept. Restart and choose the new volume."),
  cancel: t("Golden Gate cancelled: the startup files are as they were."),
  remove: t("The new system is removed and the startup files are as they were. The downloads are kept."),
  "clear-downloads": t("The downloads are cleared."),
  "drivers-off": t("The unproven drivers are off for the new system. Restart and choose it; then press Send logs so the driver can be fixed."),
  "drivers-on": t("The drivers are on for the new system again."),
};
// "Prepare for Golden Gate" is the whole move in one run (step "all"); the single steps keep their handlers but the
// page does not show their buttons.
[["ggprep", "all"], ["gginst", "installer"], ["ggkc", "collections"], ["ggfin", "finish"], ["ggact", "activate"], ["ggcancel", "cancel"], ["ggrm", "remove"], ["ggclr", "clear-downloads"], ["ggdoff", "drivers-off"], ["ggdon", "drivers-on"]].forEach(([id, step]) => {
  $(id).onclick = () => { S.ggStep = step; $("ggt").textContent = ""; ggBar(null); post({ act: "goldengate", step, efi: efi(), bringAccount: !$("ggnew").checked, sizeGB: Number($("ggsize").value) || 0 }); };
});
[["ggkit", false], ["ggkitf", true]].forEach(([id, file]) => {
  $(id).onclick = () => { S.ggStep = "kit"; $("ggt").textContent = ""; ggBar(null); post({ act: "goldengate", step: "kit", file, efi: efi() }); };
});
$("updchk").onclick = () => { $("updr").textContent = t("Checking..."); post({ act: "checkUpdate" }); };
$("updapp").onclick = () => { $("updapp").disabled = true; post({ act: "updateApp" }); };
$("upddrv").onclick = () => { S.driverUpdate = true; $("upddrv").disabled = true; $("updr").textContent = t("Downloading the newest driver..."); post({ act: "updateDriver", efi: efi() }); };
$("ocg").onclick = (e) => { e.preventDefault(); post({ act: "open", url: "https://dortania.github.io/OpenCore-Install-Guide/" }); };
$("dry").onclick = () => post({ act: "run", mode: "dry", pkg: "", efi: efi() });
$("go").onclick = () => post({ act: "run", mode: "install", pkg: "", efi: efi() });
$("rm").onclick = () => { if (confirm(t("Remove the NullMoth driver and put your OpenCore config back the way it was?"))) post({ act: "run", mode: "remove", pkg: "", efi: efi() }); };
$("rs").onclick = () => post({ act: "restart" });
$("vbon").onclick = () => post({ act: "verbose", on: true, efi: efi() });
$("vboff").onclick = () => post({ act: "verbose", on: false, efi: efi() });
$("blon").onclick = () => post({ act: "backlight", on: true, efi: efi() });
$("bloff").onclick = () => post({ act: "backlight", on: false, efi: efi() });
$("hdon").onclick = () => post({ act: "hidpi", on: true, efi: efi() });
$("hdoff").onclick = () => post({ act: "hidpi", on: false, efi: efi() });
$("earlyon").onclick = () => post({ act: "early", on: true });
$("earlyoff").onclick = () => post({ act: "early", on: false });
post({ act: "early" });
$("efichk").onclick = () => { $("efichk").disabled = true; $("efichkr").textContent = t("Reading the EFI..."); $("efiout").textContent = ""; post({ act: "checkEfi" }); };
$("tccg").onclick = () => { $("tccr").textContent = t("Pick the app..."); post({ act: "tccGrant" }); };
$("settings").onclick = () => post({ act: "settings" });
$("hybcopy").onclick = () => post({ act: "hybrid", level: "copy", pkg: S.pkg || "", efi: efi() });
$("hybimport").onclick = () => post({ act: "hybrid", level: "import", pkg: S.pkg || "", efi: efi() });
$("hyboff").onclick = () => post({ act: "hybrid", level: "off", efi: efi() });
// Select all and Deselect all only tick and untick; nothing changes until Apply
for (const [id, on] of [["expall", true], ["expnone", false]]) $(id).onclick = () => { for (const c of document.querySelectorAll(".expitem")) c.checked = on; };
$("expapply").onclick = () => post({ act: "experimental", items: Array.from(document.querySelectorAll(".expitem")).filter((c) => c.checked).map((c) => c.dataset.id), efi: efi() });
$("boston").onclick = () => post({ act: "gpuboost", op: "on", pkg: S.pkg || "", efi: efi() });
$("bostoff").onclick = () => post({ act: "gpuboost", op: "off", efi: efi() });
$("bostrm").onclick = () => post({ act: "gpuboost", op: "remove", efi: efi() });
$("bostat").onclick = () => post({ act: "gpuboost", op: "status" });
const ryNum = (id) => Number($(id).value);
$("ryzon").onclick = () => post({ act: "ryzenpower", on: true, stapm: ryNum("ryst"), slow: ryNum("rysl"), fast: ryNum("ryfa"), temp: ryNum("rytm"), pkg: S.pkg || "", efi: efi() });
$("ryzstat").onclick = () => post({ act: "ryzenpower", status: true, efi: efi() });
$("ryzoff").onclick = () => post({ act: "ryzenpower", on: false, efi: efi() });
$("armon").onclick = () => { $("armon").disabled = true; post({ act: "arm", op: "on" }); };
$("armoff").onclick = () => post({ act: "arm", op: "off" });
$("armreqon").onclick = () => { $("armreq").hidden = true; $("armon").disabled = true; post({ act: "arm", op: "on", from: "windows" }); };
$("armreqno").onclick = (e) => { e.preventDefault(); $("armreq").hidden = true; post({ act: "arm", op: "notNow" }); };
$("armchk").onclick = () => post({ act: "arm", op: "check" });
$("armclt").onclick = () => post({ act: "arm", op: "clt" });
$("armtr").onclick = () => { $("armtr").disabled = true; post({ act: "arm", op: "translate" }); };
$("armbrewgo").onclick = () => { $("armbrewgo").disabled = true; post({ act: "arm", op: "brew", pick: $("armbrewpick").value, primary: $("armbrewprim").value }); };
$("armcancel").onclick = () => { $("armcancel").disabled = true; $("armmsg").textContent = t("Cancelling..."); post({ act: "arm", op: "cancel" }); };
$("armapps").onclick = (e) => {
  const b = e.target.closest("button[data-op]");
  if (b) post({ act: "arm", op: b.dataset.op, name: b.dataset.name, path: b.dataset.path });
};
post({ act: "arm", op: "status" });
$("gmon").onclick = () => { $("gmon").disabled = true; $("gmr").textContent = t("Waiting for your Mac password..."); post({ act: "gm", op: "on" }); };
$("gmoff").onclick = () => { $("gmoff").disabled = true; $("gmr").textContent = t("Waiting for your Mac password..."); post({ act: "gm", op: "off" }); };
post({ act: "gm", op: "status" });
$("gpumap").onclick = () => { $("gpumap").disabled = true; $("gpumapr").textContent = t("Starting..."); post({ act: "gpumap" }); };
$("priv").onclick = (e) => { e.preventDefault(); post({ act: "privacy" }); };
$("logs").onclick = (e) => { e.preventDefault(); post({ act: "logs" }); };
$("src").onclick = (e) => { e.preventDefault(); post({ act: "open", url: "https://github.com/nullmoth/nvidia-macos-driver" }); };
post({ act: "scan" });

document.querySelectorAll(".tab").forEach((b) => (b.onclick = () => {
  document.querySelectorAll(".tab").forEach((x) => x.classList.toggle("on", x === b));
  ["drv", "efi", "tools", "usb", "crash"].forEach((t) => ($("t-" + t).hidden = t !== b.dataset.t));
  $("ttl").textContent = "Liberator ZH — " + b.dataset.title;
  if (b.dataset.t !== "usb") post({ act: "usbStop" });
}));
// Light or dark: the switch in the title bar, remembered on this Mac; until it is used, the system's setting decides.
// Storage can be unavailable; the switch still works for the session.
function setTheme(light) {
  $("desk").classList.toggle("light", light);
  try { localStorage.setItem("theme", light ? "light" : "dark"); } catch (e) { /* the switch still works this session */ }
}
(() => {
  let saved = null;
  try { saved = localStorage.getItem("theme"); } catch (e) { /* no stored choice */ }
  const prefersLight = typeof window.matchMedia === "function" && window.matchMedia("(prefers-color-scheme: light)").matches;
  $("desk").classList.toggle("light", saved ? saved === "light" : prefersLight);
})();
$("theme").onclick = () => setTheme(!$("desk").classList.contains("light"));
$("efimount").onclick = () => { $("efimount").disabled = true; $("efimountr").textContent = t("Finding the EFI..."); post({ act: "mountEfi" }); };
const CONN = [[0, "USB 2 Type-A"], [3, "USB 3 Type-A"], [9, "USB-C (flips)"], [10, "USB-C (one way)"], [255, "Inside the case"]];
function usbConnectorDefault(port) {
  if (port.connectorKnown === true && CONN.some(([value]) => value === port.connector)) return port.connector;
  return port.usb3 ? 3 : 0;
}
const U = { ctrls: [], seen: {}, pick: {}, off: new Set(), last: "" };
function usbRender() {
  let markup = "";
  for (const c of U.ctrls) {
    const name = c.key || c.controller, seen = new Set(U.seen[name] || []);
    const n = Object.keys(U.pick[name] || {}).length;
    markup += `<table class="pc ports" border="1" cellspacing="2" cellpadding="3"><caption>${h("Controller %@", c.controller)} (${esc(c.vendor)}:${esc(c.device)}) &mdash; <span class="${n > 15 ? "bad" : ""}">${h("%@ of 15 picked", n)}</span></caption><tr><th>${h("Use")}</th><th>${h("Port")}</th><th>${h("Seen")}</th><th>${h("Plug")}</th><th>${h("Device now")}</th></tr>`;
    for (const p of c.ports) {
      const on = seen.has(p.name), pk = (U.pick[name] || {})[p.name];
      const def = usbConnectorDefault(p);
      markup += `<tr><td><input type="checkbox" data-c="${esc(name)}" data-p="${esc(p.name)}" ${pk !== undefined ? "checked" : ""}></td><td>${esc(p.name)}${p.usb3 ? " (USB 3)" : ""}</td><td class="${on ? "on" : "off"}">${on ? h("yes") : h("no")}</td>` +
        `<td><select data-c="${esc(name)}" data-p="${esc(p.name)}">${CONN.map(([v, label]) => `<option value="${v}" ${(pk ?? def) === v ? "selected" : ""}>${h(label)}</option>`).join("")}</select></td><td>${esc((p.devices || []).join(", "))}</td></tr>`;
    }
    markup += "</table>";
  }
  $("ports").innerHTML = markup;
  $("ports").querySelectorAll("input").forEach((i) => (i.onchange = () => {
    const c = i.dataset.c, p = i.dataset.p; U.pick[c] = U.pick[c] || {};
    if (i.checked) { U.off.delete(c + "/" + p); U.pick[c][p] = +i.closest("tr").querySelector("select").value; } else { U.off.add(c + "/" + p); delete U.pick[c][p]; }
    usbRender();
  }));
  $("ports").querySelectorAll("select").forEach((s) => (s.onchange = () => {
    const c = s.dataset.c, p = s.dataset.p; U.pick[c] = U.pick[c] || {};
    // choosing a plug type is choosing the port: an unticked row is ticked with that type rather than reset on redraw
    U.off.delete(c + "/" + p); U.pick[c][p] = +s.value; usbRender();
  }));
}
$("uw").onclick = () => { U.pick = {}; U.off = new Set(); U.last = ""; post({ act: "usbStart" }); $("uw").textContent = t("Watching..."); $("uw").disabled = true; };
$("uwr").onclick = () => { $("uerr").textContent = ""; post({ act: "usbStop" }); post({ act: "usbWrite", sel: U.pick, efi: efi() }); };
$("mk").onclick = () => post({ act: "crashReport" });
$("cf").onclick = () => post({ act: "open", url: "https://buymeacoffee.com/nullmoth" });
// every project Liberator is built on or downloads, with its author and licence
$("cr").onclick = () => post({ act: "open", url: "https://github.com/nullmoth/1401/blob/main/NOTICE.md" });
$("sl").onclick = () => { $("sl").disabled = true; $("slr").textContent = t("Collecting and sending..."); post({ act: "sendLogs" }); };
$("clr").onclick = () => { $("clr").disabled = true; post({ act: "clearReports" }); };
$("fl").onclick = () => { $("sl").disabled = true; $("fl").disabled = true; $("slr").textContent = t("Recording the display for 20 seconds, then sending..."); post({ act: "sendLogs", sample: "flicker" }); };
$("od").onclick = () => post({ act: "optionalDiagnostics" });
$("dr").onclick = () => post({ act: "importDiagnosticReceipt" });
$("up").onclick = () => post({ act: "open", url: "https://nullmothsystems.com/#send" });
$("xeon").onclick = () => post({ act: "xe", on: true, efi: efi() });
$("xeoff").onclick = () => post({ act: "xe", on: false, efi: efi() });
$("r4on").onclick = () => post({ act: "rdna4", on: true, efi: efi() });
$("r4off").onclick = () => post({ act: "rdna4", on: false, efi: efi() });
$("gkon").onclick = () => gpuKit && post({ act: "gpukit", kit: gpuKit, on: true, efi: efi() });
$("gkbannergo").onclick = () => gpuKit && post({ act: "gpukit", kit: gpuKit, on: true, efi: efi() });
$("csbannergo").onclick = () => post({ act: "codesign", on: true, efi: efi() });
$("csoff").onclick = () => post({ act: "codesign", on: false, efi: efi() });
$("gkoff").onclick = () => gpuKit && post({ act: "gpukit", kit: gpuKit, on: false, efi: efi() });
$("ytget").onclick = () => { $("ytr").textContent = t("Downloading from the author..."); post({ act: "yt6801", op: "get" }); };
$("ytcheck").onclick = () => post({ act: "yt6801", op: "check" });
$("itlon").onclick = () => post({ act: "itlwm", on: true, efi: efi() });
$("itloff").onclick = () => post({ act: "itlwm", on: false, efi: efi() });
const prevOn = NM.on;
NM.on = (m) => {
  if (m.event === "diagnosticsStatus") { $("odr").textContent = t(m.data.text); return; }
  if (m.event === "diagnosticReceipt") { $("drr").textContent = t(m.data.text); return; }
  if (m.event === "usb") {
    // The scan reports every second. Rebuilding the table each time closed a plug-type list while it was open and put
    // back the default plug on rows not yet ticked, so choices looked like they changed by themselves (chat).
    // The table is rebuilt only when the controllers, their devices or the ports seen have changed.
    const snap = JSON.stringify([m.data.controllers, m.data.seen]);
    if (snap === U.last) return;
    U.last = snap;
    U.ctrls = m.data.controllers; U.seen = m.data.seen;
    for (const c of U.ctrls) {   // a port that has been seen is ticked automatically, with its default plug type
      const key = c.key || c.controller;
      U.pick[key] = U.pick[key] || {};
      for (const p of c.ports) if ((U.seen[key] || []).includes(p.name) && !(p.name in U.pick[key]) && !U.off.has(key + "/" + p.name)) U.pick[key][p.name] = usbConnectorDefault(p);
    }
    usbRender(); return;
  }
  if (m.event === "yt6801") { $("ytr").textContent = t(m.data.text); return; }
  if (m.event === "usbErr") { $("uerr").textContent = t(m.data); return; }
  if (m.event === "early") {
    $("earlyr").textContent = m.data.on ? t("On: new drivers reach this Mac first, before they are offered to everyone.") : t("Off: this Mac gets releases once they have held up for everyone who went first.");
    $("earlyon").hidden = m.data.on; $("earlyoff").hidden = !m.data.on;
    return;
  }
  if (m.event === "logsStatus") { $("slr").textContent = t(m.data.text); return; }
  if (m.event === "efiCheck") {
    const d = m.data;
    $("efichk").disabled = false;
    $("efiout").textContent = "";
    if (d.cancelled) { $("efichkr").textContent = ""; return; }
    if (!d.ok) { $("efichkr").innerHTML = `<span class="warn">${h(d.why || "The check did not finish.")}</span>`; return; }
    const n = d.issues.length;
    $("efin").hidden = !n; $("efin").textContent = n;
    $("efichkr").innerHTML = n ? `<span class="warn">${h(n === 1 ? "%@ thing to change in %@" : "%@ things to change in %@", n, d.partition)}</span>`
                               : `<span class="good">${h("No problems found in %@", d.partition)}</span>`;
    // built from text nodes: the titles and steps come from the rule file, never parsed as HTML
    for (const i of d.issues) {
      const box = document.createElement("details"), sum = document.createElement("summary"), b = document.createElement("b");
      b.textContent = t(i.title); sum.appendChild(b); box.appendChild(sum);
      const what = document.createElement("p"); what.textContent = t(i.what) + (i.restart ? t(" Takes effect at the next restart.") : ""); box.appendChild(what);
      // the exact values in this Mac's config and what each must become
      if ((i.now || []).length) {
        const now = document.createElement("div"); now.className = "now";
        const lab = document.createElement("b"); lab.textContent = t("On this Mac: "); now.appendChild(lab);
        now.appendChild(document.createTextNode(i.now.join(" ")));
        box.appendChild(now);
      }
      const ol = document.createElement("ol");
      for (const s of i.steps) { const li = document.createElement("li"); li.textContent = t(s); ol.appendChild(li); }
      box.appendChild(ol);
      $("efiout").appendChild(box);
    }
    if (n) {
      const note = document.createElement("p");
      note.textContent = $("efiout").dataset.keep;
      $("efiout").appendChild(note);
    }
    return;
  }
  if (m.event === "efiMount") {
    $("efimount").disabled = false;
    $("efimountr").innerHTML = m.data.cancelled ? "" : m.data.ok ? `<span class="good">${h("Mounted %@ at %@", m.data.partition, m.data.where)}</span>`
                                                              : `<span class="warn">${h(m.data.why || "The EFI could not be mounted.")}</span>`;
    return;
  }
  if (m.event === "configPicked") {
    const o = document.createElement("option"); o.value = "config:" + m.data.path; o.textContent = t("config file: %@", m.data.path);
    $("efi").appendChild(o); $("efi").value = o.value; return;
  }
  if (m.event === "scan" && Array.isArray(m.data.experimentalOn)) for (const c of document.querySelectorAll(".expitem")) c.checked = m.data.experimentalOn.includes(c.dataset.id);
  if (m.event === "scan" && $("vmdpane")) $("vmdpane").hidden = !m.data.vmdOrRaid;
  if (m.event === "boostStatus") { $("bostr").textContent = t(m.data.text); return; }
  if (m.event === "tccStatus") { $("tccr").innerHTML = m.data.text ? `<span class="${m.data.ok ? "good" : "warn"}">${h(m.data.text)}</span>` : ""; return; }
  if (m.event === "gpumapStatus") { $("gpumapr").textContent = t(m.data.text); if (m.data.done) $("gpumap").disabled = false; return; }
  if (m.event === "reportsCleared") {
    const d = m.data;
    $("clr").disabled = false;
    $("slr").innerHTML = !d.ok ? `<span class="warn">${h(d.why || "Nothing was cleared.")}</span>`
      : `<span class="good">${h("Cleared %@ saved report(s) on this Mac.", Number(d.local) || 0)}</span> ` +
        (d.server >= 0 ? h("nullmothsystems.com deleted %@ report(s) this Mac sent.", Number(d.server))
                       : `<span class="warn">${h("nullmothsystems.com could not be reached: the reports there are replaced by your next send.")}</span>`) +
        " " + h("From now on Send logs sends only what is written after this.");
    return;
  }
  if (m.event === "logsDone") {
    const d = m.data;
    $("sl").disabled = false; $("fl").disabled = false;
    $("slr").innerHTML = d.ok ? `<span class="good">${h("Sent. Report ID %@", d.ids.join(", "))}</span>${h(" - quote it when you ask for help.")}` + (d.errors.length ? `<br><span class="warn">${h("Not sent: %@", d.errors.map((error) => t(error)).join("; "))}</span>` : "")
                              : `<span class="warn">${d.why ? h(d.why) : h("Nothing was sent: %@", (d.errors || []).map((error) => t(error)).join("; "))}</span>`;
    if (d.localPath) $("slr").innerHTML += "<br>" + h("Report files are saved locally. Open Logs to find them or retry Send logs.");
    return;
  }
  if (m.event === "arm") { armEvent(m.data); return; }
  if (m.event === "gm") { gmEvent(m.data); return; }
  if (m.event === "crashDone") { $("crr").innerHTML = m.data.ok ? `<span class="good">${h("Saved to your Desktop:")}</span> ${esc(m.data.path.split("/").pop())}` : `<span class="warn">${h(m.data.why)}</span>`; return; }
  if (m.event === "scan" && m.data.crashes) $("crr").textContent = m.data.crashes.length ? t("%@ crash file(s) on this Mac name the driver.", m.data.crashes.length) : t("No crash that names the driver is on this Mac.");
  if (m.event === "scan" && m.data.itlwmNeedsHeliPort) {
    setTimeout(() => $("verdict").insertAdjacentHTML("beforeend", `<p class="warn">${h("Wi-Fi: this Mac's Intel Wi-Fi runs on itlwm, which joins networks through its own app, HeliPort, not the Wi-Fi menu. Download HeliPort from github.com/OpenIntelWireless/HeliPort/releases, move it to Applications, open it, and pick your network there. To start it with the Mac, turn on Launch at Login in its menu.")}</p>`), 0);
  }
  // 2.7.1: shown for every Mac started with -nvoff, not only ones with an install record. 10 of 34 "driver did not come
  // up" reports on 2.7 were parked this way with no way back on screen; setup finds the booted OpenCore partition itself.
  if (m.event === "scan" && m.data.autologinByApp && $("autologin")) {
    $("autologin").hidden = false;
    $("autologinoff").onclick = () => post({ act: "autologinoff" });
  }
  if (m.event === "scan" && m.data.safemode) {
    setTimeout(() => {
      $("verdict").insertAdjacentHTML("afterbegin", `<p class="warn">${h("This Mac started with the NVIDIA driver switched off: -nvoff is in the boot arguments. 1401 puts it there while macOS updates, and some people add it after a black screen. If you prepared for the macOS 26 update, update macOS now from System Settings and the driver comes back by itself after it. To turn the driver back on without updating, or if it stayed off after the update, click Turn the driver on, then restart. If the screen went black with the driver on, send the logs first (Send logs to NullMoth, below). To take the driver out for good, click Remove the driver below.")}</p><p class="row"><button type="button" class="b go" id="nvon">${h("Turn the driver on")}</button></p>`);
      $("nvon").onclick = () => { $("nvon").disabled = true; post({ act: "osupdate", cancel: true, efi: efi() }); };
    }, 0);
  }
  prevOn(m);
};
window.NM = NM;
if (localization?.language.startsWith("zh-")) observeChineseProse(document.querySelector(".content"));
