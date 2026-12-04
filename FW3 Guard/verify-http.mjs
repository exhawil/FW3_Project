import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { request } from "node:http";
import { createInterface } from "node:readline";
import { join } from "node:path";
import { runInNewContext } from "node:vm";

const cli = join(import.meta.dirname, "build", "Release", "fw3guard.exe");
const root = process.env.FW3_TEST_HTTP_ROOT;
assert.match(root ?? "", /^[0-9A-F]{40}$/i);
const proxy = spawn(cli, ["serve-inspect", "*", "", root],
  { windowsHide: true, stdio: ["ignore", "pipe", "inherit"] });
const lines = createInterface({ input: proxy.stdout });
try {
  const [port] = await Promise.race([
    once(lines, "line"),
    once(proxy, "exit").then(([code]) => { throw new Error(`Proxy exited: ${code}`); })
  ]);
  const policy = await (await fetch(`http://127.0.0.1:${port}/fw3guard.pac`)).text();
  const context = { dnsDomainIs: (host, suffix) => host.endsWith(suffix) };
  runInNewContext(policy, context);
  const resolve = (address) => context.FindProxyForURL(address, new URL(address).hostname);
  assert.equal(resolve("http://googleads.g.doubleclick.net/"), `PROXY 127.0.0.1:${port}`);
  assert.equal(resolve("http://example.com/"), `PROXY 127.0.0.1:${port}; DIRECT`);
  assert.equal(resolve("http://127.0.0.1/"), "DIRECT");
  function plain(address, requestHeaders = {}) {
    return new Promise((done, reject) => {
      const client = request({ host: "127.0.0.1", port, path: address, headers: {
        Host: new URL(address).host, Accept: "text/html", ...requestHeaders
      } }, response => {
        let text = "";
        response.setEncoding("utf8");
        response.on("data", data => { text += data; });
        response.on("end", () => done({ status: response.statusCode, headers: response.headers, text }));
      });
      client.on("error", reject);
      client.setTimeout(12000, () => client.destroy(new Error("HTTP fixture timed out")));
      client.end();
    });
  }
  const ad = await plain("http://googleads.g.doubleclick.net/");
  assert.equal(ad.status, 403);
  assert.equal(ad.headers["x-fw3-guard"], "blocked");
  const page = await plain("http://example.com/");
  assert(page.status >= 200 && page.status < 400, `HTTP fixture returned ${page.status}`);
  assert.match(page.text, /<style id="fw3-guard-elements">/);
  console.log(`HTTP ad blocked with 403; ordinary HTTP site returned ${page.status}.`);
  if (process.argv.includes("--detectors")) {
    const target = "http://example.com/assets/blockadblock.min.js";
    const shim = await plain(target, { "Sec-Fetch-Dest": "script", "Sec-Fetch-Mode": "no-cors" });
    assert.equal(shim.status, 200);
    assert.match(shim.headers["content-type"], /^application\/javascript/);
    let detected = 0, clear = 0;
    const scriptContext = { document: { readyState: "complete" }, setTimeout };
    runInNewContext(shim.text, scriptContext);
    scriptContext.blockAdBlock.onDetected(() => detected++).onNotDetected(() => clear++);
    await new Promise(resolve => setTimeout(resolve, 30));
    assert.equal(detected, 0);
    assert.equal(clear, 1);
    const cors = await plain(target, { "Sec-Fetch-Dest": "script", "Sec-Fetch-Mode": "cors" });
    assert.notEqual(cors.text, shim.text);
    console.log("Known detector replaced; callback returned, and CORS script stayed outside replacement.");
  }
} finally {
  lines.close();
  if (proxy.pid && proxy.exitCode === null && proxy.signalCode === null) {
    const closed = once(proxy, "exit");
    proxy.kill();
    await closed;
  }
}
