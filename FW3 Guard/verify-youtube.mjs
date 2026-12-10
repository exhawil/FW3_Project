import { spawn } from "node:child_process";
import { mkdtemp, rm } from "node:fs/promises";
import { once } from "node:events";
import { createInterface } from "node:readline";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import assert from "node:assert/strict";

const cli = process.env.FW3_TEST_YOUTUBE_CLI ?? join(import.meta.dirname, "build", "Release", "fw3guard.exe");
const chromePath = join(process.env.ProgramFiles, "Google", "Chrome", "Application", "chrome.exe");
const profile = await mkdtemp(join(tmpdir(), "fw3guard-youtube-"));
const videos = process.argv.length > 2 ? process.argv.slice(2) : ["jNQXAC9IVRw"];
const direct = process.env.FW3_TEST_YOUTUBE_DIRECT === "1";
const shorts = process.env.FW3_TEST_YOUTUBE_SHORTS === "1";
const timingsOnly = process.env.FW3_TEST_YOUTUBE_TIMINGS_ONLY === "1";
const recommendationCount = Number(process.env.FW3_TEST_YOUTUBE_RECOMMENDATIONS || 0);
const verifyWatchMetadata = process.env.FW3_TEST_YOUTUBE_WATCH_METADATA === "1";
const inspectAudio = process.env.FW3_TEST_YOUTUBE_AUDIO === "1";
const expectedMuted = process.env.FW3_TEST_YOUTUBE_AUDIO_MUTED === "1";
let proxy, chrome, reader;

async function close(child) {
  if (child?.pid && child.exitCode === null && child.signalCode === null) {
    const exited = once(child, "exit");
    child.kill();
    await exited;
  }
}

try {
  const args = ["--headless", "--window-size=1440,960", "--disable-extensions", "--disable-background-networking", "--no-first-run",
    "--remote-debugging-pipe", `--user-data-dir=${profile}`];
  if (!inspectAudio) {
    args.push("--autoplay-policy=no-user-gesture-required");
  }
  if (direct) {
    args.push("--no-proxy-server");
  } else if (process.env.FW3_TEST_YOUTUBE_ROOT) {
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
  const media = new Set(), reelResponses = new Set(), finishedReels = new Set();
  let navStarted, mediaStartMs, playbackStartMs, nextUrl;
  let transition;
  chrome.stdio[4].setEncoding("utf8");
  chrome.stdio[4].on("data", chunk => {
    buffer += chunk;
    const frames = buffer.split("\0");
    buffer = frames.pop();
    for (const frame of frames) {
      const event = JSON.parse(frame);
      pending.get(event.id)?.(event);
      const params = event.params;
      if (event.method === "Network.requestWillBeSent") {
        const url = new URL(params.request.url);
        requests.set(params.requestId, url.hostname);
        if (transition && (url.pathname.startsWith("/youtubei/v1/") || url.pathname === "/videoplayback" || params.type === "Document")) {
          transition.network.set(params.requestId, {
            path: url.pathname, host: url.hostname, began: Math.round(performance.now() - transition.started),
            timestamp: params.timestamp
          });
        }
        if (navStarted === undefined && params.type === "Document" && params.request.url === nextUrl) navStarted = params.timestamp;
      }
      if (event.method === "Network.loadingFailed" && !params.canceled) {
        failures.push([requests.get(params.requestId), params.errorText]);
      }
      if (event.method === "Network.responseReceived") {
        const url = new URL(params.response.url);
        const host = url.hostname;
        const observed = transition?.network.get(params.requestId);
        if (observed) Object.assign(observed, {
          status: params.response.status, protocol: params.response.protocol,
          headers: Math.round((params.timestamp - observed.timestamp) * 1000),
          connect: Math.max(0, Math.round((params.response.timing?.connectEnd ?? 0) - (params.response.timing?.connectStart ?? 0))),
          ttfb: Math.max(0, Math.round(params.response.timing?.receiveHeadersStart ?? 0))
        });
        if (url.pathname === "/youtubei/v1/reel/reel_watch_sequence" && params.response.status === 200) {
          reelResponses.add(params.requestId);
        }
        if (host.endsWith(".googlevideo.com") && url.pathname === "/videoplayback") {
          media.add(params.response.status);
          if (mediaStartMs === undefined && navStarted !== undefined && [200, 206].includes(params.response.status)) {
            mediaStartMs = Math.round((params.timestamp - navStarted) * 1000);
          }
        }
      }
      if (event.method === "Network.loadingFinished" && reelResponses.has(params.requestId)) finishedReels.add(params.requestId);
      if (event.method === "Network.loadingFinished" || event.method === "Network.loadingFailed") {
        const observed = transition?.network.get(params.requestId);
        if (observed) {
          observed.finished = Math.round((params.timestamp - observed.timestamp) * 1000);
          if (params.errorText) observed.error = params.errorText;
        }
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
  if (inspectAudio) {
    await send("Target.activateTarget", { targetId });
    await send("Page.enable", {}, sessionId);
  }
  await send("Network.enable", {}, sessionId);
  const evaluate = async expression => (await send("Runtime.evaluate", { expression, returnByValue: true }, sessionId)).result.value;
  if (inspectAudio) await send("Page.addScriptToEvaluateOnNewDocument", { source: `
    window.fw3AudioEvents = [];
    for (const event of ["volumechange", "playing", "loadedmetadata"]) {
      addEventListener(event, ({target}) => {
        if (!target.matches?.("#movie_player video")) return;
        window.fw3AudioEvents.push({event, time: performance.now(), mediaTime: target.currentTime,
          muted: target.muted, volume: target.volume});
      }, true);
    }
  ` }, sessionId);
  const readAudio = () => evaluate(`(() => {
    const player = document.querySelector('#movie_player');
    const video = player?.querySelector('video');
    return {at: performance.now(), muted: video?.muted, defaultMuted: video?.defaultMuted, volume: video?.volume,
      playerMuted: player?.isMuted?.(), playerVolume: player?.getVolume?.(),
      audioBytes: video?.webkitAudioDecodedByteCount, audioEvents: window.fw3AudioEvents?.slice(-10)};
  })()`);
  async function clickElement(selector) {
    const point = await evaluate(`(() => {
      const r = document.querySelector(${JSON.stringify(selector)})?.getBoundingClientRect();
      return r?.width && r?.height ? {x: r.x + r.width / 2, y: r.y + r.height / 2} : null;
    })()`);
    if (!point) return false;
    await send("Input.dispatchMouseEvent", { ...point, type: "mouseMoved" }, sessionId);
    const options = {...point, button: "left", clickCount: 1};
    await send("Input.dispatchMouseEvent", {...options, type: "mousePressed"}, sessionId);
    await send("Input.dispatchMouseEvent", {...options, type: "mouseReleased"}, sessionId);
    return true;
  }
  async function clickRecommendations(startVideo) {
    let from = startVideo;
    const seen = new Set([from]);
    const initialDocument = await evaluate("performance.timeOrigin");
    for (let step = 0; step < recommendationCount; step++) {
      let link;
      const expected = videos[step + 1];
      for (let tries = 0; tries < 120 && !link; tries++) {
        link = await evaluate(`(() => {
          const seen = new Set(${JSON.stringify([...seen])});
          const target = ${JSON.stringify(expected ?? null)};
          for (const anchor of document.querySelectorAll('#related a[href^="/watch?"]')) {
            const id = new URL(anchor.href).searchParams.get('v');
            if (!id || seen.has(id) || (target && id !== target)) continue;
            const rect = anchor.getBoundingClientRect();
            if (rect.width < 20 || rect.height < 15) continue;
            anchor.scrollIntoView({block:'nearest'});
            const bounds = anchor.getBoundingClientRect();
            const x = Math.min(innerWidth - 1, Math.round((bounds.left + bounds.right) / 2));
            const y = Math.min(innerHeight - 1, Math.round((bounds.top + bounds.bottom) / 2));
            if (anchor.contains(document.elementFromPoint(x, y))) return {id, x, y};
          }
        })()`);
        if (!link) await delay(100);
      }
      assert(link, `No clickable recommendation after ${from} (target ${expected ?? "any"})`);
      await send("Input.dispatchMouseEvent", { type: "mouseMoved", x: link.x, y: link.y }, sessionId);
      const options = { x: link.x, y: link.y, button: "left", clickCount: 1 };
      const audioBefore = inspectAudio ? await readAudio() : undefined;
      await send("Input.dispatchMouseEvent", { ...options, type: "mousePressed" }, sessionId);
      transition = { started: performance.now(), network: new Map() };
      await send("Input.dispatchMouseEvent", { ...options, type: "mouseReleased" }, sessionId);
      let current, routeMs, playbackMs, previousTime, adMs, skipMs;
      const timeout = direct ? 100000 : 22000;
      while (performance.now() - transition.started < timeout) {
        current = await evaluate(`(() => {
          const player = document.querySelector('#movie_player');
          const video = player?.querySelector('video');
          const skip = [...(player?.querySelectorAll('.ytp-ad-skip-button, .ytp-ad-skip-button-modern, .ytp-skip-ad-button') ?? [])]
            .map(button => button.getBoundingClientRect())
            .find(rect => rect.width && rect.height);
          return { route: new URLSearchParams(location.search).get('v'), id: player?.getVideoData?.()?.video_id,
            time: video?.currentTime, paused: video?.paused, ad: player?.classList.contains('ad-showing'),
            skip: skip?.width && skip?.height ? {x: skip.x + skip.width / 2, y: skip.y + skip.height / 2} : null,
            document: performance.timeOrigin };
        })()`);
        const now = Math.round(performance.now() - transition.started);
        if (current?.route === link.id && routeMs === undefined) routeMs = now;
        if (current?.ad && current.route === link.id) {
          adMs ??= now;
          if (current.skip && skipMs === undefined) {
            skipMs = now;
            const opts = { ...current.skip, button: "left", clickCount: 1 };
            await send("Input.dispatchMouseEvent", { ...opts, type: "mousePressed" }, sessionId);
            await send("Input.dispatchMouseEvent", { ...opts, type: "mouseReleased" }, sessionId);
          }
        }
        if (current?.id === link.id && current.route === link.id && current.time > 0 && !current.paused && !current.ad) {
          if (previousTime !== undefined && current.time > previousTime) {
            playbackMs = now;
            break;
          }
          previousTime = current.time;
        } else previousTime = undefined;
        await delay(35);
      }
      const watchReply = () => [...transition.network.values()].find(request => request.path === "/youtubei/v1/get_watch");
      if (verifyWatchMetadata && playbackMs !== undefined) {
        for (let wait = 0; wait < 60 && !watchReply()?.finished; wait++) await delay(50);
      }
      for (const [requestId, request] of transition.network) {
        if (!request.finished || request.status !== 200 || !["/youtubei/v1/get_watch", "/youtubei/v1/player"].includes(request.path)) continue;
        try {
          const response = await send("Network.getResponseBody", { requestId }, sessionId);
          const body = response.base64Encoded ? Buffer.from(response.body, "base64").toString("utf8") : response.body;
          request.bodyBytes = Buffer.byteLength(body);
          const json = JSON.parse(body.replace(/^\)\]\}'\s*/, ""));
          const keys = new Set(["adPlacements", "playerAds", "adSlots", "adBreakHeartbeatParams", "streamingData", "videoDetails", "muteOnStart"]);
          request.fields = new Set();
          const visit = (node, parent) => {
            if (!node || typeof node !== "object") return;
            for (const [key, value] of Object.entries(node)) {
              const path = parent + (Array.isArray(node) ? "[]" : "." + key);
              if (keys.has(key)) request.fields.add(path);
              if (path.length < 300) visit(value, path);
            }
          };
          visit(json, "");
          request.fields = [...request.fields];
        } catch (error) { request.bodyError = error.message; }
      }
      const audioAfter = inspectAudio ? await readAudio() : undefined;
      console.log(JSON.stringify({ mode: direct ? "off" : "on", from, to: link.id, routeMs, playbackMs, adMs, skipMs, current,
        audioBefore, audioAfter,
        network: [...transition.network.values()] }));
      if (verifyWatchMetadata) {
        assert(watchReply()?.fields?.some(path => path.startsWith("[].watchNextResponse.")),
          `Recommendation metadata missing for ${link.id}`);
      }
      transition = undefined;
      assert(playbackMs !== undefined && current.document === initialDocument, `Same-document playback failed for ${link.id}`);
      if (inspectAudio) {
        assert(audioBefore?.muted === expectedMuted && audioAfter?.muted === expectedMuted &&
          audioAfter.playerMuted === expectedMuted && audioAfter.volume > 0 && audioAfter.audioBytes > 0,
          `Audio state changed while starting ${link.id}`);
        assert(audioAfter.playerVolume === audioBefore.playerVolume, `Player volume changed while starting ${link.id}`);
      }
      from = link.id;
      seen.add(from);
      await delay(1200);
    }
  }
  for (const video of recommendationCount ? videos.slice(0, 1) : videos) {
    navStarted = mediaStartMs = playbackStartMs = undefined;
    media.clear(); requests.clear(); failures.length = 0; reelResponses.clear(); finishedReels.clear();
    const url = shorts ? `/shorts/${encodeURIComponent(video)}` : `/watch?v=${encodeURIComponent(video)}`;
    nextUrl = `https://www.youtube.com${url}`;
    const nav = await send("Page.navigate", { url: nextUrl }, sessionId);
    assert.equal(nav.errorText, undefined);
    const readPlayer = async () => (await send("Runtime.evaluate", { returnByValue: true, expression: `(() => {
      const shorts = ${shorts};
      const candidates = [...document.querySelectorAll('video')];
      const visible = video => {
        const rect = video.getBoundingClientRect();
        return rect.width * rect.height > 0 && rect.bottom > 0 && rect.top < innerHeight;
      };
      const video = (shorts && (candidates.find(el => el.currentSrc && visible(el)) || candidates.find(el => el.currentSrc))) || candidates[0];
      const player = video?.closest('.html5-video-player') || document.querySelector('#movie_player');
      if (!${inspectAudio}) video?.play().catch(() => {});
      return {
        title: document.title, host: location.hostname,
        firstByteMs: Math.round(performance.getEntriesByType('navigation')[0]?.responseStart || 0),
        nowMs: Math.round(performance.now()),
        css: Boolean(document.querySelector('#fw3-guard-elements')?.sheet),
        time: video?.currentTime, paused: video?.paused, duration: video?.duration, videoError: video?.error?.code,
        adShowing: player?.classList.contains('ad-showing'),
        videoId: player?.getVideoData?.()?.video_id || (shorts ? location.pathname.split('/')[2] : undefined),
        playbackStatus: window.ytInitialPlayerResponse?.playabilityStatus?.status
      };
    })()` }, sessionId)).result.value;
    let result, clickedPlay;
    for (let i = 0; i < 80; i++) {
      await delay(250);
      result = await readPlayer();
      if (inspectAudio && i > 6 && result?.paused && !clickedPlay) {
        clickedPlay = true;
        await send("Runtime.evaluate", { userGesture: true, expression: "void document.querySelector('video')?.play().catch(() => {})" }, sessionId);
      }
      if (playbackStartMs === undefined && result?.time > 0 && result.videoId === video && !result.adShowing) playbackStartMs = result.nowMs;
      if (playbackStartMs !== undefined && (timingsOnly || result.time >= 3)) break;
    }
    console.log(JSON.stringify({ video, firstByteMs: result?.firstByteMs, mediaStartMs, playbackStartMs,
      audio: inspectAudio ? await readAudio() : undefined,
      result, mediaStatuses: [...media], failures: failures.slice(0, 12) }, null, 2));
    if (!direct) assert(result?.css, "YouTube did not receive the cosmetic stylesheet");
    assert(playbackStartMs !== undefined && result?.time >= (timingsOnly ? 0 : 3) && result.videoId === video && !result.adShowing,
      "The requested video did not advance");
    assert([...media].some(status => status === 206 || status === 200), "No video segment was delivered");
    if (shorts) {
      for (let i = 0; !finishedReels.size && i < 3; i++) {
        await send("Input.dispatchKeyEvent", { type: "keyDown", key: "ArrowDown", code: "ArrowDown", windowsVirtualKeyCode: 40 }, sessionId);
        await send("Input.dispatchKeyEvent", { type: "keyUp", key: "ArrowDown", code: "ArrowDown", windowsVirtualKeyCode: 40 }, sessionId);
        await delay(900);
      }
      const initial = await send("Runtime.evaluate", { returnByValue: true, expression: `(() => {
        let sequence = window.ytInitialReelWatchSequenceResponse;
        if (typeof sequence === 'string') sequence = JSON.parse(sequence);
        const entries = sequence?.entries ?? sequence?.reelWatchSequenceResponse?.entries ?? [];
        return { entries: entries.length, ads: entries.filter(row => row?.command?.reelWatchEndpoint?.adClientParams?.isAd === true).length };
      })()` }, sessionId);
      let reels = [];
      for (const requestId of finishedReels) {
        const response = await send("Network.getResponseBody", { requestId }, sessionId);
        const body = response.base64Encoded ? Buffer.from(response.body, "base64").toString("utf8") : response.body;
        const decoded = JSON.parse(body.replace(/^\)\]\}'\s*/, ""));
        const entries = decoded.entries ?? decoded.reelWatchSequenceResponse?.entries;
        if (Array.isArray(entries)) reels = reels.concat(entries);
      }
      const adCount = reels.filter(row => row?.command?.reelWatchEndpoint?.adClientParams?.isAd === true).length;
      const embedded = initial.result.value;
      console.log(JSON.stringify({ embedded, reelResponses: finishedReels.size, entries: reels.length, ads: adCount }));
      assert((reels.length > 0 || embedded?.entries > 0) && (direct || adCount + (embedded?.ads ?? 0) === 0),
        "The Shorts feed did not return an ad-free sequence");
    } else if (recommendationCount) {
      if (inspectAudio && (await readAudio())?.muted !== expectedMuted) {
        await clickElement(".ytp-mute-button");
        await delay(350);
      }
      await clickRecommendations(video);
    } else if (!timingsOnly) {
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
    }
  }
  await send("Browser.close").catch(() => {});
} finally {
  await close(chrome);
  await close(proxy);
  reader?.close();
  await rm(profile, { recursive: true, force: true, maxRetries: 8, retryDelay: 250 });
}
