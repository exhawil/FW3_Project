const dnr = chrome.declarativeNetRequest;
const pauseRuleId = 1;
const protection = document.querySelector("#protection");
const exception = document.querySelector("#exception");
const site = document.querySelector("#site");
const status = document.querySelector("#status");
let hostname;

function siteHostname(url) {
  if (!url) {
    return undefined;
  }
  const parsed = new URL(url);
  if (parsed.protocol === "https:" || parsed.protocol === "http:") {
    return parsed.hostname.replace(/\.$/, "");
  }
}

async function refresh() {
  const rules = await dnr.getDynamicRules();
  const matchingSites = rules
    .flatMap(rule => rule.condition.topDomains ?? [])
    .filter(domain => hostname === domain || hostname?.endsWith(`.${domain}`));
  const inheritedFrom = matchingSites.find(domain => domain !== hostname);

  protection.checked = !rules.some(rule => rule.id === pauseRuleId);
  protection.disabled = false;
  exception.checked = matchingSites.length > 0;
  exception.disabled = !hostname || (!matchingSites.includes(hostname) && Boolean(inheritedFrom));
  site.textContent = hostname ?? "웹 페이지에서 사용할 수 있습니다.";
  status.textContent = inheritedFrom
    ? `상위 사이트(${inheritedFrom})의 예외가 적용됩니다.`
    : protection.checked ? "" : "차단이 일시 중지되었습니다.";
}

async function apply(change) {
  protection.disabled = exception.disabled = true;
  try {
    await change();
    await refresh();
  } catch (error) {
    console.error(error);
    try {
      await refresh();
    } catch (refreshError) {
      console.error(refreshError);
    }
    status.textContent = "설정을 적용하지 못했습니다. 팝업을 다시 열고 시도하세요.";
  }
}

protection.addEventListener("change", () => {
  const enabled = protection.checked;
  void apply(() => dnr.updateDynamicRules({
    removeRuleIds: [pauseRuleId],
    addRules: enabled ? [] : [{
      id: pauseRuleId,
      priority: 3,
      action: { type: "allow" },
      condition: { excludedResourceTypes: ["main_frame"] }
    }]
  }));
});

exception.addEventListener("change", () => {
  const allowed = exception.checked;
  void apply(async () => {
    const rules = await dnr.getDynamicRules();
    const existing = rules.find(rule => rule.condition.topDomains?.includes(hostname));
    if (allowed === Boolean(existing)) {
      return;
    }
    if (existing) {
      await dnr.updateDynamicRules({ removeRuleIds: [existing.id] });
      return;
    }
    const ids = new Set(rules.map(rule => rule.id));
    let id = pauseRuleId + 1;
    while (ids.has(id)) {
      id++;
    }
    await dnr.updateDynamicRules({ addRules: [{
      id,
      priority: 2,
      action: { type: "allow" },
      condition: { topDomains: [hostname], excludedResourceTypes: ["main_frame"] }
    }] });
  });
});

try {
  const [tab] = await chrome.tabs.query({ active: true, currentWindow: true });
  hostname = siteHostname(tab?.url);
  await refresh();
} catch (error) {
  console.error(error);
  status.textContent = "차단 상태를 읽지 못했습니다. 팝업을 다시 열어 주세요.";
}
