import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { cp, mkdtemp, rm } from "node:fs/promises";
import { createServer } from "node:http";
import { availableParallelism, tmpdir } from "node:os";
import { basename, dirname, join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { fileURLToPath } from "node:url";

const chromePath = process.argv[2] ??
  join(process.env.ProgramFiles, "Google", "Chrome", "Application", "chrome.exe");
const review = process.argv[3] === "--review";
const drag = process.argv[3] === "--drag";
const civitai = process.argv[3] === "--civitai";
const privacy = civitai || process.argv[3] === "--privacy";
const shorts = process.argv[3] === "--shorts";
const shopping = shorts || process.argv[3] === "--shopping";
const sampleMs = review || drag || privacy || shopping ? 1 : Number(process.argv[3] ?? 150) * 1000;
assert(Number.isFinite(sampleMs) && sampleMs > 0, "Sample duration must be positive");
const sourcePath = review ? join(process.env.LOCALAPPDATA,"FW3 Guard","AI","Extension") : fileURLToPath(new URL("./extension", import.meta.url));
const tempRoot = tmpdir();
const testRoot = await mkdtemp(join(tempRoot, "fw3guard-chrome-"));
const profile = join(testRoot, "profile");
const extensionPath = join(testRoot, "extension");
const server = createServer((request, response) => {
  response.setHeader("Cache-Control", "no-store");
  response.setHeader("Access-Control-Allow-Origin", "*");
  response.setHeader("Content-Type", "text/html; charset=utf-8");
  if (shopping) return response.end(`<!doctype html><title>FW3 Guard fixture</title>
    <div id="movie_player"><video></video><div class="ytp-caption-window-container">CC</div>
    <button class="ytp-play-button">Play</button><div class="ytp-featured-product">product</div></div>`);
  if (civitai) return response.end(`<!doctype html><title>FW3 Guard fixture</title>
    <script>
      window.flashes=0; window.samples=0;
      function sample(){
        setTimeout(()=>{
          const row=document.getElementById("wideBanner");
          if (!row || document.body.dataset.off) return;
          samples++;
          if (row.getClientRects().length && getComputedStyle(row).visibility==="visible") flashes++;
        },0);
        requestAnimationFrame(sample);
      }
      requestAnimationFrame(sample);
    </script>
    <div id="manual">user marked</div>
    <style>.wide{width:1697px;height:250px;background-image:url("data:image/gif;base64,R0lGODlhAQABAIAAAAAAAP///ywAAAAAAQABAAACAUwAOw==")}</style>
    <div class="wide ad" id="wideBanner"></div>
    <div class="wide ad" style="background:none" id="wideImage"><img class="ad" width="970" height="250"></div>
    <div class="wide" id="wideNormal"></div>
    <div class="wide" id="wideStory"><a href="/models/17">model</a></div>
    <div class="wide" id="wideLow"></div>
    <a href="/models/1"><img width="300" height="600"></a>
    <article><a href="https://other.test/"><img width="300" height="250"></a></article>
    <a href="https://other.test/"><img class="ad" width="300" height="600"></a>
    <img class="ad" alt="Your ad could be here">
    <div data-ad-slot="rail" class="ad">slot</div>`);
  if (privacy) return response.end(`<!doctype html><title>FW3 Guard fixture</title>
    <style>section,article{width:200px;height:80px}</style>
    <div id="wrapper">
      <form hidden><input type="password"></form>
      <section id="eligible">banner</section>
      <form><article id="private">login</article><input type="password"></form>
      <div role="dialog"><article id="billing">payment</article><input autocomplete="cc-number"></div>
      <article id="other">other</article>
    </div>`);
  if (drag) return response.end(`<!doctype html><title>FW3 Guard fixture</title>
    <style>body,p{user-select:none}p{font:24px sans-serif}</style>
    <script>for(const type of ["mousedown","pointerdown","selectstart","contextmenu","dragstart"])
      window.addEventListener(type,e=>{if(e.target.tagName==="P")e.preventDefault()},true)</script>
    <p>Selection test text</p><input><button onclick="this.textContent='ok'">Test</button>`);
  if(review) return response.end(`<!doctype html><title>FW3 Guard fixture</title>
    <section id="slot"><img id="creative" style="display:block;width:300px;height:150px" alt="fixture"></section>
    <iframe srcdoc="local" id="frame" width="240" height="80"></iframe>
    <article id="story">unrelated article</article>`);
  response.end(request.url === "/resource" ? "fixture" : "<!doctype html><title>FW3 Guard fixture</title>");
});
server.listen(0, "127.0.0.1");
await once(server, "listening");
const port = server.address().port;
const fixture = host => `http://${host}:${port}/`;
const logicalCpus = availableParallelism();

function launchChrome() {
  const hosts = ["*.test", "doubleclick.net"];
  const mapping = [...hosts.map(host => `MAP ${host} 127.0.0.1`), "MAP * ~NOTFOUND"].join(", ");
  const child = spawn(chromePath, [
    ...(review || drag || privacy || shopping?["--headless=new","--window-size=1100,800"]:[]),
    `--user-data-dir=${profile}`, "--remote-debugging-pipe", "--enable-unsafe-extension-debugging",
    "--no-first-run", "--no-default-browser-check", "--no-proxy-server",
    "--disable-background-networking", "--disable-component-update", "--disable-session-crashed-bubble",
    `--host-resolver-rules=${mapping}`, "about:blank"
  ], { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"] });
  const pending = new Map();
  let requestId = 0;
  let buffer = "";
  const rejectPending = error => {
    for (const request of pending.values()) {
      request.reject(error);
    }
  };
  child.on("error", rejectPending);
  child.on("exit", code => rejectPending(new Error(`Chrome exited with code ${code}`)));
  child.stdio[3].on("error", rejectPending);
  child.stdio[4].setEncoding("utf8");
  child.stdio[4].on("data", chunk => {
    buffer += chunk;
    const messages = buffer.split("\0");
    buffer = messages.pop();
    for (const message of messages) {
      const reply = JSON.parse(message);
      const request = pending.get(reply.id);
      if (request) {
        if (reply.error) {
          request.reject(new Error(`${request.method}: ${reply.error.message}`));
        } else {
          request.resolve(reply.result);
        }
      }
    }
  });
  function send(method, params = {}, sessionId) {
    const id = ++requestId;
    let timeout;
    return new Promise((resolve, reject) => {
      pending.set(id, { method, resolve, reject });
      timeout = setTimeout(() => reject(new Error(`Timed out: ${method}`)), 10000);
      child.stdio[3].write(JSON.stringify({ id, method, params, sessionId }) + "\0");
    }).finally(() => {
      clearTimeout(timeout);
      pending.delete(id);
    });
  }
  return {
    send,
    async close() {
      if (!child.pid || child.exitCode !== null || child.signalCode !== null) return;
      const exited = once(child, "exit");
      await send("Browser.close").catch(() => child.kill());
      await exited;
    }
  };
}

async function until(read, acceptable = Boolean) {
  for (let index = 0; index < 100; index++) {
    const value = await read();
    if (acceptable(value)) return value;
    await delay(100);
  }
  assert.fail("Browser state did not reach the expected value");
}

let browser;
const send = (...args) => browser.send(...args);
async function attach(targetId) {
  const { sessionId } = await send("Target.attachToTarget", { targetId, flatten: true });
  return async expression => {
    const output = await send("Runtime.evaluate", {
      expression,
      awaitPromise: true,
      returnByValue: true
    }, sessionId);
    assert(!output.exceptionDetails, JSON.stringify(output.exceptionDetails));
    return output.result.value;
  };
}

async function open(url) {
  const { targetId } = await send("Target.createTarget", { url });
  const evaluate = await attach(targetId);
  if (url.startsWith("http://")) {
    await until(() => evaluate("document.title === 'FW3 Guard fixture'"));
  }
  return { targetId, url, evaluate };
}

async function checkRequest(evaluate, resourceHost, expected) {
  const url = `${fixture(resourceHost)}resource`;
  const loaded = await evaluate(`fetch(${JSON.stringify(url)}, { cache: 'no-store' })
    .then(response => response.text()).then(body => body === 'fixture', () => false)`);
  assert.equal(loaded, expected, `${resourceHost} ${expected ? "must load" : "must be blocked"}`);
}

async function changeSwitch(id, page, selector, expected) {
  await send("Target.activateTarget", { targetId: page.targetId });
  const tab = await until(async () => {
    const { targetInfos } = await send("Target.getTargets", { filter: [{ type: "tab" }, { exclude: true }] });
    return targetInfos.find(target => target.url === page.url);
  });
  await send("Extensions.triggerAction", { id, targetId: tab.targetId });
  const popup = await until(async () => {
    const { targetInfos } = await send("Target.getTargets");
    return targetInfos.find(target => target.url === `chrome-extension://${id}/popup.html`);
  });
  const evaluate = await attach(popup.targetId);
  const control = `document.querySelector(${JSON.stringify(selector)})`;
  await until(() => evaluate(`Boolean(${control} && !${control}.disabled)`));
  assert.equal(await evaluate(`${control}.checked`), !expected);
  await evaluate(`${control}.click()`);
  await until(() => evaluate(`!${control}.disabled && ${control}.checked === ${expected}`));
  assert.equal(await evaluate("document.querySelector('#status').textContent.includes('실패')"), false);
  await evaluate("setTimeout(() => window.close(), 0); undefined");
  await until(async () => {
    const { targetInfos } = await send("Target.getTargets");
    return !targetInfos.some(target => target.targetId === popup.targetId);
  });
}

async function isEnabled(id) {
  const { extensions } = await send("Extensions.getExtensions");
  return extensions.find(extension => extension.id === id)?.enabled;
}

async function setEnabled(id, enabled) {
  if (await isEnabled(id) === enabled) return;
  const page = await open("chrome://extensions/");
  try {
    const toggle = `document.querySelector('extensions-manager')?.shadowRoot
      ?.querySelector('extensions-item-list')?.shadowRoot
      ?.querySelector('extensions-item[id="${id}"]')?.shadowRoot
      ?.querySelector('#enableToggle')`;
    await until(() => page.evaluate(`Boolean(${toggle})`));
    await page.evaluate(`${toggle}.click()`);
    await until(() => isEnabled(id), value => value === enabled);
  } finally {
    await send("Target.closeTarget", { targetId: page.targetId });
  }
}

async function processSnapshot() {
  const { processInfo } = await send("SystemInfo.getProcessInfo");
  return new Map(processInfo.map(process => [process.id, process.cpuTime]));
}

async function measureIdle(enabled) {
  let before = await processSnapshot();
  const started = performance.now();
  let elapsed = 0;
  let cpuSeconds = 0;
  let startedProcesses = 0;
  let exitedProcesses = 0;
  while (elapsed < sampleMs) {
    await delay(Math.min(5000, sampleMs - elapsed));
    const after = await processSnapshot();
    elapsed = performance.now() - started;
    for (const [pid, cpu] of after) {
      const previous = before.get(pid);
      if (previous === undefined || previous > cpu) {
        startedProcesses++;
        cpuSeconds += cpu;
      } else {
        cpuSeconds += cpu - previous;
      }
    }
    for (const pid of before.keys()) {
      if (!after.has(pid)) exitedProcesses++;
    }
    before = after;
  }
  return { enabled, seconds: elapsed / 1000, cpuSeconds, startedProcesses, exitedProcesses };
}

try {
  // An unpacked install writes a generated rule index inside the extension directory.
  await cp(sourcePath, extensionPath, {
    recursive: true,
    filter: path => basename(path) !== "_metadata"
  });
  if (shopping) {
    const {readFile,writeFile}=await import("node:fs/promises");
    const path=join(extensionPath,"review.js");
    await writeFile(path,(await readFile(path,"utf8")).replace('"www.youtube.com"','"publisher.test"'));
  }
  if (privacy) {
    // Record candidates in the disposable profile only. Never write real training labels.
    const {readFile,writeFile}=await import("node:fs/promises");
    const script=join(extensionPath,"review.js");
    if (!civitai) {
      const worker=join(extensionPath,"bridge.js");
      const fake=(await readFile(worker,"utf8")).replace(/function native\(command\) \{[\s\S]*?\n\}/,`
        let items=Array.from({length:9},(_,i)=>({id:i.toString().repeat(64),kind:4,w:75,h:62,label:i?1:2}));
        async function native(cmd) {
          if (cmd==="clear-labels confirm") items=[];
          if (cmd.startsWith("forget ")) items=items.filter(x=>x.id!==cmd.slice(7));
          const start=Number(cmd.split(" ")[1])*8;
          return {ok:true,total:items.length,ads:items.filter(x=>x.label===1).length,pending:items.length,
            items:items.slice(start,start+8)};
        }`);
      assert(!fake.includes("connectNative"));
      await writeFile(worker,fake);
    }
    let src=await readFile(script,"utf8");
    if (civitai) {
      src=src.replace(/const civitai = .*;/,'const civitai = location.hostname==="publisher.test";');
      const manifest=join(extensionPath,"manifest.json");
      await writeFile(manifest,(await readFile(manifest,"utf8")).replaceAll("://civitai.red/","://publisher.test/"));
    }
    await writeFile(script,src.replace(/  const send = .*;/,`  const send = async (action,rows) => {
      if (action==="siteStyle" || action==="state") return {ok:!document.body?.dataset.off};
      if (action!=="scan") throw Error("unexpected training");
      if (civitai && rows.some(r=>r.key.includes("slowFixture"))) await new Promise(resolve=>setTimeout(resolve,900));
      if (civitai) await new Promise(resolve=>setTimeout(resolve,180));
      for (const row of rows) document.body.dataset.scans=(document.body.dataset.scans||"")+"|"+row.key;
      return {ok:true,personal:0,scores:rows.map(r=>[
        r.key.includes('"wide') && !r.key.includes('wideLow') ? 999 : 5,
        r.key.includes("wideNormal") ? 2 : Number(r.key.includes('"manual"'))])};
    };
    window.addEventListener("fixture-refresh",()=>refresh());
    window.addEventListener("fixture-pick",()=>refresh(true));`));
  }
  browser = launchChrome();
  const { product } = await send("Browser.getVersion");
  const { id } = await send("Extensions.loadUnpacked", { path: extensionPath });
  const publisher = await open(fixture("publisher.test"));
  if (shopping) {
    const {evaluate}=publisher;
    const blocked=()=>evaluate("getComputedStyle(document.querySelector('.ytp-featured-product')).display==='none'");
    await until(blocked);
    if (shorts) {
      // Requires the installed Guard native host with hide-shorts on.
      await evaluate(`document.body.insertAdjacentHTML("beforeend",
        '<ytd-reel-shelf-renderer class="short"></ytd-reel-shelf-renderer>'+
        '<ytd-rich-item-renderer class="short"><a href="/shorts/x">x</a></ytd-rich-item-renderer>'+
        '<ytd-compact-video-renderer class="short"><a href="/shorts/y">y</a></ytd-compact-video-renderer>'+
        '<ytd-video-renderer class="short"><a href="/shorts/z">z</a></ytd-video-renderer>'+
        '<ytd-guide-entry-renderer class="short"><a href="/shorts">Shorts</a></ytd-guide-entry-renderer>'+
        '<ytd-rich-item-renderer class="keep"><a href="/watch?v=1">Shorts news</a></ytd-rich-item-renderer>'+
        '<ytd-shorts class="keep"><video></video></ytd-shorts>')`);
      assert(await evaluate(`[...document.querySelectorAll(".short,.keep")].every(el=>
        (getComputedStyle(el).display==="none")===el.classList.contains("short"))`));
      console.log("Shorts home, sidebar, search and recommendation cards hidden; regular videos and direct player preserved");
    }
    await evaluate(`document.querySelector('#movie_player').insertAdjacentHTML("beforeend",
      '<div class="ytp-timely-shelf-overlay">product</div><yt-shopping-timely-shelf-content-view-model></yt-shopping-timely-shelf-content-view-model><div id="shopping-timely-shelf"></div>')`);
    assert(await evaluate(`[...document.querySelectorAll("#movie_player>*")].every((el,i)=>(getComputedStyle(el).display==="none")===(i>=3))`));
    await changeSwitch(id,publisher,"#exception",true);
    await until(async()=>!await blocked());
    if (shorts) assert(await evaluate(`getComputedStyle(document.querySelector(".short")).display!=="none"`));
    await changeSwitch(id,publisher,"#exception",false);
    await until(blocked);
    const other=await open(fixture("other.test"));
    assert(await other.evaluate("getComputedStyle(document.querySelector('.ytp-featured-product')).display!=='none'"));
    console.log(product,"shopping overlay, dynamic insertion, captions, controls, site exception and isolation passed");
  } else if (civitai) {
    const {evaluate}=publisher;
    const check=()=>evaluate(`[...document.querySelectorAll('img,.ad,#manual,.wide')].every(el=>
      (el.getClientRects().length===0)===(el.matches('.ad,#manual')))`);
    await until(check);
    await until(()=>evaluate("samples>2"));
    assert.equal(await evaluate("flashes"),0);
    await evaluate(`document.querySelector('#wideBanner').outerHTML='<div class="wide ad" id=wideBanner></div>'`);
    await until(check);
    assert.equal(await evaluate("flashes"),0);
    console.log("Visible banner samples with 180ms scan delay:",await evaluate("[flashes,samples]"));
    await evaluate(`document.body.insertAdjacentHTML("afterbegin",'<div class="wide" id="slowFixture"></div>')`);
    await until(()=>evaluate("getComputedStyle(document.querySelector('#slowFixture')).visibility==='hidden'"));
    await until(()=>evaluate("getComputedStyle(document.querySelector('#slowFixture')).visibility==='visible'"));
    await evaluate("document.querySelector('#slowFixture').remove()");
    await evaluate(`document.querySelector("#wideImage").innerHTML='<a href="/models/42">Model</a>'`);
    await until(()=>evaluate("!!document.querySelector('#wideImage').getClientRects().length"));
    await evaluate("document.querySelector('#wideImage').remove()");
    await evaluate(`document.querySelector('a:has(.ad)').outerHTML='<a href="https://other.test/new"><img class="ad" width="300" height="250"></a>';
      document.body.insertAdjacentHTML("beforeend",'<a href="https://other.test/footer"><img class="ad" width="728" height="90"></a>');
      window.dispatchEvent(new Event("fixture-pick"))`);
    await until(()=>evaluate("!!document.querySelector('[data-fw3-review]')"));
    assert(await check());
    await evaluate("document.body.dataset.off='1'; window.dispatchEvent(new Event('fixture-refresh'))");
    await until(()=>evaluate("[...document.querySelectorAll('.ad,#manual')].every(el=>el.getClientRects().length)"));
    await evaluate("delete document.body.dataset.off; window.dispatchEvent(new Event('fixture-refresh'))");
    await until(check);
    console.log(product,"rotating banners, picker, exceptions and creator content passed");
  } else if (privacy) {
    const {evaluate,targetId}=publisher;
    await until(()=>evaluate("document.body.dataset.scans?.includes('eligible') && document.body.dataset.scans.includes('other')"));
    assert.doesNotMatch(await evaluate("document.body.dataset.scans"),/wrapper|private|billing/);
    const {sessionId}=await send("Target.attachToTarget",{targetId,flatten:true});
    await evaluate("window.dispatchEvent(new Event('fixture-pick'))");
    await until(()=>evaluate("!!document.querySelector('[data-fw3-review]')"));
    const click=async selector=>{
      const y=await evaluate("document.querySelector('"+selector+"').getBoundingClientRect().top+20");
      for(const type of ["mousePressed","mouseReleased"])
        await send("Input.dispatchMouseEvent",{type,x:30,y,button:"left",clickCount:1},sessionId);
    };
    await evaluate("document.body.dataset.scans=''");
    await click("#private");
    await click("#billing");
    await click("#eligible");
    await until(()=>evaluate("document.body.dataset.scans.includes('eligible')"));
    assert.doesNotMatch(await evaluate("document.body.dataset.scans"),/private|billing|wrapper/);
    console.log(product,"hidden login, scan and picker isolation passed");
    const {evaluate:p}=await open("chrome-extension://"+id+"/popup.html");
    await until(()=>p("document.querySelector('#learn')?.textContent.includes('광고 8')"));
    const press=selector=>p(`document.querySelector("${selector}").click()`);
    await press("#manage");
    await until(()=>p("document.querySelectorAll('.entry').length===8"));
    await press("#next");
    await until(()=>p("document.querySelector('#page').textContent==='2 / 2'"));
    await press(".entry button");
    await press("#confirm");
    await until(()=>p("document.querySelector('#page').textContent==='1 / 1'"));
    assert(await p("document.querySelector('#counts').textContent.includes('광고 7')"));
    await press("#clear");
    await press("#cancel");
    await until(()=>p("document.querySelectorAll('.entry').length===8"));
    await press("#clear");
    await press("#confirm");
    await until(()=>p("document.querySelector('#counts').textContent.includes('없습니다')"));
    await press("#back");
    await until(()=>p("document.querySelector('#learn').textContent.includes('광고 0')"));
    console.log("Mock profile history pagination, deletion, cancel, reset and summary passed");
  } else if (drag) {
    const other = await open(fixture("other.test"));
    const unlocked = async page => page.evaluate(`(() => {
      const p = document.querySelector("p");
      const allow = type => p.dispatchEvent(new MouseEvent(type,{bubbles:true,cancelable:true}));
      return getComputedStyle(p).userSelect === "text" && ["mousedown","selectstart","contextmenu","dragstart"].every(allow);
    })()`);
    assert.equal(await unlocked(publisher),false);
    await changeSwitch(id,publisher,"#dragFree",true);
    await until(() => unlocked(publisher));
    assert.equal(await unlocked(other),false);
    const {sessionId} = await send("Target.attachToTarget",{targetId:publisher.targetId,flatten:true});
    for (const [type,x,buttons] of [["mousePressed",9,1],["mouseMoved",190,1],["mouseReleased",190,0]])
      await send("Input.dispatchMouseEvent",{type,x,y:35,button:"left",buttons,clickCount:1},sessionId);
    assert.match(await publisher.evaluate("getSelection().toString()"), /Selection/);
    const again = await open(fixture("publisher.test")+"again");
    await until(() => unlocked(again));
    await changeSwitch(id,again,"#dragFree",false);
    await until(async () => !await unlocked(publisher) && !await unlocked(again));
    assert.equal(await publisher.evaluate('getComputedStyle(document.querySelector("p")).userSelect'),"none");
    assert.equal(await publisher.evaluate('document.querySelector("p").dispatchEvent(new MouseEvent("contextmenu",{cancelable:true}))'),false);
    console.log(product, "drag selection, context menu, persistence, isolation and restore passed");
  } else if(review) {
    console.log(product);
    const {verifyReview}=await import("./verify-review.mjs");
    await verifyReview({send,attach,until,id,page:publisher,changeSwitch});
  } else {
  const other = await open(fixture("other.test"));
  await checkRequest(publisher.evaluate, "other.test", true);
  await checkRequest(publisher.evaluate, "doubleclick.net", false);

  await changeSwitch(id, publisher, "#exception", true);
  await checkRequest(publisher.evaluate, "doubleclick.net", true);
  await checkRequest(other.evaluate, "doubleclick.net", false);
  const subdomain = await open(fixture("sub.publisher.test"));
  await checkRequest(subdomain.evaluate, "doubleclick.net", true);
  await changeSwitch(id, publisher, "#exception", false);
  await checkRequest(publisher.evaluate, "doubleclick.net", false);
  await checkRequest(subdomain.evaluate, "doubleclick.net", false);
  await changeSwitch(id, publisher, "#exception", true);
  await changeSwitch(id, other, "#protection", false);
  await checkRequest(other.evaluate, "doubleclick.net", true);

  await setEnabled(id, false);
  await checkRequest(other.evaluate, "doubleclick.net", true);
  await setEnabled(id, true);
  await checkRequest(other.evaluate, "doubleclick.net", true);
  await changeSwitch(id, other, "#protection", true);
  await checkRequest(other.evaluate, "doubleclick.net", false);
  await checkRequest(publisher.evaluate, "doubleclick.net", true);
  await changeSwitch(id, publisher, "#exception", false);
  await checkRequest(publisher.evaluate, "doubleclick.net", false);
  await send("Target.closeTarget", { targetId: publisher.targetId });
  await send("Target.closeTarget", { targetId: subdomain.targetId });
  await send("Target.activateTarget", { targetId: other.targetId });
  console.log(`${product}: blocking, normal requests, site isolation, subdomains, pause, resume, and enable cycle passed`);

  const results = [];
  for (const enabled of [false, true, true, false]) {
    await setEnabled(id, enabled);
    await checkRequest(other.evaluate, "doubleclick.net", !enabled);
    await delay(15000);
    assert.equal(await isEnabled(id), enabled);
    const result = await measureIdle(enabled);
    results.push(result);
    console.log(JSON.stringify(result));
  }
  const averages = [false, true].map(enabled => {
    const samples = results.filter(result => result.enabled === enabled);
    const sum = key => samples.reduce((total, sample) => total + sample[key], 0);
    return sum("cpuSeconds") / sum("seconds") / logicalCpus * 100;
  });
  console.log(JSON.stringify({
    logicalCpus,
    disabledPercent: averages[0],
    enabledPercent: averages[1],
    differencePercentagePoints: averages[1] - averages[0]
  }));
  }
} finally {
  try {
    await browser?.close();
  } finally {
    server.close();
    if (dirname(testRoot) === tempRoot && basename(testRoot).startsWith("fw3guard-chrome-")) {
      await rm(testRoot, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
    }
  }
}
