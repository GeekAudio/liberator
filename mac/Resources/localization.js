"use strict";

const localization = window.liberatorLocalization;
const strings = localization?.strings || {};
function t(source, ...values) {
  const localized = Object.hasOwn(strings, source) ? strings[source] : source;
  let index = 0;
  return values.length ? localized.replace(/%@/g, (token) => values[index++] ?? token) : localized;
}
// Translate known status lines while retaining device IDs, timings, and unfamiliar details.
function operationText(line) {
  const timeout = line.match(/^Stopped after (\d+) minutes without finishing\. The step may still be running in the background: restart this Mac before trying again\.$/);
  if (timeout) return t("Stopped after %@ minutes without finishing. The step may still be running in the background: restart this Mac before trying again.", timeout[1]);

  const device = line.match(/^(Intel graphics|NVIDIA card) ([A-Fa-f0-9]{4})( .+)$/);
  if (device) return t(device[1] + " %@" + device[3], device[2]);

  const route = line.match(/^graphics path: (nvidia|apple|test)(?: \((.+)\))?$/);
  if (!route || !localization?.language.startsWith("zh")) return t(line);
  const name = {nvidia: "NVIDIA driver", apple: "Apple graphics drivers or a kit graphics package", test: "test graphics drivers"}[route[1]];
  return t("graphics path: %@", t(name)) + (route[2] ? " " + t(route[2]) : "");
}

// Number the embedded elements so a complete sentence can be translated and
// reordered without recreating its links, emphasis, or controls.
function translateParagraph(element) {
  const slots = [];
  const source = Array.from(element.childNodes, (node) => {
    if (node.nodeType !== Node.ELEMENT_NODE) return node.textContent;
    return `{${slots.push(node)}}`;
  }).join("").replace(/\s+/g, " ").trim();
  const translated = t(source);
  if (translated === source) return;
  const parts = translated.split(/\{(\d+)\}/);
  const used = parts.filter((_, index) => index % 2 === 1).map(Number);
  if (used.length !== slots.length || new Set(used).size !== slots.length ||
      used.some((index) => index < 1 || index > slots.length)) return;
  element.replaceChildren(...parts.flatMap((part, index) => {
    if (index % 2) return [slots[Number(part) - 1]];
    return part.split("\n").flatMap((line, position) => position ? [document.createElement("br"), line] : [line]);
  }));
}

// Translate the original static page before any hardware or user data is rendered.
if (localization) {
  document.documentElement.lang = localization.language;
  document.title = t(document.title);
  document.querySelectorAll("[data-l10n-rich]").forEach(translateParagraph);
  const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  for (let node = walker.nextNode(); node; node = walker.nextNode()) {
    const text = node.data.trim(), source = text.replace(/\s+/g, " ");
    if (Object.hasOwn(strings, source)) node.data = node.data.replace(text, () => t(source));
  }
  const attributes = ["aria-label", "title", "placeholder", "data-title", "data-ready", "data-other-os", "data-driver-here",
    "data-on27", "data-update27", "data-off27", "data-loaded27", "data-no-mux", "data-no-nvidia-gg", "data-done", "data-kept",
    "data-need", "data-from", "data-kit", "data-keep", "data-none"];
  for (const attribute of attributes) {
    document.querySelectorAll(`[${attribute}]`).forEach((element) => {
      element.setAttribute(attribute, t(element.getAttribute(attribute)));
    });
  }
}
