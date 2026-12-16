const check = (condition, message) => { if (!condition) throw Error(message); };
const chinese = document.documentElement.lang.startsWith("zh-");
const layout = text => {
  const sample = document.createElement("div");
  sample.style.position = "absolute";
  sample.style.width = "450px";
  sample.style.top = "80px";
  document.querySelector(".desk").appendChild(sample);
  sample.textContent = text;
  wrapChineseProse(sample, new RegExp(technicalUnits.map(pattern => pattern.source).join("|"), "gu"));
  return sample;
};
const rowTop = el => Math.round(el.getBoundingClientRect().top);
if (chinese) {
  const font = document.documentElement.lang === "zh-Hans" ? "PingFang SC" : "PingFang TC";
  for (const selector of [".desk", "h1", ".nav", ".sh", ".b", "select"]) {
    check(getComputedStyle(document.querySelector(selector)).fontFamily.includes(font), "Chinese font missing: " + selector);
  }
  check(getComputedStyle(document.querySelector("#log")).fontFamily.includes("Menlo"), "the log must retain a monospace font");
  const sample = layout("設備已就緒。請繼續。");
  const [first, second] = sample.querySelectorAll(":scope > .sentence");
  check(rowTop(first) === rowTop(second), "short sentences should fit together");
  const widest = Math.max(first.getBoundingClientRect().width, second.getBoundingClientRect().width);
  sample.style.width = (Math.ceil(widest) + 1) + "px";
  check(rowTop(first) < rowTop(second), "second sentence should move as a unit");
  check(first.getBoundingClientRect().height === second.getBoundingClientRect().height, "neither fitted sentence may split");
  sample.remove();
  const copy = "如果可用空間不足，請保留 2048 MB，再使用 2.9.102 查看 /Library/A/B/status.json。請檢查 x86_64 和 Wi-Fi。";
  const long = layout(copy);
  long.style.width = "155px";
  const clauses = [...long.querySelectorAll(".phrase")];
  check(clauses.length >= 3 && rowTop(clauses[0]) < rowTop(clauses.at(-1)), "long sentence must wrap by clause");
  for (const unit of ["2048 MB", "2.9.102", "/Library/A/B/status.json", "x86_64", "Wi-Fi"]) {
    check([...long.querySelectorAll(".text-unit")].some(el => el.textContent === unit), "technical unit split: " + unit);
  }
  check(long.textContent === copy, "rendered text must remain copyable in full");
  long.remove();
  const updates = document.querySelector("#t-drv .pair [data-l10n-rich]");
  const br = updates.querySelector(":scope > br");
  const nextText = document.documentElement.lang === "zh-Hans" ? "遇到问题时请发送日志。" : "遇到問題時請發送記錄。";
  check(br && br.nextElementSibling.textContent === nextText, "explicit early update line missing");
  check(rowTop(br.previousElementSibling) < rowTop(br.nextElementSibling), "early update sentence kept on same row");
  check(rowTop(updates.firstElementChild) === rowTop(br.previousElementSibling), "intro of early updates must fit on the first visual line");
} else {
  check(!document.querySelector(".chinese-prose") && document.querySelector("h1").textContent === "Your Mac, mapped", "English fallback layout");
}
const machine = {version:"0.12.0",macos:"26.7.4",major:26,arch:"x86_64",gpus:[{name:"NVIDIA GeForce RTX 3080",vendor:"10DE",supported:true,tested:false}],
  yt6801:true,hwModel:"MacPro6,1",
  kexts:4,metal:["NVIDIA GeForce RTX 3080","Intel UHD Graphics 770"],files:true,opencore:"DBG-108-2026-11-18",installedDriverVersion:"2.9.102",goldenGate:true,ggKit:"current",ggKeptMB:27000,packages:[]};
NM.on({event:"scan", data:machine});
const path = "/Library/Logs/NullMoth/" + ("測試路徑-very-long-segment/".repeat(14)) + "status.json";
const why = "無法下載更新，請檢查快取檔案 " + path + "，確認空間後再試一次。";
NM.on({event:"upd", data:{state:"error",why}});
await new Promise(resolve => setTimeout(resolve, 0));
const error = document.querySelector("#updr");
check(error.textContent === why, "dynamic error changed or truncated");
if (chinese) {
  check(error.querySelector(".sentence"), "dynamic error not laid out");
  const device = [...document.querySelectorAll("#mac .tech-value")].find(el=>el.textContent === "NVIDIA GeForce RTX 3080");
  check(device && device.getBoundingClientRect().width > 0, "dynamic device model missing");
  check(document.querySelector("#mac").textContent.includes(t("runs the newest macOS to the desktop (measured)")), "the model verdict is not localized");
}
const content = document.querySelector(".content");
for (const tab of document.querySelectorAll(".tab")) {
  tab.click();
  check(!document.getElementById("t-" + tab.dataset.t).hidden, "tab not shown: " + tab.dataset.t);
  const allowed = content.clientWidth + 2;
  check(content.scrollWidth <= allowed, "horizontal overflow: " + tab.dataset.t + " (" + content.scrollWidth + " > " + allowed + ")");
}
check(!document.querySelector("#ytcard").hidden && document.querySelector("#ytcard a").href.includes("MiniYv/yt6801-for-macOS"), "the Ethernet card or its source link is missing");
check(document.querySelector("#itlwmcard a").href.includes("retropineaple/ForbiddenItlwm"), "the Intel Wi-Fi source link is missing");
if (chinese) {
  check(document.querySelector("#ytcard p").textContent === t("Ethernet: Motorcomm YT6801 (the author's driver, test)"), "the Ethernet card is not localized");
  const done = document.querySelector("#ggprep").dataset.done;
  check(done.includes("FileVault") && /\p{Script=Han}/u.test(done), "the localized FileVault warning is missing");
}
document.querySelector('.tab[data-t="drv"]').click();
NM.on({event:"scan", data:{...machine, macos:"27.2", major:27, gpus:[], kexts:0, metal:[]}});
const updateVerdict = document.querySelector("#verdict");
check(!document.querySelector("#steps").hidden && !document.querySelector("#dry").disabled, "macOS 27 update steps are unavailable");
check(updateVerdict.textContent.includes(updateVerdict.dataset.update27), "macOS 27 update explanation is missing");
if (chinese) check(/\p{Script=Han}/u.test(updateVerdict.dataset.update27), "macOS 27 update explanation is not localized");

document.querySelector('.tab[data-t="crash"]').click();
const clear = document.querySelector("#clr");
const status = document.querySelector("#slr");
clear.click();
check(clear.disabled, "clear reports should wait for a response");
for (const result of [{ok:false}, {ok:true, local:2, server:3}, {ok:true, local:2, server:-1}]) {
  NM.on({event:"reportsCleared", data:result});
  await new Promise(resolve => setTimeout(resolve, 0));
  check(!clear.disabled, "clear reports did not restore the button");
  const expected = !result.ok ? t("Nothing was cleared.") : result.server >= 0
    ? t("nullmothsystems.com deleted %@ report(s) this Mac sent.", 3)
    : t("nullmothsystems.com could not be reached: the reports there are replaced by your next send.");
  check(status.textContent.includes(expected), "clear report outcome was not shown in full");
  if (chinese) {
    check(/\p{Script=Han}/u.test(expected) && status.querySelector(".sentence"), "clear report outcome was not localized or wrapped");
  }
  check(content.scrollWidth <= content.clientWidth + 2, "clear report outcome overflowed");
}
document.querySelector('.tab[data-t="drv"]').click();
const liveLog = document.querySelector("#logwrap");
const timer = document.querySelector("#runstat");
NM.on({event:"live", data:["NOTE Running this step."]});
check(!liveLog.hidden && document.querySelector("#log").textContent.includes("Running this step."), "live log is missing");
NM.on({event:"livestat", data:{secs:74, quiet:33}});
await new Promise(resolve => setTimeout(resolve, 0));
const expectedTime = t("Running for %@. Still working. The last log line was %@ ago. Some steps take minutes between log lines.",
  t("%@ min %@ s", 1, 14), t("%@ s", 33));
check(timer.textContent === expectedTime, "elapsed time or quiet warning is incomplete");
if (chinese) check(/\p{Script=Han}/u.test(expectedTime) && timer.querySelector(".sentence"), "live status is not localized or wrapped");
check(content.scrollWidth <= content.clientWidth + 2, "live status overflowed");
const arcSource = "the ArcXe driver for Intel Arc A-series cards that this kit carries: a community driver under the MIT licence, not written by NullMoth, tried by its authors on macOS 26 only and not run on NullMoth's own hardware. It needs the card's Resizable BAR off, or OpenCore's Booter > Quirks > ResizeAppleGpuBars set to 0, and Kernel > Quirks > DisableIoMapper on, which this app does not set. Send the logs if macOS 27 does not reach the desktop";
const arcStatus = "graphics path: apple (" + arcSource + ")";
check(arcStatus.length > 300, "the fixture must exercise a long graphics status");
NM.on({event:"ggprogress", data:"NOTE " + arcStatus});
await new Promise(resolve => setTimeout(resolve, 0));
const statusText = document.querySelector("#ggt").textContent;
check(statusText.includes(t(arcSource)) && statusText.includes("DisableIoMapper"), "the complete Arc caveat and settings must remain visible");
if (chinese) check(t(arcSource) !== arcSource && /\p{Script=Han}/u.test(statusText), "the graphics caveat is not localized");
check(content.scrollWidth <= content.clientWidth + 2, "graphics status overflowed");
NM.on({event:"liveclear", data:true});
check(!timer.textContent && !document.querySelector("#log").textContent, "final log did not clear the live state");
return {locale:document.documentElement.lang, width:innerWidth, ok:true};
