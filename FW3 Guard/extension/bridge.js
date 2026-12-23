// Only this extension's isolated scripts and popup can reach the local host.
let port, closeTimer, rules, saltPromise;
const waiting = [];
const alarm = "fw3-training";

function native(command) {
  clearTimeout(closeTimer);
  if (!port) {
    const link = port = chrome.runtime.connectNative("com.fw3.guard");
    link.onMessage.addListener(reply => {
      if (link !== port) return;
      waiting.shift()?.(reply);
      if (!waiting.length) closeTimer = setTimeout(() => {
        if (port === link && !waiting.length) { port = null; link.disconnect(); }
      }, 20000);
    });
    link.onDisconnect.addListener(() => {
      void chrome.runtime.lastError;
      if (link !== port) return;
      port = null;
      for (const resolve of waiting.splice(0)) resolve({ok:false, error:"missing"});
    });
  }
  return new Promise(resolve => {
    const link = port;
    const timer = setTimeout(() => {
      if (port !== link) return;
      port = null;
      link.disconnect();
      for (const done of waiting.splice(0)) done({ok:false,error:"timeout"});
    },15000);
    waiting.push(reply => { clearTimeout(timer); resolve(reply); });
    link.postMessage(command);
  });
}

async function schedule(result) {
  if (!result.ok) return;
  if (result.pending >= 100 && result.last !== "more_data") {
    if (!await chrome.alarms.get(alarm)) await chrome.alarms.create(alarm, {periodInMinutes: 5});
  } else await chrome.alarms.clear(alarm);
}
chrome.alarms.onAlarm.addListener(async a => {
  if (a.name === alarm) await schedule(await native("idle"));
});
chrome.runtime.onStartup.addListener(async () => schedule(await native("status")));

async function salt() {
  let {keySalt} = await chrome.storage.local.get("keySalt");
  if (!keySalt) {
    keySalt = crypto.randomUUID();
    await chrome.storage.local.set({keySalt});
  }
  return keySalt;
}
async function pack(row, origin) {
  if (!row || typeof row.key !== "string" || row.key.length > 4096 || !/^[0-9a-f]{64}$/.test(row.vector))
    throw Error("invalid row");
  const prefix = await (saltPromise ??= salt());
  const data = new TextEncoder().encode(JSON.stringify([prefix,origin,row.key]));
  const hash = new Uint8Array(await crypto.subtle.digest("SHA-256",data));
  return hash.toHex() + ":" + row.vector;
}
async function enabled(host) {
  const active = await (rules ??= chrome.declarativeNetRequest.getDynamicRules());
  return !active.some(r => r.id === 1 || r.condition.topDomains?.some(d => host === d || host.endsWith("." + d)));
}
async function relay(msg, sender) {
  const popup = sender.url === chrome.runtime.getURL("popup.html");
  if (popup && msg.action==="labels" && Number.isInteger(msg.page) && msg.page>=0 && msg.page<2500)
    return native("labels "+msg.page);
  if (popup && (msg.action==="forget" || msg.action==="clearLabels")) {
    if (msg.confirm!==true || (msg.action==="forget" && !/^[0-9a-f]{64}$/.test(msg.id))) return {ok:false};
    const reply=await native(msg.action==="forget"?"forget "+msg.id:"clear-labels confirm");
    if (reply.ok) {
      await schedule(reply);
      for (const tab of await chrome.tabs.query({}))
        chrome.tabs.sendMessage(tab.id,{action:"refresh"}).catch(()=>{});
    }
    return reply;
  }
  if (popup && msg.action === "changed") {
    rules = null;
    await Promise.allSettled((await chrome.tabs.query({})).map(t => chrome.tabs.sendMessage(t.id,{action:"refresh"})));
    return {ok:true};
  }
  if (popup && ["status","train"].includes(msg.action)) {
    const reply = await native(msg.action);
    await schedule(reply);
    return reply;
  }
  if (sender.tab?.incognito) return {ok:false,error:"incognito"};
  if (!sender.tab || sender.frameId !== 0 || !/^https?:/.test(sender.url))
    return {ok:false,error:"disabled"};
  const url = new URL(sender.url);
  if (!await enabled(url.hostname)) return {ok:false,error:"disabled"};
  if (msg.action === "siteStyle") return {ok:true};
  if (msg.action === "shoppingStyle") {
    const options = await native("youtube-style");
    return options.ok ? options : {ok:true, ads:true};
  }
  if (msg.action === "state") {
    const settings = await chrome.storage.local.get({autoHide:false});
    return {...await native("status"),autoHide:settings.autoHide};
  }
  if (!["ad","normal","reset","scan"].includes(msg.action) || !Array.isArray(msg.rows) ||
      !msg.rows.length || msg.rows.length > (msg.action==="scan"?128:1)) return {ok:false};
  const rows = await Promise.all(msg.rows.map(r => pack(r,url.origin)));
  const result = await native(msg.action + " " + rows.join(" "));
  if (result.ok && msg.action==="scan")
    result.scores.forEach((s,i)=>{if (s[1]) s.push(rows[i].slice(0,8));});
  if (msg.action !== "scan") await schedule(result);
  return result;
}
chrome.runtime.onMessage.addListener((message,sender,respond) => {
  relay(message,sender).then(respond, () => respond({ok:false,error:"failed"}));
  return true;
});
