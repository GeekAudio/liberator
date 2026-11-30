const check = (condition, message) => { if (!condition) throw Error(message); };
const lang = document.documentElement.lang, chinese = lang.startsWith("zh-");
const fixture = testDriverSettings.settings.map(s => ({...s, valueMap: s.values, current: "default"}));
const readOnly = {settings: fixture, gpus: [], displays: ["Display 1", "Display 2"], bootArgsSafe: false};
NMS.on({event: "load", data: readOnly});
check(document.querySelector("#s-hdr button").disabled, "unsafe boot arguments must keep HDR read-only");
check(document.querySelector("#warn").textContent === t("The current boot arguments hold characters this panel will not rewrite, so display settings are read-only here."), "read-only warning missing");
NMS.on({event: "load", data: {...readOnly, bootArgsSafe: true}});
const hdr = document.querySelector("#s-hdr");
check(!hdr.querySelector("button").disabled && document.querySelector("#warn").textContent === "", "editable state not restored");
hdr.querySelector("select").value = "on";
hdr.querySelector("button").click();
const card = document.querySelector("#s-card");
const add = [...card.querySelectorAll("button")].find(el => el.textContent === t("Add an application"));
add.click();
check(card.querySelector('input[type="text"]'), "card rule editor did not add a row");
const message = chinese ? "無法更改顯示設定，請檢查「開機參數」中的內容後再試一次。" + "目前數值和原有設定都會保留。".repeat(8)
    : "The setting was not changed. Check the boot arguments and try again.".repeat(8);
NMS.on({event: "result", data: {id: "hdr", ok: false, message}});
await new Promise(resolve => setTimeout(resolve, 0));
const result = hdr.querySelector(".msg");
check(result.textContent === message, "result message was truncated");
for (const el of document.querySelectorAll(".h, .msg, .controls")) {
  check(el.scrollWidth <= el.clientWidth + 2, "clipped settings content: " + el.textContent);
}
check(document.documentElement.scrollWidth <= innerWidth + 2, "settings page overflows");
if (chinese) {
  check(document.title === (lang === "zh-Hans" ? "驱动设置" : "驅動設定") || document.title === "驅動設置", "settings title missing");
  check(result.querySelector(".sentence"), "dynamic result not laid out");
}
return {locale: lang, width: innerWidth, page: "settings", ok: true};
