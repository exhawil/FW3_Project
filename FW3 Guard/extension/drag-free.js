// Register before page scripts. Keep native defaults, including selection and the context menu.
(() => {
  let hostname;
  try {
    // Avoid changing embedded third-party widgets and payment frames.
    hostname = window.top.location.hostname.replace(/\.$/, "");
  } catch { return; }
  if (!hostname) return;
  const key = "dragFree:" + hostname;
  let enabled = false, sheet;
  function apply(on) {
    if (on === enabled) return;
    if (on) {
      sheet = new CSSStyleSheet();
      sheet.replaceSync(`
        :root, :root body, :root body *:not(input,textarea,select,button,[contenteditable],[contenteditable] *,[role="slider"],[data-fw3-review]) {
          -webkit-user-select: text !important;
          user-select: text !important;
        }
        :root body img { -webkit-user-drag: auto !important; }
      `);
      document.adoptedStyleSheets.push(sheet);
    } else {
      const index = document.adoptedStyleSheets.indexOf(sheet);
      if (index !== -1) document.adoptedStyleSheets.splice(index, 1);
      sheet = undefined;
    }
    enabled = on;
  }

  const interactive = 'input,textarea,select,button,label,[contenteditable],[draggable="true"],[role="button"],[role="slider"],video,audio,canvas';
  function allowDefault(event) {
    if (!enabled) return;
    const target = event.target;
    if (target instanceof Element && target.closest("[data-fw3-review]")) return;
    if (event.type !== "contextmenu") {
      if (event.type === "pointerdown" && event.pointerType !== "mouse") return;
      if ("button" in event && event.button !== 0 && event.button !== 2) return;
      if (target instanceof Element && target.closest(interactive)) return;
    }
    event.stopImmediatePropagation();
  }
  for (const type of ["contextmenu","selectstart","dragstart","mousedown","pointerdown"])
    window.addEventListener(type, allowDefault, {capture:true, passive:true});

  let revision = 0;
  async function restore() {
    const current = ++revision;
    const state = await chrome.storage.local.get(key);
    if (current === revision) apply(state[key] === true);
  }
  chrome.storage.local.onChanged.addListener(changes => {
    if (Object.hasOwn(changes,key)) {
      ++revision;
      apply(changes[key].newValue === true);
    }
  });
  chrome.runtime.onMessage.addListener((message,sender,reply) => {
    if (sender.id === chrome.runtime.id && message.action === "dragFreeReady") reply(key);
  });
  window.addEventListener("pageshow", event => { if (event.persisted) void restore(); });
  void restore();
})();
