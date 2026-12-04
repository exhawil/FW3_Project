import assert from "node:assert/strict";
import { spawn, execFileSync } from "node:child_process";
import { createHash, X509Certificate } from "node:crypto";
import { once } from "node:events";
import { mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { basename, dirname, join } from "node:path";
import { createInterface } from "node:readline";
import { setTimeout as delay } from "node:timers/promises";

const args = process.argv.slice(2);
const invalidUpstream = args[0] === "--invalid-upstream";
const dnsFailure = args[0] === "--dns-failure";
const systemProxy = args[0] === "--system-proxy";
const naverBaseline = args[0] === "--naver-baseline";
const naverCosmetic = args[0] === "--naver-cosmetic";
const checkSubscriptions = args[0] === "--naver-filters";
const naverLive = args[0] === "--naver-live" || checkSubscriptions;
const naver = naverLive || naverCosmetic || args[0] === "--naver";
if (systemProxy || invalidUpstream || dnsFailure || naverBaseline || naver) args.shift();
const executable = args[0] ?? join(import.meta.dirname, "build", "Release", "fw3guard.exe");
const chromePath = args[1] ??
  join(process.env.ProgramFiles, "Google", "Chrome", "Application", "chrome.exe");
const root = tmpdir();
const scratch = await mkdtemp(join(root, "fw3guard-native-chrome-"));
const profile = join(scratch, "profile");
let thumbprint;
let proxy;
let lines;
let chrome;
let nativeBefore;
let managed = false;
const fixtureHost = naverCosmetic ? "www.naver.com" : dnsFailure ? "fw3guard-unresolved.test" :
  invalidUpstream ? "wrong.host.badssl.com" : "example.com";
const pageServer = createServer((request, response) => {
  response.end("<!doctype html><title>FW3 Guard native test</title>");
});

function withTimeout(promise, label) {
  let timer;
  const timeout = new Promise((resolve, reject) => {
    timer = setTimeout(() => reject(new Error(`Timed out: ${label}`)), 15000);
  });
  return Promise.race([promise, timeout]).finally(() => clearTimeout(timer));
}

function guard(...commands) {
  return execFileSync(executable, commands, { encoding: "utf8", windowsHide: true }).trim();
}

function readPublicCertificatePath(id) {
  const documents = execFileSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command",
    "[Environment]::GetFolderPath('MyDocuments')"], { encoding: "utf8", windowsHide: true }).trim();
  return join(documents, "FW3 Data", "FW3 Guard", `inspection-${id}.cer`);
}

try {
  const browserOptions = [];
  if (naver || naverBaseline) browserOptions.push("--window-size=1640,1000", "--lang=ko-KR");
  if (naverBaseline) {
    browserOptions.push("--no-proxy-server");
  } else if (naverLive) {
    assert.equal(JSON.parse(guard("status", "--json")).protection, "active");
  } else if (naver && !naverCosmetic) {
    proxy = spawn(executable, ["serve"], { stdio: ["ignore", "pipe", "inherit"], windowsHide: true });
    lines = createInterface({ input: proxy.stdout });
    const [port] = await withTimeout(once(lines, "line"), "proxy startup");
    assert.match(port, /^[1-9][0-9]*$/);
    browserOptions.push(`--proxy-pac-url=http://127.0.0.1:${port}/fw3guard.pac`);
  } else if (systemProxy) {
    nativeBefore = JSON.parse(guard("status", "--json"));
    assert.equal(nativeBefore.protection, "inactive");
    assert(!nativeBefore.manualProxy && !nativeBefore.autoConfig, "An existing proxy is configured");
    managed = true;
    guard("start", "-");
    assert.equal(JSON.parse(guard("status", "--json")).protection, "active");
  } else {
    if (naverCosmetic) assert.equal(JSON.parse(guard("status", "--json")).protection, "inactive");
    thumbprint = guard("cert", "issue", fixtureHost);
    assert.match(thumbprint, /^[0-9A-F]{40}$/);
    const publicPath = readPublicCertificatePath(thumbprint);
    const certificate = new X509Certificate(await readFile(publicPath));
    assert.equal(certificate.subjectAltName, `DNS:${fixtureHost}`);
    assert.equal(certificate.ca, false);
    const pin = createHash("sha256").update(certificate.publicKey.export({ type: "spki", format: "der" })).digest("base64");
    proxy = spawn(executable, ["serve-inspect", fixtureHost, naverCosmetic ? "" : "/ads", thumbprint], {
      stdio: ["ignore", "pipe", "inherit"], windowsHide: true
    });
    lines = createInterface({ input: proxy.stdout });
    const [port] = await withTimeout(once(lines, "line"), "proxy startup");
    assert.match(port, /^[1-9][0-9]*$/);
    const pacUrl = `http://127.0.0.1:${port}/fw3guard.pac`;
    const pac = await fetch(pacUrl);
    assert.equal(pac.status, 200);
    assert.equal(pac.headers.get("content-type"), "application/x-ns-proxy-autoconfig");
    assert.match(await pac.text(), /doubleclick\.net/);
    browserOptions.push(`--proxy-pac-url=${pacUrl}`, `--ignore-certificate-errors-spki-list=${pin}`);
  }
  pageServer.listen(0, "127.0.0.1");
  await once(pageServer, "listening");
  chrome = spawn(chromePath, [
    `--user-data-dir=${profile}`, ...browserOptions, "--headless",
    "--remote-debugging-pipe", "--no-first-run", "--disable-background-networking",
    "--disable-extensions", "about:blank"
  ], { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"], windowsHide: true });
  chrome.on("error", error => console.error(error));
  let counter = 0;
  let buffer = "";
  const pending = new Map();
  const failures = [];
  const responses = new Map();
  const requests = new Map();
  const failedRequests = new Map();
  chrome.stdio[4].setEncoding("utf8");
  chrome.stdio[4].on("data", chunk => {
    buffer += chunk;
    const frames = buffer.split("\0");
    buffer = frames.pop();
    for (const frame of frames) {
      const message = JSON.parse(frame);
      if (message.method === "Network.loadingFailed") failures.push(message.params.errorText);
      if (message.method === "Network.responseReceived") responses.set(message.params.response.url, message.params.response);
      if (naver || naverBaseline) {
        if (message.method === "Network.requestWillBeSent") requests.set(message.params.requestId, message.params.request.url);
        if (message.method === "Network.loadingFailed") failedRequests.set(message.params.requestId, message.params.errorText);
      }
      pending.get(message.id)?.(message);
    }
  });
  async function send(method, params = {}, sessionId) {
    const id = ++counter;
    try {
      const reply = await withTimeout(new Promise(resolve => {
        pending.set(id, resolve);
        chrome.stdio[3].write(JSON.stringify({ id, method, params, sessionId }) + "\0");
      }), method);
      assert(!reply.error, JSON.stringify(reply.error));
      return reply.result;
    } finally {
      pending.delete(id);
    }
  }

  const { product } = await send("Browser.getVersion");
  const { targetId } = await send("Target.createTarget", { url: "about:blank" });
  const { sessionId } = await send("Target.attachToTarget", { targetId, flatten: true });
  await send("Network.enable", {}, sessionId);
  if (naver || naverBaseline) {
    assert.equal((await send("Page.navigate", { url: "https://www.naver.com/" }, sessionId)).errorText, undefined);
    await delay(8000);
    const { result } = await send("Runtime.evaluate", {
      expression: `({
        title: document.title,
        search: Boolean(document.querySelector('#query')),
        news: Boolean(document.querySelector('#newsstand')),
        paidFrames: [...document.querySelectorAll('[id^="pc-main-ad-div-"] iframe')].length,
        paidSlots: [...document.querySelectorAll('[id^="pc-main-ad-div-"]')].map(node => [node.id, node.children.length])
      })`,
      returnByValue: true
    }, sessionId);
    const adUrl = url => /(^|[./-])(veta|tivan|naverpa-phinf|gfd-phinf|searchad-phinf)[./-]|\/tveta\//i.test(url);
    const evidence = [...new Map([...requests].filter(([, url]) => adUrl(url)).map(([id, url]) => {
      const short = new URL(url);
      const pathname = short.pathname.length > 100 ? short.pathname.slice(0, 48) + "…" : short.pathname;
      return [short.hostname + pathname, failedRequests.get(id) ?? responses.get(url)?.status ?? "pending"];
    }))];
    console.log(JSON.stringify({ product, page: result.value, evidence }, null, 2));
    assert(result.value.search && result.value.news, "Naver Search and Newsstand must still be present");
    if (naverCosmetic) {
      const { result: layout } = await send("Runtime.evaluate", {
        expression: `(() => {
          const size = e => Math.round(e.getBoundingClientRect().height);
          const areas = [...document.querySelectorAll('[class*="Layout-module__type_ad_"], [id^="pc-main-ad-div-"], [class^="Layout-module__banner_area_"]:has(> iframe[title="right-shopping"])')];
          return {
            guarded: !!document.getElementById('fw3-guard-naver')?.sheet,
            hidden: areas.filter(e => size(e) === 0).length, visible: areas.filter(e => size(e) > 0).length,
            news: size(document.getElementById('newsstand')),
            account: size(document.getElementById('account')),
            shortcuts: size(document.getElementById('shortcutArea')),
            shopping: size(document.getElementById('shopping')),
            headlineAds: [...document.querySelectorAll('#topSearchWrap a.link_headline[href^="https://siape.veta.naver.com/"], #topSearchWrap a.link_headline:has(img[src^="https://ssl.pstatic.net/melona/libs/"])')].filter(e => size(e) > 0).length,
            whalePromos: [...document.querySelectorAll('#whale-banner, .banner_download[aria-label="웨일 브라우저 설치 안내"]')].filter(e => size(e) > 0).length
          };
        })()`, returnByValue: true
      }, sessionId);
      console.log(JSON.stringify({ layout: layout.value }));
      assert(layout.value.guarded && layout.value.hidden > 0 && layout.value.visible === 0);
      for (const area of ["news", "account", "shortcuts"]) assert(layout.value[area] > 0, area);
      assert.equal(layout.value.headlineAds, 0);
      assert.equal(layout.value.whalePromos, 0);
      if (guard("check", "shopsquare.naver.com") === "block") assert.equal(layout.value.shopping, 0);
    } else if (naver) {
      const delivery = evidence.filter(([url]) => url.startsWith("nam.veta.naver.com/gfp/") ||
                                                 url.startsWith("gfp.veta.naver.com/") ||
                                                 url.startsWith("siape.veta.naver.com/"));
      assert(delivery.length && delivery.every(([, status]) => status === "net::ERR_TUNNEL_CONNECTION_FAILED"),
        "Naver ad delivery requests must be blocked by the PAC proxy");
      assert.equal(result.value.paidFrames, 0);
    }
    if (process.env.FW3_GUARD_NAVER_SCREENSHOT) {
      const { data } = await send("Page.captureScreenshot", { format: "png" }, sessionId);
      await writeFile(process.env.FW3_GUARD_NAVER_SCREENSHOT, Buffer.from(data, "base64"));
    }
    if (checkSubscriptions) {
      for (const host of ["recoshopping.naver.com", "searchad-phinf.pstatic.net"]) {
        const { errorText } = await send("Page.navigate", { url: `https://${host}/` }, sessionId);
        assert.equal(errorText, "net::ERR_TUNNEL_CONNECTION_FAILED", host);
        console.log(`${host}: blocked by the active subscription PAC`);
      }
    }
    await send("Browser.close").catch(() => chrome.kill());
  } else {
  const normal = `http://127.0.0.1:${pageServer.address().port}/`;
  assert.equal((await send("Page.navigate", { url: normal }, sessionId)).errorText, undefined);
  for (let attempt = 0; attempt < 50; attempt++) {
    const { result } = await send("Runtime.evaluate", { expression: "document.title", returnByValue: true }, sessionId);
    if (result.value === "FW3 Guard native test") break;
    if (attempt === 49) assert.fail("The normal page did not load");
    await delay(100);
  }
  const blocked = await send("Page.navigate", { url: "https://googleads.g.doubleclick.net/" }, sessionId);
  assert.equal(blocked.errorText, "net::ERR_TUNNEL_CONNECTION_FAILED");
  assert(failures.includes("net::ERR_TUNNEL_CONNECTION_FAILED"));
  if (invalidUpstream || dnsFailure) {
    assert.equal(JSON.parse(guard("status", "--json")).autoConfig, false);
    const invalid = `https://${fixtureHost}/`;
    const { errorText } = await send("Page.navigate", { url: invalid }, sessionId);
    assert([undefined, "net::ERR_HTTP_RESPONSE_CODE_FAILURE"].includes(errorText));
    assert.equal(responses.get(invalid)?.status, 502);
    console.log(`${product}: Guard rejected the ${dnsFailure ? "unresolved upstream" : "upstream TLS name mismatch"}`);
  } else {
    const origin = "https://example.com/";
    const { targetId: originTarget } = await send("Target.createTarget", { url: origin });
    const { sessionId: originSession } = await send("Target.attachToTarget", { targetId: originTarget, flatten: true });
    await send("Network.enable", {}, originSession);
    assert.equal((await send("Page.navigate", { url: origin }, originSession)).errorText, undefined);
    for (let attempt = 0; attempt < 50; attempt++) {
      const { result } = await send("Runtime.evaluate", { expression: "document.title", returnByValue: true }, originSession);
      if (result.value === "Example Domain") break;
      if (attempt === 49) assert.fail(`Normal HTTPS path did not load: ${result.value}`);
      await delay(100);
    }
    if (systemProxy) {
      console.log(`${product}: Windows managed PAC allowed an HTTPS page and blocked the ad CONNECT with extensions disabled`);
    } else {
      const { result: blockedPath } = await send("Runtime.evaluate", {
        expression: "fetch('/ads/fw3-test', { cache: 'no-store' }).then(response => [response.status, response.headers.get('x-fw3-guard')])",
        awaitPromise: true, returnByValue: true
      }, originSession);
      assert.deepEqual(blockedPath.value, [403, "blocked"]);
      const { result: methods } = await send("Runtime.evaluate", {
        expression: "Promise.all([fetch('/', { method: 'HEAD' }).then(response => response.status), fetch('/ads/fw3-test', { method: 'POST', body: 'fixture' }).then(response => [response.status, response.headers.get('x-fw3-guard')])])",
        awaitPromise: true, returnByValue: true
      }, originSession);
      assert.deepEqual(methods.value, [200, [403, "blocked"]]);
      console.log(`${product}: normal page passed, ad CONNECT blocked, and same-host HTTPS paths passed/blocked with extensions disabled`);
    }
  }
  await send("Browser.close").catch(() => chrome.kill());
  }
} finally {
  if (chrome?.exitCode === null && chrome.signalCode === null) {
    const exited = once(chrome, "exit");
    await Promise.race([exited, delay(5000)]);
    if (chrome.exitCode === null && chrome.signalCode === null) {
      chrome.kill();
      await exited;
    }
  }
  if (proxy?.pid && proxy.exitCode === null && proxy.signalCode === null) {
    const exited = once(proxy, "exit");
    proxy.kill();
    await exited;
  }
  lines?.close();
  pageServer.close();
  try {
    if (managed) {
      guard("stop");
      assert.deepEqual(JSON.parse(guard("status", "--json")), nativeBefore);
    }
    if (thumbprint) guard("cert", "remove", thumbprint);
  } finally {
    if (dirname(scratch) === root && basename(scratch).startsWith("fw3guard-native-chrome-")) {
      await rm(scratch, { recursive: true, force: true, maxRetries: 8, retryDelay: 250 });
    }
  }
}
