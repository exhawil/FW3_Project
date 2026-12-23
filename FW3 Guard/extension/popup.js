const dnr = chrome.declarativeNetRequest;
const pauseRuleId = 1;
const protection = document.querySelector("#protection");
const exception = document.querySelector("#exception");
const site = document.querySelector("#site");
const status = document.querySelector("#status");
let hostname, tabId, online=false;
const pick=document.querySelector("#pick"), auto=document.querySelector("#auto");
const learn=document.querySelector("#learn"), train=document.querySelector("#train");
function updatePicker() {
  pick.disabled=!online || !hostname || exception.checked || !protection.checked;
}
const ui=id=>document.getElementById(id);
let historyPage=0, pendingDelete=null;
const size=n=>n===255?"1024+":Math.round(n*1024/255);
function confirmDeletion(item) {
  pendingDelete=item?{action:"forget",id:item.id}:{action:"clearLabels"};
  ui("entries").inert=true;
  ui("confirmBox").hidden=false;
  ui("clear").disabled=ui("prev").disabled=ui("next").disabled=true;
  ui("warning").textContent=item?
    (item.label===1?"광고":"정상")+" #"+item.id.slice(0,8)+" 판정을 삭제할까요? 개인 모델은 초기화되고 나머지 판정은 유지됩니다.":
    "모든 브라우저 프로필의 광고·정상 판정과 개인 모델을 삭제합니다. 되돌릴 수 없습니다. 사이트 예외는 유지됩니다.";
  ui("confirm").textContent=item?"삭제":"전체 초기화";
  ui("cancel").focus();
}
async function showHistory(page) {
  pendingDelete=null;
  ui("settings").hidden=true;
  ui("history").hidden=false;
  ui("confirmBox").hidden=true;
  ui("entries").inert=false;
  ui("entries").replaceChildren();
  ui("counts").textContent="판정 불러오는 중…";
  ui("page").textContent="";
  ui("clear").disabled=ui("prev").disabled=ui("next").disabled=true;
  const data=await chrome.runtime.sendMessage({action:"labels",page}).catch(()=>null);
  if (!data?.ok) {
    ui("counts").textContent="판정을 불러올 수 없습니다. Guard AI 설치를 확인하세요.";
    return;
  }
  const pages=Math.max(1,Math.ceil(data.total/8));
  if (page>=pages) return showHistory(pages-1);
  historyPage=page;
  ui("counts").textContent=data.total?
    "광고 "+data.ads+" · 정상 "+(data.total-data.ads)+" · 최근 판정순":"저장된 판정이 없습니다.";
  for (const item of data.items) {
    const row=document.createElement("div"), info=document.createElement("div");
    const detail=document.createElement("small"), remove=document.createElement("button");
    row.className="entry";
    info.textContent=(item.label===1?"광고":"정상")+" #"+item.id.slice(0,8);
    detail.textContent=["기타","프레임","영역","동영상·개체","이미지"][item.kind]+" · 약 "+size(item.w)+"×"+size(item.h);
    remove.textContent="삭제";
    remove.setAttribute("aria-label",info.textContent+" 삭제");
    remove.onclick=()=>confirmDeletion(item);
    info.append(detail);
    row.append(info,remove);
    ui("entries").append(row);
  }
  ui("clear").disabled=!data.total;
  ui("prev").disabled=!page;
  ui("next").disabled=page+1>=pages;
  ui("page").textContent=(page+1)+" / "+pages;
}
ui("manage").onclick=()=>{status.textContent="";void showHistory(0);};
ui("prev").onclick=()=>showHistory(historyPage-1);
ui("next").onclick=()=>showHistory(historyPage+1);
ui("cancel").onclick=()=>showHistory(historyPage);
ui("back").onclick=()=>{
  pendingDelete=null;
  ui("history").hidden=true;
  ui("settings").hidden=false;
  status.textContent="";
  void report();
};
ui("confirm").onclick=async()=>{
  if (!pendingDelete) return;
  const command=pendingDelete;
  pendingDelete=null;
  ui("confirm").disabled=ui("cancel").disabled=ui("back").disabled=true;
  const reply=await chrome.runtime.sendMessage({...command,confirm:true}).catch(()=>null);
  ui("confirm").disabled=ui("cancel").disabled=ui("back").disabled=false;
  await showHistory(command.id?historyPage:0);
  status.textContent=reply?.ok?(command.id?"판정을 삭제했습니다.":"판정을 모두 초기화했습니다."):"삭제 결과를 확인하지 못했습니다. 목록을 확인하세요.";
};
ui("clear").onclick=()=>confirmDeletion(null);
async function report(action="status") {
  train.disabled=true;
  const result=await chrome.runtime.sendMessage({action});
  online=!!result?.ok;
  updatePicker();
  if(!online) {
    learn.textContent=result?.error==="inactive"?"Guard 보호와 Intel NPU 분석을 켜세요.":"Guard AI 모듈에 연결할 수 없습니다.";
    return;
  }
  auto.disabled=false;
  const note={accepted:"검증 통과 · 적용 완료",retained:"검증 후 기존 모델 유지",
    more_data:"서로 다른 광고와 정상 사례가 더 필요합니다."}[result.last] ||
    (result.pending>=100?"PC 유휴 시 학습 예정":"새 판정 "+result.pending+"/100");
  learn.textContent=(result.personal?"개인 모델":"기본 모델")+" · 광고 "+result.ads+" · 정상 "+(result.total-result.ads)+" · "+note;
  train.disabled=result.total<100;
}
pick.onclick=async()=>{
  const reply=await chrome.tabs.sendMessage(tabId,{action:"pick"},{frameId:0}).catch(()=>null);
  if(reply?.ok || reply===true) return window.close();
  if (reply==null) return disconnected();
  status.textContent=({
    inactive:"Guard 보호와 Intel NPU 분석을 켜세요.",
    disabled:"차단이 일시 중지되었거나 사이트 예외가 적용되어 있습니다.",
    incognito:"시크릿 탭에서는 AI 광고 표시를 사용하지 않습니다.",
    timeout:"Guard AI 응답이 지연되고 있습니다. 잠시 후 다시 시도하세요.",
    missing:"Guard AI 모듈과 연결되지 않았습니다.",
    busy:"페이지 상태가 바뀌었습니다. 다시 시도하세요."
  })[reply.error] || "광고 표시를 시작할 수 없습니다. Guard AI 연결을 확인하세요.";
};
train.onclick=async()=>{learn.textContent="학습 및 검증 중…";await report("train");};
auto.onchange=async()=>{
  await chrome.storage.local.set({autoHide:auto.checked});
  await chrome.runtime.sendMessage({action:"changed"});
};

function siteHostname(url) {
  if (!url) {
    return undefined;
  }
  const parsed = new URL(url);
  if (parsed.protocol === "https:" || parsed.protocol === "http:") {
    return parsed.hostname.replace(/\.$/, "");
  }
}

const reloadPage = document.querySelector("#reloadPage");
function disconnected() {
  reloadPage.hidden=false;
  document.querySelector("#dragHint").textContent="탭 연결이 없습니다. 새로고침 후에도 안 되면 확장 사이트 액세스를 확인하세요.";
}
reloadPage.onclick=async()=>{
  try { await chrome.tabs.reload(tabId); window.close(); }
  catch { status.textContent="현재 탭을 직접 새로고침해 주세요."; }
};

async function initDragFree() {
  const toggle = document.querySelector("#dragFree");
  const hint = document.querySelector("#dragHint");
  if (!hostname) {
    hint.textContent = "일반 웹페이지에서 사용 가능";
    return;
  }
  const key = "dragFree:" + hostname;
  const available = await chrome.tabs.sendMessage(tabId, {action:"dragFreeReady"}, {frameId:0}).catch(() => false);
  if (available !== key) {
    disconnected();
    return;
  }
  toggle.checked = (await chrome.storage.local.get(key))[key] === true;
  toggle.disabled = false;
  toggle.onchange = async () => {
    toggle.disabled = true;
    try {
      if (toggle.checked) await chrome.storage.local.set({[key]:true});
      else await chrome.storage.local.remove(key);
      hint.textContent = "이 사이트에서만 적용";
    } catch {
      toggle.checked = !toggle.checked;
      hint.textContent = "설정을 저장하지 못했습니다.";
    } finally {
      toggle.disabled = false;
    }
  };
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
  updatePicker();
  status.textContent = inheritedFrom
    ? `상위 사이트(${inheritedFrom})의 예외가 적용됩니다.`
    : protection.checked ? "" : "차단이 일시 중지되었습니다.";
}

async function apply(change) {
  protection.disabled = exception.disabled = true;
  try {
    await change();
    await chrome.runtime.sendMessage({action:"changed"});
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
  tabId=tab?.id;
  hostname = siteHostname(tab?.url);
  void initDragFree().catch(() => {
    document.querySelector("#dragHint").textContent = "설정을 읽지 못했습니다.";
  });
  await refresh();
  auto.checked=(await chrome.storage.local.get({autoHide:false})).autoHide;
  await report();
} catch (error) {
  console.error(error);
  status.textContent = "차단 상태를 읽지 못했습니다. 팝업을 다시 열어 주세요.";
}
