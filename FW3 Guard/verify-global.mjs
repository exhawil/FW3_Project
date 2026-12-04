import { spawn, execFileSync, execFile } from "node:child_process";
import { readFile, mkdtemp, rm } from "node:fs/promises";
import { once } from "node:events";
import { createInterface } from "node:readline";
import { connect } from "node:net";
import tls from "node:tls";
import assert from "node:assert/strict";
import { join } from "node:path";
import { createHash, X509Certificate } from "node:crypto";
import { tmpdir } from "node:os";
import { promisify } from "node:util";

const cli = process.argv[2] ?? join(import.meta.dirname, "build", "Release", "fw3guard.exe");
const guard = (...args) => execFileSync(cli, args, { encoding: "utf8", windowsHide: true }).trim();
const documents = execFileSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command",
  "[Environment]::GetFolderPath('MyDocuments')"], { encoding: "utf8", windowsHide: true }).trim();
assert.equal(JSON.parse(guard("status", "--json")).protection, "inactive");
const id = guard("cert", "issue", "*");
let proxy;
let profile;
try {
  assert.throws(() => guard("start", "-", "*", "-", id), { status: 5 });
  const ca = await readFile(join(documents, "FW3 Data", "FW3 Guard", `inspection-${id}.cer`));
  const pem = `-----BEGIN CERTIFICATE-----\n${ca.toString("base64").match(/.{1,64}/g).join("\n")}\n-----END CERTIFICATE-----\n`;
  proxy = spawn(cli, ["serve-inspect", "*", "", id], { stdio: ["ignore", "pipe", "inherit"], windowsHide: true });
  const reader = createInterface({ input: proxy.stdout });
  const [port] = await Promise.race([
    once(reader, "line"),
    once(proxy, "exit").then(([code]) => { throw new Error(`Proxy exited: ${code}`); })
  ]);
  let pin;
  for (const host of ["example.com", "www.naver.com", "www.daum.net", "www.iana.org"]) {
    const socket = connect(+port, "127.0.0.1");
    socket.setTimeout(12000, () => socket.destroy(new Error(`${host}: timeout`)));
    await once(socket, "connect");
    socket.write(`CONNECT ${host}:443 HTTP/1.1\r\nHost: ${host}:443\r\n\r\n`);
    const [reply] = await once(socket, "data");
    assert.match(reply.toString(), /^HTTP\/1\.1 200/);
    const stream = tls.connect({ socket, servername: host, ca: pem, ALPNProtocols: ["http/1.1"] });
    await once(stream, "secureConnect");
    assert(stream.authorized);
    const certificate = new X509Certificate(stream.getPeerCertificate().raw);
    const spki = certificate.publicKey.export({ type: "spki", format: "der" });
    const hostPin = createHash("sha256").update(spki).digest("base64");
    pin ??= hostPin;
    assert.equal(hostPin, pin);
    assert.equal(certificate.checkHost(host), host);
    stream.write(`GET / HTTP/1.1\r\nHost: ${host}\r\nAccept: text/html\r\nConnection: close\r\n\r\n`);
    let body = "";
    stream.setEncoding("utf8");
    for await (const chunk of stream) body += chunk;
    assert.match(body, /^HTTP\/1\.1 (200|30[1278]) /);
    const cleaned = body.includes('<style id="fw3-guard-elements">');
    console.log(host, body.split("\r\n")[0], { cleaned, bytes: body.length });
    assert(cleaned, host);
  }
  profile = await mkdtemp(join(tmpdir(), "fw3guard-global-chrome-"));
  const chrome = join(process.env.ProgramFiles, "Google", "Chrome", "Application", "chrome.exe");
  const { stdout } = await promisify(execFile)(chrome, [
    "--headless", "--no-first-run", "--disable-extensions", "--disable-background-networking",
    `--user-data-dir=${profile}`, `--ignore-certificate-errors-spki-list=${pin}`,
    `--proxy-pac-url=http://127.0.0.1:${port}/fw3guard.pac`, "--dump-dom", "https://www.daum.net/"
  ], { windowsHide: true, timeout: 30000, maxBuffer: 8 * 1024 * 1024 });
  assert.match(stdout, /<style id="fw3-guard-elements">/);
  console.log("Chrome loaded Daum through the Windows HTTPS inspection engine and received the subscribed stylesheet.");
} finally {
  if (proxy?.pid && proxy.exitCode === null && proxy.signalCode === null) {
    const closed = once(proxy, "exit");
    proxy.kill();
    await closed;
  }
  guard("cert", "remove", id);
  if (profile) await rm(profile, { recursive: true, force: true, maxRetries: 8, retryDelay: 250 });
}
