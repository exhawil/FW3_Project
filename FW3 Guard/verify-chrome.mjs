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
const sampleMs = Number(process.argv[3] ?? 150) * 1000;
assert(Number.isFinite(sampleMs) && sampleMs > 0, "Sample duration must be positive");
const sourcePath = fileURLToPath(new URL("./extension", import.meta.url));
const tempRoot = tmpdir();
const testRoot = await mkdtemp(join(tempRoot, "fw3guard-chrome-"));
const profile = join(testRoot, "profile");
const extensionPath = join(testRoot, "extension");
const server = createServer((request, response) => {
  response.setHeader("Cache-Control", "no-store");
  response.setHeader("Access-Control-Allow-Origin", "*");
  response.setHeader("Content-Type", "text/html; charset=utf-8");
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
  browser = launchChrome();
  const { product } = await send("Browser.getVersion");
  const { id } = await send("Extensions.loadUnpacked", { path: extensionPath });
  const publisher = await open(fixture("publisher.test"));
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
