import { spawn } from "node:child_process";
import { mkdtemp, rm } from "node:fs/promises";
import { once } from "node:events";
import { createInterface } from "node:readline";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import assert from "node:assert/strict";

const cli = join(import.meta.dirname, "build", "Release", "fw3guard.exe");
const chromePath = join(process.env.ProgramFiles, "Google", "Chrome", "Application", "chrome.exe");
const profile = await mkdtemp(join(tmpdir(), "fw3guard-youtube-"));
const video = process.argv[2] ?? "jNQXAC9IVRw";
let proxy, chrome, reader;

async function close(child) {
  if (child?.pid && child.exitCode === null && child.signalCode === null) {
    const exited = once(child, "exit");
    child.kill();
    await exited;
  }
}

try {
  const args = ["--headless", "--disable-extensions", "--disable-background-networking", "--no-first-run",
    "--autoplay-policy=no-user-gesture-required", "--remote-debugging-pipe", `--user-data-dir=${profile}`];
  if (process.env.FW3_TEST_YOUTUBE_ROOT) {
    proxy = spawn(cli, ["serve-inspect", "*", "", process.env.FW3_TEST_YOUTUBE_ROOT],
      { stdio: ["ignore", "pipe", "inherit"], windowsHide: true });
    reader = createInterface({ input: proxy.stdout });
    const [port] = await Promise.race([
      once(reader, "line"),
      once(proxy, "exit").then(([code]) => { throw new Error(`Test proxy exited: ${code}`); })
    ]);
    args.push(`--proxy-pac-url=http://127.0.0.1:${port}/fw3guard.pac`);
  }
  chrome = spawn(chromePath, [...args, "about:blank"],
    { stdio: ["ignore", "ignore", "ignore", "pipe", "pipe"], windowsHide: true });
  let id = 0, buffer = "";
  const pending = new Map(), requests = new Map(), failures = [];
  const media = new Set();
  chrome.stdio[4].setEncoding("utf8");
  chrome.stdio[4].on("data", chunk => {
    buffer += chunk;
    const frames = buffer.split("\0");
    buffer = frames.pop();
    for (const frame of frames) {
      const event = JSON.parse(frame);
      pending.get(event.id)?.(event);
      const params = event.params;
      if (event.method === "Network.requestWillBeSent") requests.set(params.requestId, new URL(params.request.url).hostname);
      if (event.method === "Network.loadingFailed" && !params.canceled) {
        failures.push([requests.get(params.requestId), params.errorText]);
      }
      if (event.method === "Network.responseReceived") {
        const host = new URL(params.response.url).hostname;
        if (host.endsWith(".googlevideo.com")) media.add(params.response.status);
      }
    }
  });
  async function send(method, params = {}, sessionId) {
    const command = ++id;
    let timer;
    try {
      const event = await new Promise((resolve, reject) => {
        timer = setTimeout(() => reject(new Error(`Timed out: ${method}`)), 15000);
        pending.set(command, resolve);
        chrome.stdio[3].write(JSON.stringify({ id: command, method, params, sessionId }) + "\0");
      });
      assert(!event.error, JSON.stringify(event.error));
      return event.result;
    } finally {
      clearTimeout(timer);
      pending.delete(command);
    }
  }
  const { targetId } = await send("Target.createTarget", { url: "about:blank" });
  const { sessionId } = await send("Target.attachToTarget", { targetId, flatten: true });
  await send("Network.enable", {}, sessionId);
  const nav = await send("Page.navigate", { url: `https://www.youtube.com/watch?v=${encodeURIComponent(video)}` }, sessionId);
  assert.equal(nav.errorText, undefined);
  const readPlayer = async () => (await send("Runtime.evaluate", { returnByValue: true, expression: `(() => {
    const video = document.querySelector('video');
    const player = document.querySelector('#movie_player');
    video?.play().catch(() => {});
    return {
      title: document.title, host: location.hostname,
      css: Boolean(document.querySelector('#fw3-guard-elements')?.sheet),
      time: video?.currentTime, duration: video?.duration, videoError: video?.error?.code,
      adShowing: player?.classList.contains('ad-showing'),
      videoId: player?.getVideoData?.()?.video_id,
      playbackStatus: window.ytInitialPlayerResponse?.playabilityStatus?.status
    };
  })()` }, sessionId)).result.value;
  let result;
  for (let i = 0; i < 24; i++) {
    await delay(750);
    result = await readPlayer();
    if (result?.time >= 3 && result.videoId === video && !result.adShowing) break;
  }
  console.log(JSON.stringify({ result, mediaStatuses: [...media], failures: failures.slice(0, 12) }, null, 2));
  assert(result?.css, "YouTube did not receive the cosmetic stylesheet");
  assert(result?.time >= 3 && result.videoId === video && !result.adShowing, "The requested video did not advance");
  assert([...media].some(status => status === 206 || status === 200), "No video segment was delivered");
  const seek = Math.min(result.duration - 3, result.time + 6);
  assert(seek > result.time + 1, "The test video is too short to verify seeking");
  await send("Runtime.evaluate", { expression: `document.querySelector('video').currentTime = ${seek}` }, sessionId);
  let afterSeek;
  for (let i = 0; i < 12; i++) {
    await delay(500);
    afterSeek = await readPlayer();
    if (afterSeek?.time > seek + 0.25 && afterSeek.videoId === video && !afterSeek.adShowing) break;
  }
  assert(afterSeek?.time > seek + 0.25 && afterSeek.videoId === video && !afterSeek.adShowing,
    "The requested video did not continue after seeking");
  console.log(`Reached ${afterSeek.time.toFixed(2)}s after seeking to ${seek.toFixed(2)}s.`);
  await send("Browser.close").catch(() => {});
} finally {
  await close(chrome);
  await close(proxy);
  reader?.close();
  await rm(profile, { recursive: true, force: true, maxRetries: 8, retryDelay: 250 });
}
