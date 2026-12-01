// Two-language UI. Strings are written inline as tr("中文", "English") so each
// translation sits next to where it is used. The root component keeps the
// language in state, so switching re-renders the whole tree.

export type Lang = "zh" | "en";

const STORAGE_KEY = "hub.lang";

function initialLang(): Lang {
  try {
    const saved = localStorage.getItem(STORAGE_KEY);
    if (saved === "zh" || saved === "en") return saved;
  } catch {
    // Storage may be blocked; fall back to the browser language.
  }
  return navigator.language?.toLowerCase().startsWith("zh") ? "zh" : "en";
}

let current: Lang = initialLang();
document.documentElement.lang = current === "zh" ? "zh-CN" : "en";

export function getLang(): Lang {
  return current;
}

export function setLang(lang: Lang) {
  current = lang;
  document.documentElement.lang = lang === "zh" ? "zh-CN" : "en";
  try {
    localStorage.setItem(STORAGE_KEY, lang);
  } catch {
    // Not persisted; the choice still applies for this page load.
  }
}

export function tr(zh: string, en: string): string {
  return current === "zh" ? zh : en;
}

/** Locale tag for toLocaleString / toLocaleTimeString. */
export function locale(): string {
  return current === "zh" ? "zh-CN" : "en-US";
}
