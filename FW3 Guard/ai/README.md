# FW3 Guard AI

`FW3Guard-Setup.msi` installs Guard, the browser extension and the local AI worker in one upgrade.
The worker and extension stay under `%LOCALAPPDATA%\FW3 Guard\AI`.
To enable analysis, turn on Guard and open **옵션 → AI 광고 탐지 → AI로 광고 분석**.
The option starts disabled. When enabled, the worker tries the Intel NPU via
Level Zero and checks 16 reference outputs. If the loader, device or graph is
unavailable or execution fails, the process uses the same weights on the CPU
for the current and subsequent batches. It retries device selection on restart.
The browser host uses the same logic. Check the proxy worker with
`fw3guard ai status` (backend=cpu or backend=npu when ready).

## Chrome and Edge

In Guard open **옵션 → AI 광고 탐지 → 웹 확장 폴더**.
In the browser extension manager enable developer mode, choose **Load unpacked**
and select that folder. Pin FW3 Guard and reload existing tabs. Reload the
extension after an MSI update. The installer registers the native messaging
host for this extension ID in the current Windows account. It does not change
browser profiles or developer settings.

**드래그·우클릭 제한 해제** restores text selection and the browser context menu
on the current hostname. It defaults to off, persists locally and works independently
of AI and filtering. Reload existing pages after updating the extension.

Use **광고 표시 모드** to reveal previously hidden elements. Click the target
and use the wheel or 상위 / 하위 to adjust the selection. 광고 확인 hides the
element, 정상 콘텐츠 exempts it from model hiding, and 판정 취소 forgets its
label. Esc exits. The extension hides the selected element in the page, so
network requests may already have happened. The existing network filters,
site exceptions and the legacy Guard image decisions remain independent.
The picker selects an iframe as a unit. Closed shadow trees and other frame
documents are outside the picker. Dynamic layouts may change the slot identity.
A persistent ID or position under a stable container can represent a different
creative on a subsequent page. Review the site again to correct a mistake.

AI review processes the top HTTP(S) document and skips incognito tabs.
It excludes forms, editable fields, sensitive dialogs and enclosing candidates.
Unrelated elements remain eligible even with a hidden login form on the page.
These heuristics cannot identify every sensitive area. Use the site exception
to exclude a site.
Visible and nearby elements are scored in bounded batches. Only an explicit
label writes a training example. The extension sends a salted SHA-256 slot
identifier scoped to the browser profile and site origin, plus 32 quantized
features, through Native Messaging. The Windows SQLite database
`Documents/FW3 Data/FW3 Guard/browser-learning.sqlite3` holds up to 20,000
labels and one active model shared by the user's browser profiles. It has
no columns for page text, raw URLs, screenshots or image bytes. Removing the
extension may discard the profile salt. Open 판정 관리 in the extension to
review saved labels, remove one or reset all profiles' labels and model.
The picker shows the same eight-character ID prefix for saved labels.
Dimensions are estimates from quantized features, capped at 1024 pixels.
Removing one label discards trained weights and retains the remaining examples.
The AI module CLI supports `FW3GuardAI --labels 0` (eight records per page),
`--forget ID` (full ID) and `--clear-labels confirm` (irreversible).

The separate DOM model starts with the legacy network and zero weights for
the layout-specific slots. These describe frame and container types, placement,
link relationship, viewport coverage, position, child counts and image type.
The browser schedules an idle check after 100 new judgments, every five minutes
while running. Two minutes without input and more than 65% CPU idle are required
for automatic training. Use **지금 학습** to request a manual check. Identical
feature vectors are deduplicated and contradictory examples excluded. At least
100 distinct vectors, 20 per class in training and 8 per class in validation
are required. The deterministic split uses a hash of the vector. The CPU fits
24 epochs and the selected processor evaluates the candidate and previous model. Adoption
requires more true positives at 0.95, zero false positives on the holdout and
lower squared error. This is a small personal holdout, not a site-independent
accuracy guarantee. Corrections and deletions discard personalized weights
to avoid retaining a withdrawn decision. The optional automatic hiding switch
starts off and only applies to eligible images, frames and ins elements after
a model passes validation. Explicit rules work without model promotion.

- `fw3guard ai extension` prints the extension folder.
- `AI/FW3GuardAI.exe --browser-status` returns label counts and model status.
- `AI/FW3GuardAI.exe --train` runs the same guarded manual training check.
- `GuardBrowserLearning` runs synthetic training and rollback tests in a temporary database.
- `node verify-chrome.mjs <browser-exe> --review` exercises the installed extension
  in a temporary profile. Use only on an empty test database. It creates and
  removes fixture labels through the production bridge.

## Learning dashboard

Open **AI 광고 탐지** to see the extension's ad and normal labels, pending
labels and model status. Reopen the panel or select **새로 고침** after labeling.
**지금 학습** becomes available at 100 labels. Validation also requires distinct
examples of both classes. The dashboard uses the same local add-on as the
extension. The AI counters below the dashboard cover proxy traffic only.
Use `fw3guard ai learning` to read the summary or `fw3guard ai train` to
request training from the command line.

## Proxy metadata and CLI compatibility

- Only existing HTTPS inspection traffic is eligible. No new connections, page
  fetches, JavaScript injection, screenshots or uploads are needed. Direct and
  exception routes remain outside the detector.
- Static image tags in the first 256 KiB of eligible HTML and up to 4 KiB of
  image headers supply image dimensions and URL, link, class and alt-text features.
  The proxy extracts features locally. Page text, raw images and query strings
  are not handed to the worker. Form, script and template contents are skipped.
  Authenticated, cookie-bearing and private responses are excluded by header
  checks and sensitive host/path patterns. These checks cannot identify every
  sensitive page. Disable AI for browsing where analysis is unwanted.
- Guard no longer retains image previews. The CLI still provides metadata
  scores for compatibility. These scores are uncalibrated and never trigger
  blocking on their own. Proxy choices do not retrain the extension model.
- Results are scoped to the initiating site and exact image address, including
  the query. Only an explicit ad designation can block a subsequent eligible
  image request. Browser-cached images can remain visible. Normal and reset
  remove this AI block without changing subscription or security rules.
- The CLI can query 128 recent items in memory. The opt-in marker and
  up to 512 explicit SHA-256 keyed choices persist under Documents/FW3 Data/FW3 Guard.
  Use `fw3guard ai reset <id>` to remove a saved choice.
  The 64-entry queue drops candidates on contention or overflow. The NPU runs
  up to 16 samples per batch, releases the graph after 60 seconds idle and
  waits for work or proxy exit.

## Build and verification

Build the Release target `FW3GuardMsi`. CMake fetches three pinned MIT-licensed
ABI headers with SHA-256 verification. No separate AI installer is required. Run `FW3GuardAI.exe --self-test` to report the selected processor.
Build `FW3GuardAITests` and run CTest with the live AI service off.
The integration test uses temporary files and locally generated HTML and GIF
headers. No live website or production feedback is required.

```text
fw3guard ai status
fw3guard ai on
fw3guard ai list
fw3guard ai ad <id>
fw3guard ai normal <id>
fw3guard ai reset <id>
fw3guard ai reset all
fw3guard ai off
```

## Model

The 32 → 16 → 1 network uses ReLU and sigmoid. The C++ trainer reads
[UCI Internet Advertisements](https://archive.ics.uci.edu/dataset/51/internet+advertisements)
and adds synthetic placement examples to the training split only. See NOTICE.txt.
Archive SHA-256 is `EC24F1B9285079146DAD6AF5EDB1F9C1BDE3811576CC53368E60708D2165E47C`.
To regenerate the embedded weights, build `GuardAITrain` and run
`GuardAITrain.exe ad.names ad.data weights.hpp` using the two extracted files.
The reference MSVC training run held out 672 rows using seed 265. At 0.90 it
flagged 63 out of 95 ads and 3 out of 577 non-ads. These rows were collected
in 1998. The results do not establish accuracy on modern websites.
