# RabbitEars — Handover

A native **Windows (Win32 / C++20)** IPTV player built on **libVLC**, themed to
match its two sibling apps, **`G:\SQLTerminal-Win32`** and **`G:\ManorLords-SGE`**
(dark "Claude-desktop-style" look, coral accent `#D97757`, custom title bar,
CMake + Ninja + MSVC, dependencies vendored / NuGet-provisioned with **no Visual
Studio project**). This is the single starting point for anyone (human or agent)
continuing the work — read it before touching code.

> **Location:** this is the **Windows team's** handover, kept under **`Win32/`** (with its
> companion `Win32/BACKLOG.md` and design docs in `Win32/docs/`) so it doesn't collide with the
> macOS team's edits on shared root-level files — they own **`mac/`** (`mac/README.md`) and share
> `common/` + root `docs/`. Moved here from the repo root in the 0.2.x theme-engine stream.

## Stack decision (important)

The design doc (`IPTV Player Application Design.docx`) lists a "WinUI 3 / EF Core"
table. That is a boilerplate artifact and is **overridden** by the explicit
direction to leverage the two C++ reference apps' look. RabbitEars is therefore a
**custom-drawn native Win32 / C++20 app** (GDI + Direct2D), exactly like the
siblings — *not* WinUI 3, *not* .NET/EF Core. Storage is SQLite via the C API.

| Component     | Choice                                                        |
|---------------|---------------------------------------------------------------|
| Language      | C++20, Windows SDK                                             |
| UI            | Custom Win32 chrome + Direct2D/GDI owner-draw (shared Theme.h) |
| Media engine  | libVLC 3.0.23 (VideoLAN.LibVLC.Windows NuGet, provisioned)     |
| Storage       | SQLite (vendored amalgamation, C API)                         |
| M3U parsing   | Custom parser (`src/core/M3uParser`)                          |
| Build         | CMake + Ninja + MSVC (VS 2026 Community), deps vendored        |
| Installer     | Inno Setup 6 (`packaging/installer.iss`)                       |
| Auto-update   | WinSparkle, EdDSA-signed appcast on GitHub (LIVE as of 0.1.1) |

## Current state — **v0.2.24 SHIPPED 2026-12-13** (agent control (MCP) + the 0.2.22-dev cleanups) — auto-update live once the owner pushes `a373861` · macOS **0.2.24**

### ✅ 0.2.24 — SHIPPED (2026-12-13); the appcasts committed as `a373861` — auto-update goes LIVE when the owner pushes it

**First thing next session:** `git ls-remote origin refs/heads/main` — if it is not at `a373861` or later, the appcasts
are not pushed and auto-update is NOT live: tell the owner. Then check the live feeds say `0.2.24.499`:
https://raw.githubusercontent.com/arcanii/RabbitEars/main/appcast.xml and `…/appcast-arm64.xml` (GitHub's raw cache
holds the old feed up to ~5 minutes after the push).

- **GitHub release** `v0.2.24` (https://github.com/arcanii/RabbitEars/releases/tag/v0.2.24), tag on `74ee328`, marked
  **Latest** (the mac releases are tagged `-mac` and are not), notes from `build\release-0.2.24-notes.md`. Full version
  **0.2.24.499**; origin == the release commit checked before the build and again before tagging.
- **Installers** (`build\installer\`), x64 and ARM64 built with `-DRABBITEARS_THEME_ENGINE=ON` (GUI, updater on; 0
  warnings; x64 `--selftest` ALL PASS 1006 and `scripts/agent-control-e2e.py` ALL OK; both ARM64 exes `0xAA64`); each
  carries `rabbitears-mcp.exe` (the universal one both):
  - `RabbitEars-0.2.24-setup.exe` 35,988,224 bytes — `F31C8E4B7E004C0DDC96962F73113673BC6C694781F3E06189C4D38A72A03B98`
  - `RabbitEars-0.2.24-arm64-setup.exe` 30,211,986 bytes — `87509DABCEBD4F91D68CA1533B390F9205D7D7147BDE79B3841F42702E139D99`
  - `RabbitEars-0.2.24-universal-setup.exe` 63,903,544 bytes — `671D65B0FDE52EC8D1D56B8C0BA4CF21CB1A32373F969A7A80156910289CB065`
- **Signed by the owner on the Mac with the SHORT form** — `scripts/sign-release.sh "<installer>"` from the repo root:
  its defaults (find `build-mac/sparkle/bin/sign_update`, `--account SQLTerminal`) worked first time. Both signatures
  verified on Windows (Python `cryptography` Ed25519, the key in `Win32/platform/Updater.cpp`) over the local bytes and
  over the bytes downloaded back from the release (byte-identical): each valid on its own file, invalid on the other.
- **Appcasts:** `make-appcast.ps1 -Version 0.2.24.499 -Tag v0.2.24` (x64) and `-Arch arm64` — printed url= checked; both
  enclosure URLs answer HTTP 200 with the right sizes. Committed as `a373861` — **NOT pushed when this was written**.
- The exe's VERSIONINFO reads `0.2.24.0`, as 0.2.21's reads `0.2.21.0` — the build number lives in `RE_VERSION_FULL`
  (About, the appcast), by design.

### ▶️ RESUME HERE (2026-12-13)

**Where things are:** the owner decided to ship **Windows 0.2.24** (the number mac 0.2.24 already has) as a **full
release via auto-update** — GitHub release + both appcasts — carrying agent control and the 0.2.22-dev cleanups. Their
words, in the "RabbitEars MCP testing" session that handed the release here: "Everything looks operational - we can
give it to the testers"; then here, to the sync and the commits: "yes, go ahead". How it got here: main was
fast-forwarded to the mac team's `e7ee91f` (v0.2.22-mac, v0.2.23-mac, PR #58 — mac's agent control —,
`docs/AGENT_SKILL.md`, `Win32/docs/AGENT_CONTROL_PROMPT.md`; `CatchupSync`, `GuideModel` and `PhotoCells` moved to
`common/ui/`); **agent control was ported to Windows** at the owner's word — the 🤖 block (their decisions: shared
notes made platform-aware with additive hooks in `common/mcp`; commits on main, no branch / PR); then main was
fast-forwarded again to `59214d7` (v0.2.24-mac; mac's `AgentSetup`; one i18n key), the overlaps merged by hand
(`docs/AGENT_CONTROL.md` step 2; the i18n files merged clean → 663), and committed as three: the ARM64 script fix,
agent control on Windows (with the testing session's lapsed-guide notes), and the release commit (`APP_VERSION`
0.2.24 + this handover). **The release is done — the ✅ 0.2.24 block above; only the owner's push of `a373861`
is left.**

**The owner's live check (2026-12-13):** the testing session drove `build\check-0222-agent` (tree `e541302`, from
before the fourth review) through the relay on the dev profile — the protocol, every read tool, play / stop in split,
`set_view` single / split / pip / full screen, audio and mute, a favourite round-trip, the error paths, no URL or login
in any reply — and the owner reported the live checks fine. The dev log shows agent control listening, about 50 agent
calls, and the routine HTTP/2 "Cancellation" line marked "(usually routine…)". **Not itemised by the owner, and not in
the log while that copy stayed open:** turning agent control off (step 4 in the 🤖 block) and the 🧹 cleanups' two-guide
refresh and search marking.

**Toolchain changed under us:** VS 2026 updated to MSVC **14.52.37025** (19.52); `build\` and `build-arm64\` had CMake
caches with 14.51's compiler paths ("CMAKE_C_COMPILER is not a full path…") — renamed `CMakeCache.txt.msvc-14.51`
and reconfigured. **After any VS update, reconfigure** (rename the cache; `build.cmd` re-creates it). VS 18.13 also
installs `vcvarsarm64.bat` on x64 machines, where it finds no compiler: `scripts/build-arm64.cmd` now takes
`vcvarsamd64_arm64.bat` unless `PROCESSOR_ARCHITECTURE` is ARM64.

**Next after the release (ask the owner which first; BACKLOG):** the status line stuck on "Buffering 100%"; catch-up scrubbing; C3 — owner-drawn transport controls; the tank's own frame when its dots grow;
stronger Dark / Light strip materials; the dock gutters and title bar as materials; `wordish` vs unicode61's
separators; the mac team's flags (BACKLOG 🍎, now with (8)).

**Numbers now:** `--selftest` **1006** (919 + 79 agent control + 8 lapsed-guide notes); i18n **663** × 4 (649 + mac's
12 agent keys + 2 Windows `…Win` keys); `APP_VERSION` **0.2.24** (0.2.24.495 at `59214d7`; the release build's
number is the commit count of its commit); command ids 2034–2041 used (**2040** Allow Agent
Control, **2041** Copy Claude Code Setup Command; 2042–2043 free); **`WM_APP+13` = `WM_APP_MCP`** (+12 VOD archive).

### 🤖 0.2.22-dev — agent control (MCP) on Windows (2026-12-13)

Following `Win32/docs/AGENT_CONTROL_PROMPT.md`; design and security in `docs/AGENT_CONTROL.md` (now both platforms),
the agents' skill in `skills/rabbitears/SKILL.md`. An AI agent's MCP client (Claude Code, Claude Desktop, …) runs
`rabbitears-mcp.exe`, which answers initialize / tools/list itself and forwards each tool call over a named pipe to the
running app, where the shared `common/mcp` tools run on the UI thread against `WinAgentControl`.
- **Transport — `Win32/platform/McpPipe.{h,cpp}`** (in `RabbitEarsPlatformWin`, +advapi32):
  `\\.\pipe\RabbitEars-mcp-<user SID>-<FNV-1a of the data folder>`; DACL = the user alone; no label (Medium);
  `FILE_FLAG_FIRST_PIPE_INSTANCE` (a held name → start() fails, never shares); an instance always waiting (the next
  made before a connection is handed off; one a client left at once reused); `PIPE_REJECT_REMOTE_CLIENTS`; the client's
  process must be the same user; the relay checks the server is the same user AND at no lower integrity. One accept
  thread + one overlapped-I/O thread per connection; lines go to the pipe's queue and the UI thread gets `WM_APP_MCP`
  (carries nothing); `announce()` = notify once until a drain finds the queue empty (a failed post, or a drain a throw
  ended, is announced again); replies in request order; a writer waits 5 s for a client that stops reading; `stop()`
  never waits on a client. Framing as mac's (newline, CR dropped, blank lines skipped, 1 MiB cap).
- **The app — `Win32/ui/AgentControl.{h,cpp}`:** `WinAgentControl` over `AppState`; play = `playChannelInPane` (a
  minimized window restored without focus); stop = `stopPanePlayback` (the Stop button's body, moved out of the
  WndProc); record = `toggleRecordInPane` (the Record button's body, now per pane — `onToggleRecord` calls it for the
  active pane); layout = `applyViewMode(…, askUser = false)` (new parameter: an agent's switch is refused, never asks);
  full screen = `toggleFullscreen` (a minimized window restored and video-only left first); volume = the slider's drag;
  mute = volume 0 (Windows has no mute button). Pane state from `VideoPane::lastEvent` (`PaneEvent`: Requested until the
  new stream says Playing, then Paused / Ended / Error from `WM_APP_VLC`; Stopped never clears it — libVLC posts it right
  after an error). A 5 s recording latch reports what the agent asked for until the recorder (on its worker) agrees.
  `layoutBlocked` refuses a switch that would stop a recording, a scheduled one (its own message), or one still closing
  ("still stopping"). `canWakeToRecord` = the wake setting && not a side profile. Settings ▸ AI Agents (after System…):
  **Allow Agent Control** (Yes/No, No the default; the check follows the setting `agent_control`, so a pipe that failed
  to start can still be turned off) and **Copy Claude Code Setup Command** (`claude mcp add --scope user rabbitears
  [-e "RABBITEARS_DATA_DIR=<absolute>"] -- "<dir>\rabbitears-mcp.exe"`, the name before `-e`). Started after the Terms
  gate; stopped first thing in `WM_DESTROY`; `AppState::agent` declared last.
- **The relay — `Win32/tools/McpRelay.cpp` → `rabbitears-mcp.exe`** (built always, beside `RabbitEars.exe`; in all
  three installers): binary stdio; `agent_control` read read-only from the DB (off → "turned off", no launch; no DB →
  "hasn't been set up"); launches the app only when its single-instance mutex is absent (`CreateProcessW`,
  `SW_SHOWNOACTIVATE`, out of the client's job when allowed), else waits 10 s for the pipe; a relative
  `RABBITEARS_DATA_DIR` made absolute first.
- **Shared `common/mcp` (additive; mac compiles the `#else`, unchanged):** `AppControl::layoutBlocked` (default "") and
  `canWakeToRecord` (default false); Windows wording under `#if defined(_WIN32)` (set_recording's folder, the scheduling
  descriptions, the server instructions); `kWakeNote`; `set_view` resolves and asks `layoutBlocked` before changing
  anything; 🔒 `agentPlaylistName` — see the next point. i18n: `AgentControlConfirmBodyWin`, `StatusAgentSetupCopiedWin`.
- **🔒 A credential leak found in review, fixed:** Windows named a playlist added by URL after the URL's last segment
  WITH the query (`get.php?username=…&password=…`), and `list_playlists` would have handed that to the agent. Now
  `list_playlists` cuts a name its URL contains at the query, gives the host for a script (`get.php`) or a bare path
  segment that may be a login (`…/USER/PASS`), removes `user:pass@` and masks the URL's and guide links' logins in any
  name. New playlists are named the same way (`Win32/ui/PlaylistName.h`, the GUI and `--import`): an Xtream link's
  playlist is now called after its host (`provider.example:8080`), not `get.php?…`. **Existing playlists keep their
  stored names in the app's own list** (only the agent's view is masked) — the owner may want to rename theirs.
- **Lapsed-guide notes** (written by the "RabbitEars MCP testing" session, whose dev profile's guide had ended
  2026-10-02 so both tools answered a bare `[]`): `Database::guideEndUtc(playlistId, channelId = {})` — MAX(stop_utc)
  on `idx_epg_lookup`'s prefix (~46 ms on the owner's 182k-programme guide); `whats_on` / `search_guide` add a `note`
  ONLY when their result is empty and the guide has lapsed (the playlist's guide ended / the channel's own listings
  ended / none loaded; `search_guide` names the lapsed playlists through `agentPlaylistName`); 5 checks in both
  selftests (mac's too); AGENT_SKILL's "What's on" recipe and the two tool rows. **Reviewed here** (a fifth adversarial
  agent, 2026-12-13): no Critical; one Important — whats_on's channel match is exact while the TV Guide and the search
  ignore case and an `@feed` suffix, so the note could claim "no listings for this channel" while the guide had them —
  fixed: `guideEndUtc(channel)` falls back to the normalised id (`normaliseTvgId`); and Minors acted on: the channel is
  checked first and `guideHasProgrammesAfter` (EXISTS, stops at the first row) decides "current", so the full-guide
  MAX runs only for a lapsed guide; the hint is Refresh Guide when the playlist has a guide link and Set Guide URL when
  it has none (also on the "none loaded" and per-channel notes); AGENT_SKILL's rows and the Doctor Who recipe. +3 checks
  (Windows only: the feed-suffixed id both ways, a playlist with no guide) and the times asserted. Mutation 7/7 + 6/6
  caught. Untested: a search where only some playlists' guides lapsed (the one note that names playlists — through
  `agentPlaylistName`), disabled playlists, the gap case. Left (BACKLOG 🤖): whats_on's own exact match.
- **Also:** `scripts/agent-control-e2e.py` (the real app through the relay in a scratch profile — never the real
  library); `packaging/installer.iss` (the relay in x64, arm64 and universal); README / AGENT_CONTROL / AGENT_SKILL.

**Verified:** built THEME_ENGINE=ON and OFF (GUI + updater on) from a clean export, 0 warnings; ARM64 0 warnings (both
exes machine 0xAA64); the three installers compiled with the relay in each (built BEFORE the review fixes — rebuild for
a release). `--selftest` ALL PASS **1006** (919 + 79 for agent control + 8 for the lapsed-guide notes: mac's ported JSON / time / protocol / tool checks, the Windows
wording and hooks, the pipe over a real pipe — name, DACL, same-user and integrity checks (a real Low child), framing,
order under a backed-up pipe, the 1 MiB cap, failed wake-ups and a throwing drain (lines left, or the last), stop()
with a stalled writer — and the playlist names). `scripts/agent-control-e2e.py`: ALL OK, 3 runs in a row (37 checks: launch on first call ~2–9 s,
split-pane playing / error, recording with the latch, the refused layout switch, "still stopping" (hit in every run),
guide search → schedule, series rule, favourites, volume / mute, close + relaunch, no call over 10 s, no credential /
address / "http" in any reply). **Mutation:** 19 (pipe + tools; 2 MISSED → a same-user SID test and a 20-reply order
test added, 4 more mutants caught) + 1 (the still-stopping clause, via the e2e) + 13 (review fixes; 1 MISSED — the
throw test counted a stale wake-up; fixed, its 2 mutants caught) + 8 (the fourth review's fixes, the 1 MiB cap
included — that check had been passing on a closed connection) — all caught in the end. **Found by the e2e, fixed:**
after an agent's stop, a layout switch could open applyViewMode's "stop recording?" box mid-call (the latch said
stopped, the recorder was still closing) — every call then timed out behind it. **Reviewed** by three adversarial
agents (pipe + relay; app integration; claims vs evidence): one Critical (the playlist-name leak), Importants (the
dialog race; the name could lapse; a failed wake-up stalled the queue; a Low-integrity squatter; a second launch
popping the running window) and many smaller points — acted on; a fourth re-reviewed the fixes: no Critical; two
Importants (the 1 MiB check made hollow by the new stop() check; an elevated relay refused by the integrity rule) and
Minors (a throw on the last line could stall the queue; a self-stopped pipe left half alive; names still leaking a
path login, a short `user:pass@` or a guide link's login; the relay waiting on an app that was closing; a scheduled pane
whose recorder had not started) — acted on, built, selftested and mutation-tested, not re-reviewed again. What was
left is in BACKLOG 🤖. **No test (GUI-only):**
the Settings menu, the latch, the pane states, full screen, the copy command — the e2e covers the agent-visible parts.

**The owner's check** (done on `check-0222-agent` — see RESUME HERE; the steps are kept for the next check) —
`build\check-0222-agent2\`, a copy of the clean-export build of tree
`a02ce28` (THEME_ENGINE=ON; the tree to commit, docs aside), hash-checked against it (exe SHA-256
`30FC81B357EE28DB2689FE8D8615B606FBBCC979CF50516008318FB570112858`, relay
`9933B01140C059BDBEAEF61133AA1110863CE074979C96DEFF5D4A30591F44DA`; Help ▸ About says 0.2.22.0 — an export has no git
history to count the build from). It carries the 0.2.22 cleanups too. (`build\check-0222-agent\` is the copy from
BEFORE the fourth review — tree `e541302`, exe `B0A14957…` — which the owner had open on 2026-12-13; its Settings ▸ AI
Agents menu behaves the same.) Run as profile "dev":
`powershell -File scripts\run-profile.ps1 -Exe build\check-0222-agent2\RabbitEars.exe` (its log:
`%LOCALAPPDATA%\RabbitEarsProfiles\dev\rabbitears.log`):
1. Settings (gear) ▸ **AI Agents** ▸ **Allow Agent Control** (unchecked) → a Yes/No box "Let AI agents control
   RabbitEars?" with **No** highlighted → No: nothing changes. Again → **Yes**: the status line "AI agents can now
   control RabbitEars"; the menu item is now checked.
2. **Copy Claude Code Setup Command** → "Setup command copied — paste it into PowerShell or Command Prompt"; paste into
   Notepad: `claude mcp add --scope user rabbitears -e "RABBITEARS_DATA_DIR=…\RabbitEarsProfiles\dev" -- "…\check-0222-agent2\rabbitears-mcp.exe"`.
3. (Optional — registers it in Claude Code for every project until removed) run that line in PowerShell, start a new
   Claude Code session, ask "what's playing in RabbitEars?" / "put BBC One on"; afterwards
   `claude mcp remove rabbitears --scope user`.
4. **Allow Agent Control** again → unchecked at once, "AI agent control is off". Close the app.

### ▶️ RESUME HERE (2026-09-27, evening) — superseded by the block above

**0.2.21's auto-update is LIVE:** the owner pushed the appcasts and the handover commits (origin/main = `46937c0`), and
both feeds serve 0.2.21.454 (checked; the x64 one once GitHub's 5-minute cache let go), and **the owner updated an
installed 0.2.20 to 0.2.21 through it** (2026-09-27) — confirmed end to end. **The 0.2.22 cycle began with
the owner's pick, "the cleanups batch"** — the block below: built with both theme flags (GUI included) from clean
exports, `--selftest` ALL PASS (**919**), mutation-tested, three adversarial reviews acted on. Its commit state and the
owner's live check are recorded in that block — read it before anything else.

**Next (ask the owner which first; BACKLOG):** the status line stuck on "Buffering 100%" during playback; catch-up
scrubbing; C3 — owner-drawn transport controls; the tank's own frame when its dots grow; stronger Dark / Light strip
materials; the dock gutters and title bar as materials; `wordish` vs unicode61's separators (a word right after ◆ ・ ★ …
is found but left unmarked); the mac team's flags (BACKLOG 🍎, now with (7)).

**Numbers now:** `--selftest` 919; i18n 649 × 4; `APP_VERSION` **0.2.22** (bumped with the batch); command ids
2034–2039 used (2040–2043 free); the seed prompt at the end of this file is current.

### 🧹 0.2.22-dev — the cleanups batch (2026-09-27)

Four parts, one commit each (each commit's tree built with both flags and selftested on its own):
1. **libVLC's routine HTTP/2 resets at Debug** (+ `APP_VERSION` 0.2.22). `Win32/ui/VlcLogFilter.h` `isRoutineH2Reset`:
   exactly `local stream <1–10 digits> error: Cancellation (0x8)` or `… Stream closed (0x5)` — the format string read out
   of libVLC 3.0.23's libadaptive_plugin / libhttps_plugin; peer resets and every other code keep their level.
   `VlcEngine.cpp vlcLogCb`: the session's first keeps its level with a note; the rest go to Debug (`VLC-DBG`) and are
   counted — `VlcEngine::shutdown` logs the count at Info (a stream that keeps cancelling still shows).
2. **A guide link naming several guides.** `common/core/GuideSources.h` (header-only, additive): `splitGuideUrls` (split
   only where commas / spaces precede `http(s)://`; a list drops a leading label and trailing separators; repeats
   dropped; ONE link stays as written, trimmed) and `mergeGuideSources` (each channel from the FIRST guide listing it
   with a readable start — ids as the guide joins them, `normaliseTvgId`; the first guide whole; reserved exactly).
   `onEpgRefresh`'s worker fetches and parses each ("Downloading X — guide 2 of 3…", key `LoadingGuideSourceTag`) and
   merges; a guide that fails while others load is a results line (`EpgGuideSourceError`) and a WARN, whatever becomes
   of the store; all failing = the playlist's error, each guide's reason joined with "; "; one guide = the old path.
   Set Guide URL: `guideUrlList(text, current)` (UrlRedact) keeps a typed LIST when every link looks like a guide's or
   is already one of the playlist's stored links (a portal / website / playlist link beside a guide link → the old
   one-address rules). `addSecretsFromUrl` registers each listed guide's login. No schema change; mac untouched
   (flagged). The old BACKLOG claim that a list fails with "Invalid URL." was wrong — WinHTTP parses it as ONE URL and
   asks the first host for a nonsense path (the review checked `WinHttpCrackUrl`).
3. **Search marking follows the match.** `tools/fold/gen_fts_fold.py` asks SQLite for every BMP character's fold (and
   stops if plane 1 folds anything but Deseret) → `common/core/FtsFoldTable.h` (GENERATED, 1,262 entries; `--check`).
   `SearchFold.h`: `ftsFold` / `ftsFoldCodePoint` exact; `searchFold` = ftsFold + Ø Đ Ħ Ŀ Ł Ŧ, one for one — every fold the
   old one made, it still makes (checked over the BMP). `Database.cpp` `matchAt` / `markAll` / `snippetAround` take a
   `MarkFold`: Index (ftsFold; dropped accents skipped on both sides and looking back for a word start) or Like (ASCII
   case only, the whole term, no word-start rule); an excerpt never ends inside the match. `docs/EPG_SEARCH.md` §3 + §6.
4. **Docs:** BACKLOG (three items closed, the "Invalid URL." note corrected, 🍎 (2) fixed + (7) added, `wordish` left
   open), this handover, and the `XtreamCreds` comment in `common/core/XtreamClient.h` (comment only).

**Verified:** built with THEME_ENGINE=ON and OFF (GUI + updater ON) from a clean export, 0 warnings; `--selftest` ALL
PASS **919** (879 + 3 log filter + 15 guide links + 22 marking); `gen_i18n --check`, `gen_fts_fold --check`; the fold
oracle compares all 129,023 BMP + plane-1 code points with the VENDORED SQLite (trigram every one, unicode61 every one
it keeps), and checks LIKE is ASCII-only and that unicode61 keeps a dropped accent inside its word. **Mutation:** 8 (log
filter) + 19 (guide links — one MISSED: a fixture that could not see skipped id normalisation; fixed, caught) + 16
(marking) + 28 after the review fixes (split / merge / list re-anchored, snippet cut, word start — one MISSED: a
stored list holding a playlist link, which no test had; test added, caught) — all caught in the end (one of the first
19 by a crash). **GUI-only, no selftest:** the refresh worker's loop and messages, the results lines, the
prompt's list path, `addSecretsFromUrl`'s split, the log callback's note and count. **Reviewed** by three adversarial
agents (log filter + guide links; fold + marking; claims vs evidence): no HIGH. MEDIUMs — Set Guide URL keeping a
portal link as a guide; the excerpt cut splitting a spaced LIKE match (exposed by whole-term marking); the
"Invalid URL." claim; "case in every cased script" (FTS5 leaves 175 BMP capitals, e.g. Cherokee); a test message
calling Greek Ω the ohm sign — all fixed. LOWs and nits acted on (trailing separators and labels, the store-failure
path, unreadable programmes claiming channels, the reset count, the accent before a word start, plane-1 checks, the
guide-SOURCE wording in ja / zh-Hant, many comments). The fixes are built, selftested and mutation-tested — not
re-reviewed.

**Status (2026-09-30): COMMITTED** at the owner's word ("commit all"), on origin/main `46937c0`: `a33a6fe` (1),
`d1a85ff` (2), `4070283` (3) and the docs commit after them (4) — each commit's tree identical to the one built and
selftested (both flags, GUI on, from a clean export: 882 / 897 / 919 / 919). **NOT pushed** (the owner pushes).
**The owner's live check had NOT been run** (the dev profile's log has no session since the copy was made) — it is the
first thing to do next. The copy: `build\check-0222-cleanups\` (exe SHA-256
`8EF730B9AB163135C865E0230435BF33C00C886A2A19C3910B62C92F62D5D9B0`, built from the same sources before these commits,
so it says 0.2.22 (457)); run it with `powershell -File scripts\run-profile.ps1 -Exe build\check-0222-cleanups\RabbitEars.exe`:
1. play the HLS FAST channel (`*.wurl.com`) ~1 minute, close the app — the dev log
   (`%LOCALAPPDATA%\RabbitEarsProfiles\dev\rabbitears.log`) should hold ONE `Cancellation (0x8)` / `Stream closed (0x5)`
   line ending "(usually routine: …)" and, at exit, "libVLC: N more routine HTTP/2 reset line(s) this session…";
2. 📅 Set Guide URL on a playlist with a guide: append `, http://127.0.0.1:9/none.xml` → OK → Yes — "Downloading ‹name›
   — guide 1 of 2…" then "… guide 2 of 2…"; the results "‹name›: N programmes" and "‹name›: guide 2 of 2: ‹a connection
   error›"; the TV Guide still has the programmes; then remove what was added;
3. TV Guide search "news" and a 2-letter term ("ne"): marked as before (the owner's guide is English — no visible
   change expected);
4. Help ▸ About: 0.2.22.

### ✅ 0.2.21 — SHIPPED (2026-09-27); the appcasts committed as `422ecf7` — auto-update goes LIVE when the owner pushes it

**Released:** tag **`v0.2.21`** @ `6fe1164` (verified: `git ls-remote origin refs/heads/main` == HEAD before building AND
before tagging), full version **`0.2.21.454`**, GitHub release "RabbitEars 0.2.21" (notes: `build\release-0.2.21-notes.md`
— catch-up called EXPERIMENTAL, as required) with three installers — uploaded sizes match, and ALL THREE downloaded back
from the release are byte-identical to the local builds:

| installer | bytes | SHA-256 |
|---|---|---|
| `RabbitEars-0.2.21-setup.exe` (x64) | 35,642,641 | `03F4EA09692F853101E744718566125DFC0FC730493206A7C352CD17D8C40C51` |
| `RabbitEars-0.2.21-arm64-setup.exe` | 30,469,141 | `1581238CDE04B542041F5E0ED52C16B0BD764765CCC2649318EEA39881E93569` |
| `RabbitEars-0.2.21-universal-setup.exe` | 63,830,283 | `BC842F9144F3BAE18EB8D50CBF4ED88920D7A9044168F659FBECCC7C05108D54` |

The x64 build at THEME_ENGINE=ON / UPDATER=ON, `--selftest` ALL PASS (**879**) on the release commit (and both theme
flags from a clean export of that tree before it was committed); ARM64 PE machine `0xAA64` (cross-compiled, 0 warnings).
The universal installer built first time (63.8 MB). Signed by the owner on the Mac with the long form
(`SIGN_UPDATE=… SIGN_UPDATE_ARGS="--account SQLTerminal"`), from copies on their share whose bytes the signatures proved
identical; the universal installer is unsigned (in no appcast — optional). Both signatures verified on Windows against
the app's EdDSA key over the DOWNLOADED bytes (valid on their own installer, INVALID swapped). No schema change this
release (catch-up's `channel_archive` table is created on open and older builds never read it — no downgrade warning).

**What 0.2.21 contains:** `53c0464` the TV Guide's first open ~0.25 s + Refresh Guide off the UI thread · `10174c4`
catch-up playback (experimental) · `b5e141d` meter sizes, the strip-edge drag, the meter bridge · `6ffc91b` tall Bitrate
meters fill their dial · `f2ec7af` needle meters at one size, meter labels · `62502ee` an own row's meters touch ·
`98cde52` + `a592ee9` the audio needle reads the programme's level whatever the volume · `075369c` stage B (Studio LED,
Backlit LCD, VFD) · `6fe1164` stage C (skins as materials) + the tank's growing dots · docs. The blocks below are the
pre-release record.

### ⏸ STATE 2026-09-27 — what went into 0.2.21 (the record). The next cycle starts from the BACKLOG.

#### ✅ TANK OPT-IN + PHOTOREAL STAGE C (C1 frames, C2 strip) — COMMITTED (the commit after `075369c`, NOT pushed), owner-checked (2026-09-27)

On top of `075369c` (stage B — pushed by the owner). **The owner's check — PASSED (2026-09-27, the copy
`build\check-0221-stageC\`):** *"Looks good. Commit and let's get ready for a release"*; their screenshot: the Dark skin,
an own row at about Extra large — a framed Studio LED Spectrum and Bitrate, a classic LED Signal, a Silver VU on Frames,
the tank (dots off), labels on, the brushed strip. **C3 (owner-drawn transport controls) → BACKLOG** (the owner). The
tank's frame and stronger Dark / Light strips were not asked for — left in BACKLOG. The owner's decisions this round: **the tank — "Opt-in: settings"**;
**stage C — skin materials on the NEW looks only** (the classic looks and both VU faces stay byte-identical) and **the four
built-in skins upgraded IN PLACE** (asked and answered 2026-09-27).
- **The tank opt-in** — Settings ▸ Meters ▸ **"Data-flow dots grow with the meter"** (id **2039**, setting
  `buffer_scaled_dots`, OFF by default; i18n key MenuMeterTankDots, 647 keys). `BufferMeter.h` `bufferLedPitch(H, dpi,
  scaled, material)`: off = the classic grid exactly; on = the photoreal cells' pitch and gap for a meter as tall as the
  tank in the skin's material (`photoDialPx`) — so it is the classic grid at the standard height (every dpi 96–480) and
  matches the Studio LED / Backlit LCD / VFD beside it from Large up. Global like the fluid colour (the bridge's tank
  follows); a drained tank and the bridge are repainted on a toggle. The tank keeps its edge-to-edge grid — no frame.
- **Stage C1 — the new looks framed in the skin's material.** `common/ui/Skin.h` gains `enum class SkinMaterial { Flat,
  Anodised, Satin, Brass, NeonGlass }` and `Skin::material` (additive, last member — mac compiles it and draws nothing
  new; docs/SKIN_MODEL.md updated): Dark Anodised, Light Satin, Cyberpunk NeonGlass, Steampunk Brass. `Theme.h`
  `currentMaterial()` (classic build: dark→Anodised, light→Satin, so it draws what the engine's dark/light draw).
  `PhotoCells`: `photoBezelPx` = the 2-dp chrome band, or 1/16 of the meter's height when more (a Flat or unknown
  material: just the chrome band, nothing drawn); `paintPhotoBezel` — a raised frame lit from above-left (outer edge
  bright top/left, the lip into the window dark top/left), brushed streaks (anodised / satin), a polished brass sheen +
  domed rivets once the frame is >= 6 px, black glass + a neon tube in the accent once >= 3 px (a neon edge below — the
  standard tray under 125 %); the ring cached per size (only the ring's pixels). The glass cover on these looks sits
  INSIDE the frame (its shadow from the window) and leaves the frame alone (`ensureBack`: the mask's own bezel band
  painted grey over the material — found in review).
- **Stage C2 — the strip in the skin's material** (`underglow.hlsl` `applyMaterial`, `uParams.y` = the material, `z` =
  dpi/96; a static_assert pins the enum's numbers): brushed metal with a lit edge (Dark), darkening streaks + a shaded
  bevel line (Light — added light is lost on white), a riveted brass rail along the top edge over a cast-iron mottle
  (Steampunk), black glass with a faint sheen + a neon tube along the top (Cyberpunk). Integer (PCG) hashes — the same on
  every GPU. The dock gutters have no material (PSEdge unchanged). The transport controls still cover the strip's middle
  (owner-drawn controls would be a stage C3).

**Verified:** BOTH flags build with 0 warnings; `--selftest` ALL PASS (**879** — new: the tank dots (off classic;
on = the cells' pitch/gap at every height, dpi 96–480, material; classic at Standard, bigger from Large; pinned XL
150 %), the frame width, the ring (each material exactly the ring; Flat and an unknown material nothing), the frame lit
from above-left (left/right and top/bottom) + the neon tube + a 2-px frame's neon edge, the skins' materials);
**12 mutants, all caught** (tank ×3, frame/material ×9 — a first run let the pre-rewrite anchors through the script;
re-anchored and all caught). **Renders: all 96 tray/preview sheets byte-identical to `ae03dfe`'s at 30/50/72/120 dp —
every meter look, the classic tank; only the 176 strip files changed (the in-place skin upgrade)**; the classic build's
dark sheets (incl. the frames, the scaled tank) byte-identical to the engine's. Bench (144 dpi, Steampunk): a framed
Studio LED Bitrate at 120 dp ~0.2 ms a frame. **Reviewed** by three adversarial agents (the tank; stage C code; stage C
claims + renders): no high; mediums — the tank's dots 1 px coarser than the cells (now shared geometry), the glass
painting over the frames, Cyberpunk's frame invisible on the standard tray (the neon edge), SKIN_MODEL.md stale — all
fixed; lows/nits acted on (a ring-only cache, integer shader hashes, the enum pinned, brushing that varies along each
streak and blends at its seams, a smaller rivet seat, the unknown-material fallback, the translator note's 40-45 dp,
stale comments). The fixes are built, selftested, mutation-tested, rendered — not re-reviewed.

**The owner's check steps** (copy `build\check-0221-stageC\`, RabbitEars.exe SHA-256 `3271D7DE…FCE8C`; sheets
`build\stageC-renders\stageC-1..4-*.png`) — passed: (1) each skin with the three new looks (Settings ▸ Meters ▸ Look) at Standard,
Large, Extra large and in the bridge — the frame follows the skin (switch skins live); (2) the strip on each skin — the
brass rail on Steampunk, the neon tube on Cyberpunk, the lit edge on Dark, the shaded line on Light; (3) the glass cover
up (your 69 %) — the frames keep their material; (4) Settings ▸ Meters ▸ Data-flow dots grow with the meter — on at
Extra large (the tank's dots match the cells), unchanged at Standard; (5) the classic looks on every skin exactly as before.
The commit was built from a clean `git archive` export of exactly its tree, BOTH flags, selftest ALL PASS, before it
was made. **Next: the 0.2.21 release** (docs/RELEASING.md; the notes: catch-up EXPERIMENTAL; Large / Extra large meters,
the meter bridge, labels; the Spectrum needle reads the programme's level whatever the volume; the three new looks;
the skins as materials; the tank's growing dots; the guide faster).

#### ✅ PHOTOREAL STAGE B — COMMITTED (the commit after `ae03dfe`, NOT pushed), owner-checked (2026-09-27)

**The owner's check — PASSED (2026-09-27, the copy `build\check-0221-stageB\` + the four sheets):** *"Checked them all,
looks good — we can commit"* — the looks as they are (10 rows, the glow strengths, the names). **Still open:** the
buffer tank's fixed dot grid beside them (below). What stage B is:
- **Three NEW looks, appended to `MeterStyle`** (`Win32/ui/MiniMeter.h`, after VuSilver; `kMeterStyleCount` = 9):
  **Studio LED** (`StudioLed`, token `led_studio`) — rectangular LEDs in a housing: an unlit lens tinted with its own
  colour and domed, a lit lens with a hot core (toward the RAW Peak) and a rim, the key light's glint (a 1-px line one
  pixel inside the rim, top-left), a soft bloom on a dark panel; **Backlit LCD** (`BacklitLcd`, `lcd_backlit`) —
  crisp flat segments with an edge seal, unlit ones a ghost over the Dim colour, a field a shade deeper than the panel
  (on a light panel a reflective grey-green LCD), a faint spill on a dark panel; **VFD** (`Vfd`, `vfd`) — phosphor
  segments behind dark teal glass (dark on a LIGHT skin too — `meterDrawnPalette` skips the light-panel resolution for
  it), unlit anodes the Dim colour through the glass, a glow, the filament wires once the pitch is >= 6 px (Extra
  large at 100 %, Large at 150 %) and the control grid's mesh once it is >= 7 (Extra large at 150 %).
- **Cells that scale with the meter** — `Win32/ui/PhotoCells.h` (header-inline geometry): pitch = max(classic pitch,
  dialH / `kPhotoRows` (10), floored), as many whole rows as fit (10–13 at size), the block centred; Spectrum/Signal
  divide the width like the classic looks, Bitrate's history columns and Frames' bar are cells too (so ~35 history
  columns at Extra large, 150 %, where the classic look has ~70). At the standard height: the classic pitch and gap
  (not its exact grid — 9 rows where the classic has 8 at 100 %, centred).
- **A pixel rasteriser, no GDI** — `Win32/ui/PhotoCells.cpp`: each (size, colour, lit) cell shaded once into a
  per-meter LRU sprite cache (`kPhotoSpriteCap` 48; cleared when the meter leaves a photo look), a frame = the field
  fill + row copies + the glow ADDED in linear light (16-bit sRGB LUTs), windowed to fade to nothing at its reach +
  (VFD) one integer pass for the filaments and mesh. `MiniMeter.cpp`: `photoSpectrum/Signal/Bitrate/Frames` (the
  classic readings on the new grid — the classic painters are UNTOUCHED), `drawPhotoCells`, one dispatch branch in
  `onPaint`. The look codec moved header-inline into MiniMeter.h (behaviour unchanged) so --selftest round-trips it.
- Meters dialog: 9 looks (`kMtrLookCount`, static_assert vs the enum); the Glow knob on VFD always and on Studio LED
  only while the row's panel is dark (`photoPanelIsDark` — the same test the rasteriser uses; a Bg pick re-syncs the
  band). 3 i18n keys appended (**646**): MeterLookStudioLed "Studio LED", MeterLookBacklitLcd "Backlit LCD",
  MeterLookVfd "Fluorescent (VFD)" (ja スタジオ LED / バックライト LCD / 蛍光表示管 (VFD); zh-Hant 錄音室 LED / 背光 LCD /
  真空螢光顯示器 (VFD) — machine drafts). CMake: PhotoCells.cpp in RabbitEars, RabbitEarsRender AND RabbitEarsCli.
- RabbitEarsRender: the new looks go in NEW files — `looks_<skin>_<dpi>dpi_glass<nn>[_h<dp>].png` (each new look
  beside its classic twin: LED|Studio LED, LCD|Backlit LCD, Tube|VFD), `lookspreview_…`, and strips
  `strip_…_{studioled,backlitlcd,vfd}…` at every height; `--bench-paint` times all 9 looks.

**Verified:** BOTH theme flags build with 0 warnings, `--selftest` ALL PASS (**875** — 13 new: the codec round-trip;
the rows at every height × every 25 % step 100–500 % with pinned 150 % values; the columns + Signal bars; every dial
pixel drawn and nothing outside the dial; the LED lens (hot core > flat colour > rim > unlit, unlit tinted); the
glint; the glow (knob up/off, none on a light panel) and its fade to nothing at its reach; VFD glass dark / LCD field
grey-green on a light panel; LCD/VFD unlit cells follow Dim; a warm evicting cache == a fresh one == one that never
evicts; lit and unlit of one colour kept apart; a new scene drops the cache) — on the final code, OFF and ON (the
cache left at ON). **Every one of the 272 existing renders (56 standard + 72 each at 50/72/120 dp) byte-identical to
HEAD's**, after the review round too; the classic build's 12 dark sheets (the new looks' included) byte-identical to
the engine's. **Mutation-tested: 22 mutants, all caught**, each failing the check meant for it (clipping ×2, centring
×2, the pitch floor, an empty Signal bar, the codec ×2, the cache ×4 — on/off, a stale reused slot, kept across
scenes, eviction —, the light-panel glow gate, the Glow knob, the LED tint / core / glint, the glow's fade, the VFD
and LCD fields, Dim on LCD / VFD, the field fill); a first run let 3 through (loose LED-core and LCD-field bounds;
an eviction test whose reference also evicted) — the checks were strengthened and all 3 are caught now. GUI-only, no
selftest: the dialog's Glow-knob rule, the cache clear on a look change, the VFD's filaments and mesh (renders only).
**Cost** (`--bench-paint` on the final code, 144 dpi, glass off, ms a frame at 30/50/72/120 dp, Bitrate): Studio LED
0.02/0.05/0.10/0.23, Backlit LCD 0.02/0.04/0.07/0.17, VFD 0.02/0.05/0.10/0.24 — Tube 0.40/1.40/3.58/9.38, LED
0.13/0.39/0.88/2.47 (`build\stageB-renders\bench-paint.txt`).
**Reviewed** by two adversarial agents (code; claims vs evidence): no high; the claims review's mediums — a glow cut off
in a hard rectangle, a glint that did not show, three over-claiming comments, Dim ignored by two looks — all FIXED;
the lows (the Glow knob dead on a light panel, pointer arithmetic past a fully clipped glow, the cache kept after
leaving the look, test wording, positive controls) all acted on. The fixes are built, selftested and mutation-tested,
not re-reviewed.

The owner's copy was `build\check-0221-stageB\` (RabbitEars.exe SHA-256 `ED0DF902…F796` = the verified build); the
sheets are `build\stageB-renders\stageB-1..4-*.png`. The commit was built from a clean `git archive` export of exactly
its tree, BOTH flags, selftest ALL PASS, before it was made.

**Next (then):** (1) push (the owner); (2) the buffer tank — the owner chose an opt-in (done: the block above); (3)
stage C — built (the block above); then the cleanups and the 0.2.21 release when the owner says.

**0.2.21-dev on `main`** — every item below is committed, reviewed, built with BOTH theme flags, `--selftest` ALL
PASS, and **checked live by the owner**:

| commit | what | pushed |
|---|---|---|
| `53c0464` | TV Guide first open 1.4 s → 0.25 s; Refresh Guide's store + index off the UI thread | ✅ |
| `10174c4` | catch-up playback, labelled **"(experimental)"** — the 0.2.21 release notes MUST say so | ✅ |
| `b5e141d` | photoreal stage A: meter SIZE — Standard / Large / Extra large, the strip-edge drag, the meter bridge | ✅ |
| `6ffc91b` | tall Bitrate meters fill their dial (a 256-sample history) | ✅ |
| `f2ec7af` | needle meters at one size (own row + bridge); optional meter labels (Settings ▸ Meters ▸ Meter labels) | ✅ |
| `62502ee` | an own row's meters touch (the tank keeps its gap; the bridge the same) | ✅ |
| `98cde52` | the Spectrum meter's NEEDLE reads the programme's RMS level (0 VU = −18 dBFS, Sens ±12 dB) | ✅ |
| `a592ee9` | …compensating our audio session's volume (process loopback is post-volume — owner-confirmed) | ✅ |
| (after `ae03dfe`) | **photoreal stage B**: Studio LED, Backlit LCD, VFD — cells that scale with the meter | **no** |

origin/main = `ae03dfe` (the owner pushed `a592ee9` + the docs commit, 2026-09-27); the stage B commit after it is
NOT pushed. `--selftest` **875** checks, i18n **646** keys × 4. The owner's latest test copy: `build\check-0221-stageB\`
(= the stage B commit's code). The owner's dev profile last had all four meters on **LED** at Extra large (earlier: four
Silver VUs at Large with labels).

**Next, in the owner's order:** (a) ✅ pushed; (b) ✅ **photoreal stage B** — committed, owner-checked (push it; the
tank question is open — the block above); (c) stage C — skins as materials, skins driving meters (PHOTOREAL.md); (d) the cleanups (4) — multi-URL
`x-tvg-url`, marking gaps, the libVLC "Cancellation" noise, the mac flags — and BACKLOG's small finds (the status
line stuck on "Buffering 100%", catch-up scrubbing, player events without a stream generation, a hint for Meter
labels at the standard size); (e) the **0.2.21 release** when the owner says — its notes: catch-up experimental;
Large / Extra large meters, the meter bridge, labels; the Spectrum needle now reads the volume.

**For stage B (a code map made this session — verify before relying on it):**
- A look = `enum class MeterStyle { Led, Tube, Lcd, Scope, Vu, VuSilver }` (`Win32/ui/MiniMeter.h`; stage B appended
  StudioLed, BacklitLcd, Vfd — `kMeterStyleCount`) — append new looks LAST (the Meters dialog's combo index == the
  enum value). Tokens: `meterStyleToString` / `meterStyleFromString` (now header-inline in MiniMeter.h, round-tripped
  by --selftest) — ⚠️ its `default:` writes `"led"`, so a new value without a case is saved as LED. Every switch on the style: `drawCell`, the `onPaint` dispatch, `vuFaceOf`, `meterPanelColor`,
  `meterDrawnPalette`, the codecs; Dialogs.cpp `kMtrLookCount`, `kLooks[]`, `knobApplies`, `knobsForRow`,
  `knobLabelFor`; RabbitEarsRender `kStyles[]` + `kStyleNames[]` (no static_assert ties them). New i18n name keys
  (appended). Nothing in `common/` except the generated catalog.
- Today's cells: pitch `max(dpx(3),2)` — DPI only, so a taller meter only gets MORE rows; every cell is a
  `FillRect` every frame; Tube adds 3 anti-aliased GDI+ ellipses + 3 brushes per LIT cell (the cost). VuDial's
  pattern to copy: a static layer rendered once per (size, DPI, spec) into a pixel buffer, only moving parts per
  frame.
- ⚠️ **Byte-identity catch:** a new look adds a ROW to the tray and preview sheets, so those PNG files change as
  files — prove the old looks unchanged per cell (crop), or render the new looks into separate files. And since
  `98cde52` the VU/Silver-on-Spectrum renders differ from older baselines (the needle reads the level): take the
  "before" renders from the current HEAD.

**Facts established this session:** WASAPI process loopback captures AFTER our session's volume (the owner saw
the needle drop with the slider; `a592ee9` reads the session's real volume and adds it back). At tall render
heights the Silver VU's "VU" legends can differ by a few anti-aliased pixels between runs (GDI+ text) — the
standard renders never draw them. `--bench-paint` runs at 144 dpi only, the CHEAPEST case for the fixed-pitch
looks. A copy handed to the owner once was STALE — hash-check a copy's exe against the build before handing it
over.

### 0.2.21-dev — the commits in detail (2026-09-26/27)

**Committed AND pushed — origin/main = `98cde52` (the owner pushed, 2026-09-26/27): the two below, then `b5e141d`,
`6ffc91b`, `f2ec7af`, `62502ee`, `98cde52` (item (3), further down); then one more commit on top, NOT pushed (the
volume compensation, the end of this block).**
- **`53c0464` — item (1), the guide stalls** (the owner's four live checks passed): first open 1.4 s → ~0.25 s,
  Refresh Guide's store + index rebuild off the UI thread, search correct across connections,
  `bulkInsertProgrammes` never commits a broken guide; `APP_VERSION` 0.2.21.
- **`10174c4` — item (2), catch-up playback, labelled "(experimental)"** — the owner's choice after their live
  test (the timing is right — the server-local keying is confirmed; no scrubbing; checks 5–7 not run).
  **The 0.2.21 release notes must call catch-up experimental.**
- Each was built from a clean `git archive` export of exactly the committed tree, BOTH theme flags,
  `--selftest` ALL PASS (779 / 843), before it was committed (see the trap list: the working tree may not
  be swapped in place).

**Committed and pushed — `b5e141d`, item (3), photoreal stage A (meter SIZE) (2026-09-26)**
(22 files — 20 of code, HANDOVER + PHOTOREAL: `Win32/ui/MeterTray.h`, `Win32/ui/MeterBridge.{h,cpp}`, the strip-edge drag + the Settings ▸ Meters
submenu in `MainWindow*.cpp` / `MainWindowInternal.h`, the mirrors in `MiniMeter` / `BufferMeter`,
`RabbitEarsRender` `--meter-height` / `--bench-paint`, CMake, 8 i18n keys, the tray tests, these docs). Three
review rounds and a small fourth, every finding acted on. **Re-verified on exactly the committed code
(2026-09-26, late):** BOTH flags build with 0 warnings (OFF from a clean `git archive` export); `--selftest` ALL
PASS (**853** each); `gen_i18n --check` OK (**639** keys); the 56 standard-height renders byte-identical to
HEAD's (a clean export of `10174c4` rendered beside it). **The owner's check (dev profile, the copy
`build\check-0221-meters\`):** *"Large Meter look very good"* (screenshot: the own row above the transport
buttons, all four meters + the tank, the VU numerals legible); the other checks were not reported one by one —
the owner asked to commit. ⚠️ The copy handed over the session before was STALE (built before `10174c4`'s
"(experimental)" labels); it was refreshed from the verified build before the owner ran it — check a copy's
exe against the build (hash) before handing it over. **Known in that commit, fixed by the next:** at Extra
large and in a large bridge, the Bitrate meter's LED/LCD/Tube looks leave an empty band on the dial's left
(the history kept 64 samples: 20 px at 72 dp, 250 px at 120 dp, at 150 %).

**Committed and pushed — `6ffc91b`, the Bitrate history fix (2026-09-26)** — found while the
owner tested stage A; the owner chose two commits and accepted the cost below. The ring 64 → 256 samples
(`kBitrateHistory`, beside `kMeterHeightMax` in `Win32/ui/MeterTray.h`, with `bitrateColumnPx` — the column
width `paintBitrate` now uses); the Scope trace keeps the newest 64 (`kScopeHist`); the bridge's twin starts
with the tray meter's history (`miniMeterSetMirror`); a selftest checks every scaling 100–500 % (148 columns
over the whole width at 115 %, the worst; mutation-tested — a 128-sample ring FAILS it); RabbitEarsRender
fills a Bitrate history first at non-standard heights (`renderMini`'s `fullHistory`; never the preview) and
`--bench-paint` fills it off the clock (its warm-up otherwise unchanged). **Verified:** BOTH flags, 0 warnings
(OFF from a clean export of exactly this tree); `--selftest` ALL PASS (**854** each); the 56 standard renders
byte-identical to `b5e141d`'s; at 72 / 120 dp an A/B (the same tool and feed, ring 64 vs 256) differs ONLY in
the Bitrate band of the LED/LCD/Tube rows. **Cost** (ms a frame, the min of two `--bench-paint` runs, a
Tube-look Bitrate at 120 dp): 5.7 → 10.7 (100 %), 6.8 → 15.5 (115 %), 5.9 → 9.6 (150 %); LED/LCD at 120 dp
1.4–1.9 → 2.5–4.3; Standard / Large unchanged; the owner's set at 72 dp 2.10 → 2.13. Two adversarial review
rounds, no high/medium, every finding acted on (round 2's comment and test-bound tweaks built, selftested and
mutation-tested, not re-reviewed). **The owner's check — PASSED (2026-09-27, all four meters LED at Extra large,
the `check-0221-volume` copy): *"Bitrate is good"*** — the dial fills edge to edge. (Not reported separately: the
bridge opened during playback showing the tray's graph at once.)

**Committed and pushed — `f2ec7af`: needle meters at one size + meter labels (the owner's asks
after seeing Large, 2026-09-26: *"should the meters all be the same size? We should have labels as an option"*).**
The owner chose:
(a) in the own row (Large and up) and the bridge ONLY, a needle look (VU needle, Silver VU) takes its
instrument's natural width — `VuDial.h` `vuDialWindow` (the two face builders now place their window by it) /
`vuDialNaturalWidth`, `MiniMeter.h` `miniMeterNaturalWidth` (+ `meterChromePx`, `vuFaceOf` moved there) — so
identical dials are identical (before, each frame took its kind's width: uneven faceplate, and the narrow Signal
meter squeezed a Silver dial); cell looks keep their kind widths; the standard tray untouched. A side effect:
at Extra large the four needle meters now fit where Spectrum used to drop. (b) Labels: Settings ▸ Meters ▸ Meter
labels (id 2038, setting `meter_labels`, OFF by default) — each meter's short name (Spectrum / Signal / Bitrate
/ Frames / Data flow: the dialog's "Audio spectrum" / "Signal strength" were cut off under a Large needle meter)
in capitals, tracked out, the theme's muted text + a hairline shadow below-right, in a 14-dp row under an own row
(`MeterTray.h` `labelPx` through every own-row function: strip, cap, drag) and under the bridge's meters
(`Win32/ui/MeterLabels.{h,cpp}`); none in the standard strip (no room), none under a hidden tank. The skin strip
prints them INSIDE its animated frame (a new overlay callback on `skin::paintSkinStrip`, before the blit — no
flicker); the plain strip after its fill. RabbitEarsRender: `--meter-labels`, needle looks at their own width at
non-standard heights, a `silver_glass60` strip there. 4 i18n keys (643: MenuMeterLabels, MeterLabelSpectrum /
Signal / Frames; Bitrate and Data flow reuse the dialog's). **Verified:** BOTH flags 0 warnings (OFF from a clean
export of the tree); `--selftest` ALL PASS (**858** each — 4 new: the label row's geometry, the needle width's
exact aspect/margins at every height and its pinned values; 6 mutations, all caught); the 56 standard renders
byte-identical to `6ffc91b`'s, the classic build's 12 too. One adversarial review (no high; its medium — a
hidden tank kept its "DATA FLOW" label, and right-click Hide did not relayout the strip — fixed; lows and nits
acted on; the fixes built and verified, not re-reviewed). **Left:** with the bridge closed, the menu item shows
no change at the standard height (labels need an own row) — no hint in the menu (BACKLOG); the owner: "labels not
visible (this is ok)". **The owner's checks — ALL SIX PASSED (copy `build\check-0221-labels\`, 2026-09-26;
screenshot: Large, four Silver VUs + labels):** (1) Large, four identical needle frames — *"Large meters good"*;
(2) the labels on/off — *"Meter labels good"*; (3) the tank's right-click Hide takes its label, Show brings it
back; (4) the bridge's labels follow a resize; (5) 日本語 and a skin switch with labels on; (6) the standard size
as before. The owner then asked for the meters **touching (no gap)** — the next commit.

**Committed and pushed — `62502ee` (i) the meters touching, then `98cde52` (ii) the audio needle; the
owner's checks ALL PASSED (copy `build\check-0221-audio\`, 2026-09-26):**
- **(i) The own row's meters touch** (the owner: "we can make them touching (no gap)"): `MeterTray.h`
  `trayMeterGapPx` — 0 in an own row, 6 dp inline as always (the standard tray byte-identical); the tank keeps
  its distance; the bridge's meters touch at every size (the tank keeps dp(8)); labels inset 2 dp so two
  cells that now touch never read as one word. Snapshot of this change alone: tree `3ab9990` (commit it first).
- **(ii) The Spectrum meter's NEEDLE reads the programme's level** (the owner: "is this a volume meter? It
  doesn't really move that much. We should reset it to volume tracking"). It read the mean of the 16 FFT bands'
  dB levels (each a band's peak bin, -72..-12 dBFS, eased), under the needle's own lag. Now `SpectrumTap` also
  computes each ~21-ms window's RMS of the louder channel, sine-calibrated dBFS (`rmsDbfs`); the sink passes it
  (`miniMeterPushLevel`, thread-safe, mirrored to the bridge); the needle eases its AMPLITUDE with the VU
  ballistics (~300 ms) and shows it in dB — 0 VU at -18 dBFS (EBU alignment), the Sens knob ±12 dB
  (`vuReadingOfDbfs`); a level held while the meter was hidden is dropped when its timer restarts (else
  leaving fullscreen kicked the needle). Cell looks still draw the bands. Renders: only the Spectrum needles
  moved (40 files, all inside the VU/Silver Spectrum needle areas; the 16 LED strips byte-identical).
- **Verified:** BOTH flags 0 warnings; `--selftest` ALL PASS (**861** — new: the level's calibration, the VU
  reading and the Sens law, the row gap; 10 mutations over two rounds, all caught). One adversarial review of
  both — its mediums acted on (the hidden-meter kick, dB-domain ballistics → amplitude, the lopsided Sens law →
  ±12 dB); the fixes built, mutation-tested, not re-reviewed.
- **The owner's checks — ALL SIX PASSED (2026-09-26):** (1) the meters touch — "looks good"; (2) the Spectrum
  needle swings on speech — "looks good"; (3) the volume slider 100 % → 50 %: **the needle DROPS** — the capture
  is AFTER the app's volume (process loopback after the session volume libVLC's WASAPI output sets), so the
  needle reads the programme only at 100 %; (4) leaving fullscreen: no kick; (5) Sens shifts it; (6) labels
  under touching meters stay separate.
- **Committed, NOT pushed — the commit after `98cde52`: the owner's decision (2026-09-26), the needle shows the
  PROGRAMME's level whatever the volume slider.** Built (tree `7f51bca`): the capture thread finds this process's audio session on the default render
  device (console role) every ~2 s (`findOurSession`: sessions whose `IAudioSessionControl2::GetProcessId` is
  ours, the loudest active one) and reads its `ISimpleAudioVolume` volume + mute EVERY window (`volumeOf`), and
  the level becomes `programmeDbfs` = the captured level minus 20·log10(volume), capped at full scale (+3.01 dBFS),
  the floor when muted / under -100 dB. So it reads the session's REAL volume — libVLC's volume law (believed v³)
  does not matter. The bands (cell looks) stay as captured. The log says the session volume on every 0.5-dB
  change ("our audio session's volume is … — the audio meter adds back … dB"). **Verified:** BOTH flags 0
  warnings; `--selftest` ALL PASS (**862**; 7 mutations of `programmeDbfs` over two rounds, all caught). Reviewed:
  its medium — a volume read only every 0.5 s made the needle kick (peg) on every slider move — fixed by
  reading the volume every window; lows acted on (the console role, the -100 dB threshold, softer comments);
  not re-reviewed. **The owner's checks — ALL FOUR PASSED (2026-09-27, copy `build\check-0221-volume\`):** (1) a steady programme, the slider 100 % →
  50 % → 20 %: the needle holds (the log shows the volume and the dB added back); (2) move the slider quickly:
  no kick; (3) mute: the needle rests; (4) the LED spectrum bars still shrink with the volume (unchanged —
  compensate them too only if the owner asks).

**Order for the next session:** (a) ✅ everything through `98cde52` pushed; the volume-compensation commit after it
NOT pushed — push it (`git ls-remote` first — the mac team pushes to `main` too); every owner check of this run
has passed (the Bitrate fix's too, 2026-09-27); (b) photoreal
stage B — new selectable looks whose LED/LCD/Tube cells scale with the meter (it also answers the Tube look's
cost at size: a Tube Bitrate ~10–15 ms a frame at 120 dp), then stage C — skins as materials, skins driving meters
(PHOTOREAL.md); (c) the cleanups (4) — multi-URL `x-tvg-url`, marking gaps, the libVLC "Cancellation" noise,
the mac flags — and the small finds in BACKLOG (the status line stuck on "Buffering 100%", catch-up
scrubbing, player events without a stream generation); (d) the 0.2.21 release when the owner says.

Snapshot trees from this work (unreferenced objects — `git gc` may prune them in ~2 weeks; all historical
now): `792dabc…` = item (1) as committed; `25eeae7…` = items 1 + 2 before stage A (item (2)'s commit was cut
from it); `517e92e…` / `45b9a3a…` = the stage-A working tree before its commit (the second with the handover's
safety-copy note; its code is exactly what was committed); `f5092c4…` / `ee04e3d…` = earlier whole-tree safety
copies.

**The owner's order (2026-09-25): (1) the guide stalls, (2) catch-up playback, (3) the photoreal
meters, (4) the small cleanups** (multi-URL `x-tvg-url`, marking gaps, the libVLC "Cancellation"
noise, the mac flags). The photoreal decisions are answered (PHOTOREAL.md, "The owner's answers"):
meters AND skins, all three size options, new selectable looks, skins drive meters. Still open from
0.2.18: the six "Lost schedule-status writes" owner checks.

### 🛠️ 0.2.21-dev — the detail (2026-09-25, catch-up updated 2026-09-26)

**(1) Guide stalls — COMMITTED 2026-09-26 (the owner's four live checks passed):**
- **First open 1.4 s → ~0.25 s — by a query, not a thread.** Measured on a copy of the owner's library
  (`RabbitEarsCli --guidebench <copy> [now]`, new): 1.2 s of the build was `channelsByPlaylist(pl.id)`
  listing and NOCASE-sorting all 410,596 rows to find the 4,795 live channels with a guide id. New
  `Database::liveGuideChannels()` reads just those through `idx_channels_tvgid`: **4.3 ms**, the same
  channels in the same order (checked on the real library by the bench, and by a selftest). The whole
  build — now `buildGuideModel` in `Win32/ui/GuideModel.{h,cpp}` (no window code, so the CLI runs it) —
  is **225 ms** for 2,476 rows / 107k programmes, 187 ms of it the programme query; coverage counts
  identical to the 0.2.20 log. **Deliberately NOT threaded:** ~0.2 s behind the loading box does not pay
  for an async open ("Show in TV Guide" and the search's jump rely on the guide existing when
  `onEpgGuide` returns). BACKLOG's "no cheaper first win exists" was wrong: the cost was the channel
  list, never `programmesInWindow`.
- **Refresh: store + search index OFF the UI thread** — `Win32/ui/EpgStore.{h,cpp}`: a joinable worker
  with its own connection (`upgradeSchema=false`) runs `bulkInsertProgrammes` per playlist, then
  `rebuildProgrammeIndex` — each its own short transaction with a 250 ms pause between, so a UI-thread
  write waiting on the lock gets in (past busy_timeout, 5 s, it would be LOST). The UI thread keeps the
  rule pass and the results (`onEpgStored` → `finishEpgRefresh`). The owner's ~2.5 s freeze (store
  0.8–1.3 s + index 1.5 s) is gone as a freeze — but a UI-thread WRITE made during one of those
  transactions (a scheduler status write, a playlist delete) still waits for it, up to ~1.5 s.
  `cancelEpgStore()` in WM_DESTROY stops it between transactions; it is joined after the players.
  While it runs, the guide search does not rebuild a stale index itself (`epgStoreRunning()`), it
  answers with LIKE.
- **Search stays correct while another connection writes** (common/, additive): `programmeSearchState()`
  now also forgets what it learnt when `PRAGMA data_version` moves (another connection committed), and
  `searchProgrammes` runs its stamp check and both statements in ONE read snapshot — before, the app's
  connection was the only writer of `epg_programmes`, and a remembered Ready would have read the old
  index against the new programmes (ids are reused) between the worker's store and its rebuild.
- **`bulkInsertProgrammes` no longer commits a broken guide** (pre-existing, found by review): after an
  error that ended the transaction (full disk, I/O, a trigger's RAISE(ROLLBACK)) it carried on in
  autocommit, committing the rest of the guide on top of the restored old one; a failed DELETE committed
  the new rows beside the old ones; a failed refresh-time write left the timestamp unchanged, so the
  search index's stamp could match the OLD index; a playlist deleted mid-refresh committed an empty guide
  and an orphan `epg_refreshed_<id>`. Now each of those — and a batch whose every row fails — keeps the
  old guide and says why in `lastError()`. A row failing on its own is still skipped (the rest commit,
  as before), now with the first failure in `lastError()`. `Database.h` spells out the two meanings of 0.
  The refresh dialog now reports a store that failed as a failure — it used to say "0 programmes".
- **The loading box is topmost only while RabbitEars is in front** (WM_ACTIVATEAPP, as the PIP; when
  demoted it is placed just below the app switched to, not above it).
- **Verified:** both theme flags build; `--selftest` ALL PASS (779, was 750); mutation-tested — removing
  the data_version check, the ended-transaction stop in the row loop, the failed-DELETE stop, the
  failed-refresh-time stop, the every-row-failed rollback, the no-such-playlist check, the partial
  store's error, or liveGuideChannels' channel-number order each fails its test. NOT covered by a test:
  the read snapshot in `searchProgrammes` (a commit cannot be landed between two statements from the
  single-threaded selftest) and anything in `Win32/ui/EpgStore` (GUI code; the CLI does not link it).
  Three adversarial review rounds, every finding fixed; round 3's fixes were mutation-tested but not
  re-reviewed. The first design (one transaction for store + index, `replaceGuides`) was dropped on
  round 1's findings: it held the write lock for the sum of both (UI writes lost past 5 s) and could
  still read stale.
- **Known limits (reviewed, left):** the loading-box demotion falls back to plain HWND_NOTOPMOST when
  `GetForegroundWindow()` is NULL or topmost (Alt+Tab, the taskbar) mid-switch; a refresh's results
  box arriving inside a user-opened modal (BACKLOG, EPG section).
- **Owner checks (dev profile):** (1) Settings ▸ Refresh Guide: the window stays usable through
  "Saving…" / "Indexing…" (move it, scroll the channel list); the same results dialog; the log's
  `EPG timings … store N ms` and `EPG search index rebuild: N ms`. (2) During a refresh, switch to
  another app: the loading box must NOT float over it; switch back: it is on top again (also over an
  open TV Guide). (3) Open the TV Guide: the log's `TV guide first-open: DB+build N ms` (was 1221).
  (4) Search in the guide during and right after a refresh: sensible results either way.

**(2) Catch-up playback — COMMITTED 2026-09-26, labelled "(experimental)" (the owner's choice); the
round-2 findings FIXED (rounds 3–8, at the end of this item).**
- **The owner's live test (2026-09-26, dev profile):** (1) the sync: "299 of 15345 live streams keep an
  archive; 299 library channels flagged", server clock Europe/Amsterdam UTC+7200 (log) ✓ — at first the
  owner saw nothing: none of their 14 favourites keeps an archive (the archived channels are UK, NL, CA,
  FR, DK, PT, IE… — BBC 1 / ITV / Channel 4 in |UK| GENERAL); (2) ↺ after UK - BBC 1 UHD ✓; (3) Saturday
  Kitchen Live played from ITS OWN START — **the server-local keying is CONFIRMED** ✓; (4) the airing
  programme offers live or from the start ✓ (the live point itself not reported); (5)–(7) not run.
  **No scrub bar:** libVLC does not treat the timeshift stream as seekable, so a catch-up plays from its
  start and cannot be scrubbed (BACKLOG — a seek would be a new timeshift request at the target time).
  **The owner's decision: ship it as experimental, label only** — "Play from the start (experimental)"
  (the popup's button now sizes to its label, the popup widens to fit), "Already aired — catch-up
  (experimental)"; **the 0.2.21 release notes must say so too.**
- **Data:** "Sync movies from provider" (`Win32/ui/VodSync` `syncArchive`) also fetches `get_live_streams`
  (up to three attempts), maps each archived stream id to the playlist's live channels (`xtreamLiveStreamId` —
  `/U/P/ID`, `/live/U/P/ID.ext`; movie/series ids are other namespaces) and replaces that playlist's
  flags in `channel_archive` (common/db: channel id → days, ON DELETE CASCADE, created on open with no
  schema version — older builds never read it); the server's zone + offset go to settings
  `archive_tz_<pid>` / `archive_utc_offset_<pid>`. Its failures never change the film sync's result: the
  status line gains " · catch-up channels: N" and/or " · catch-up info not updated (why)".
- **Play:** `playCatchup` (MainWindowData.cpp) — the playlist's login + the channel's stream id +
  `xtreamTimeshiftUrl` with the server's offset ON THE PROGRAMME'S DAY (`Win32/platform/TimeZone`,
  C++20 tzdb; the stored offset if the zone is unknown). A Channel copy with id 0: no last-channel,
  no dead-link verdict. An archive that ends/fails before Playing → "Not in the archive: …".
- **UI:** the guide popup (and right-click menus) offer "Play from the start" for a programme that has
  started, while the archive reaches its start (`guideCanPlayFromStart`) — the default button once it
  has ended; a guide row plays from the FIRST channel sharing its guide id that keeps an archive
  (`GuideRow::archiveChannel`); the guide search lists ended programmes on archive channels after the
  upcoming ones under "Already aired — catch-up" (`searchProgrammes(…, withArchive)`) — a click selects
  one, double-click / Enter opens its popup; ↺ after the name in the channel list (`channelGridSetArchive`).
- **Reviewed (two adversarial reviews, core + UI), every finding fixed:** series episodes (kind 0 on an
  Xtream playlist — 351k of the owner's 366k "live" rows) no longer read by the sync (`liveChannelUrls`
  skips /series/ and /movie/); the server clock is written only when present and within −12…+14 h (a
  probe without it can no longer turn every URL hours off); up to three attempts at the live list, a
  60 s window, no write after a cancel; stream ids only from URLs carrying the playlist's own login;
  Schedule… not offered for an ended programme; a catch-up SURVIVES the PIP swap, split→single and a
  re-buffer (`paneHasStream` / `playPaneStream`); Record during a catch-up says why it cannot; the
  "Nothing played from the archive" line is hedged (a busy line looks the same as an empty archive)
  and its played-flag is kept for the posting pane; a click on an old aired result selects it
  (double-click/Enter opens — opening on the first click let the second land on a popup button); ↺
  markers follow playlist add/delete (channel ids are reused); the search's "past" split uses the
  time the search ran. 13 i18n keys then (14 with round 3's StatusVodSyncFetchingCatchup; 638 in all now).
- **Verified (round 2; rounds 3–8 below):** both theme flags build; `--selftest` ALL PASS (810 then); mutation-tested — removing the
  stream id's 15-digit limit, the login check, the offset bounds, the archive pick's channel order, the
  "channel keeps an archive" filter on past results, or the parser's stream-id check each fails its
  test. The
  catch-up block pins the URL shape, the stream-id rules (a user named "movie" — at the PARSER only, see
  L1 below — the login check, no overflow), the date math across midnight/year and both offset signs, the offset rounding (CEST,
  Newfoundland −3:30, Nepal +5:45) and bounds, the account clock (31 February refused), the archive
  parser's spellings and failures, the table's per-playlist replace + cascade, the archive pick among
  two siblings (guide row and search agree), and search ordering on both paths. NOT testable here:
  everything in the player/guide UI, and the provider itself.
- **Owner checks (dev profile, NOTHING else playing or recording — one connection):** (1) Settings ▸
  Channels ▸ Sync movies from provider: the status ends " · catch-up channels: N" (~299); the log has
  `VOD sync: catch-up for …: 299 of 15345 live streams keep an archive; N library channels flagged;
  server clock Europe/Amsterdam, UTC+7200 s`. (2) ↺ after those channels' names in the list. (3) TV
  Guide: click a programme that aired earlier today on a ↺ channel → "Play from the start" (the default
  button) → **it must start at the programme's own beginning, not two hours off** — the one check that
  settles the server-local time zone; a scrub bar should appear. (4) The programme airing now → "Play
  from the start" (start over): what happens at the live point? (5) Guide search for something that
  aired yesterday → "Already aired — catch-up" → double-click → Play from the start. (6) Record during a
  catch-up → the message. (7) A channel whose archive is empty for that time → "Nothing played from the
  archive: …".
- **The owner's decisions:** catch-up in ALL FOUR places — the guide's aired programmes ("Play from the
  start"), "start over" on the airing one, past results in the guide search (as far back as the
  channel's archive), and a catch-up marker in the channel list. The archive flags come WITH "Sync
  movies from provider" (same no-playback gate; nothing automatic).
- **Probed on the owner's line (owner-approved, line idle; `active_cons` 0 of 1):**
  - `get_live_streams`: 15,345 streams, **299 with `tv_archive=1`** (`tv_archive_duration` days 1/2/3:
    62/99/138); all 299 are in the library by stream id (the last path segment of the channel's URL),
    282 of them with a guide id. Fields: `added, category_id, category_ids, custom_sid, direct_source,
    epg_channel_id, is_adult, name, num, stream_icon, stream_id, stream_type, tv_archive,
    tv_archive_duration`. **5.3 MB in 13.5 s — and it failed twice first** (a 60 s read timeout, then a
    connection reset): the sync must survive that and keep the previous flags.
  - Server clock: `server_info.timezone` Europe/Amsterdam; `time_now` − `timestamp_now` = +7,200 s (CEST);
    the server's `timestamp_now` agreed with this PC's clock to ±1 s.
  - **`{origin}/timeshift/{user}/{pass}/{minutes}/{YYYY-MM-DD:HH-MM}/{stream_id}.ts`, start in SERVER-LOCAL
    time, returns MPEG-TS** (HTTP 200 `video/mp2t`, the data starting mid-packet — sync byte at offset
    4) on 2 of 3 archive channels tried. The third (stream 891261, 3-day archive) answered EVERY form
    (path .ts local/UTC, path .m3u8, `streaming/timeshift.php`) with HTTP 200, `text/html`, 0 bytes — an
    advertised archive with nothing recorded then; the app must say "not in this channel's archive"
    rather than hang. The live URL of that channel played (control). `/live/…m3u8?utc=` returned the
    LIVE playlist (ignored). **Unverified:** that server-local — not UTC — is the time the archive is
    keyed on (both return data, two hours apart); the owner watching one programme settles it.
  - Probe scripts (never print the login): the session scratchpad's `catchup_probe.py`, `live_probe.py`,
    `ts_variants.py` — not in the repo (the scratchpad is per-session: gone).
- **✅ The round-2 review's findings — FIXED (2026-09-26), six more review rounds (3–8).**
  - **M1 — an open (or hidden) TV Guide kept pre-sync archive data** (owner check 3 would have failed).
    Now `GuideArchivePicks` (`Win32/ui/GuideModel`: re-reads `liveGuideChannels`, ~4 ms, keyed by
    playlist + normalised tvg-id; `GuideRow::playlistId`, `GuideSearchHit::playlistId`) and
    `epgGuideUpdateArchive` patch every row and listed result IN PLACE (no rebuild: scroll, filter and
    focus stay; nothing reallocates, so a handler inside a popup's/menu's modal loop is safe — they all
    copy first), end the search session, and re-search a results list ON SCREEN quietly, on a timer of
    its own (`kArchiveTimer` → `researchInPlace`: no "Preparing search…", the selection and the scroll kept
    exactly — a vanished one gives way to the first item if that is in view; a key or click meanwhile acts on the list as
    shown — riding the search debounce, as round 4 did, made Enter open the FIRST result; it waits out a
    double-click on the list, skips a hidden guide, and never rebuilds the search index — LIKE until the
    next session — via `onSearchBegin(mayRebuild=false)`). Driven by a NEW message,
    `WM_APP_VOD_ARCHIVE` (WM_APP+12), posted by the worker the moment a playlist's flags are written —
    before the films, which can take minutes (the ↺ markers and `playCatchup`'s `st->archiveDays` used to
    lag until WM_APP_VOD_DONE: a guide opened mid-sync offered "Play from the start" and then refused).
    The push lives in `refreshArchiveMarkers` itself, and only when `channelArchiveDays()` changed
    (usually just the first sync) — so `refreshNav` (a playlist added or deleted) reaches an open guide too.
  - **M2 — the zone NAME overrode the measured offset unchecked.** `Win32/ui/CatchupSync`
    (pure, in the CLI too): `serverZoneAgrees` (the zone's offset at the probe's timestamp, ±120 s for a
    probe straddling a DST change, equals the measured one) and `serverZoneToStore` — with a measurement,
    the probe's zone if it agrees, else the STORED one if it agrees (a probe naming a wrong zone, or
    none, does not undo a right one), else "" and the offset decides; without one, a name is stored only
    where nothing usable was (never over a kept or refused one; a stored name unknown to this PC's
    time-zone database counts as none). The clock is now written FIRST in `syncArchive`, whatever the list download
    does (it is the probe's, and the kept flags play with it).
  - **L1** `liveChannelUrls(pid, username)`: first path segment `series`/`movie` exactly (GLOB,
    case-sensitive) + at least three more '/'; for a user NAMED "series"/"movie" (the only logins that can
    lose a live URL to it — a live URL starts with `live` or the user name) that word's clause is off.
    Same 14,996 rows on the owner's library, 141 ms (was 87 ms by NOT LIKE) — on the sync worker.
  - **L4** `matchArchiveFlags`: the list's answer stands whenever at least one of the playlist's URLs
    reads as a live stream of its login ("archives elsewhere on the line, none here" clears the flags);
    only when NONE reads (a panel spelling the login with '+' in paths, another line's playlist) are the
    old flags kept — "catch-up info not updated (none of this playlist's channel URLs reads as a live
    stream of its login)". Round 3 had kept them whenever nothing matched — review 3 showed that could
    keep dead flags forever.
  - **L5** the archive pick is the sibling with the LONGEST archive, the first in channel order on a tie —
    `foldArchive` (GuideModel) and `ROW_NUMBER … ORDER BY a.days DESC, <channel order>`
    (`refreshProgrammeSearchChannels`); a random-flag cross-check on the owner's 4,795 guide channels
    found 0 differences (review 3).
  - **L6** `searchProgrammes(…, withArchive, bool* truncatedPast = nullptr)`: the aired block has a
    `limit` of its own, in ONE pass (a window function numbers the two blocks apart; a second query cost
    the whole match again). On a library copy with 300 archive channels: "news" 38 ms, "the" 75 ms, "to"
    66 ms (without catch-up 22 / 41 / 49 ms; a specific word 0.3–0.5 ms either way). With no archive
    channel in the set (`archiveInSearch_`, noted by `refreshProgrammeSearchChannels`) it is exactly the
    search without. The guide: "Upcoming programmes found: N" counts the upcoming ones only; a cut aired
    block says "Showing the first N — type more to narrow it" under its own heading.
  - **Nits:** the sync's catch-up phase says "Asking your provider which channels keep catch-up…"
    (`StatusVodSyncFetchingCatchup`, 638 keys); the PIP-swap log says "catch-up" / "(empty)" instead of
    `#0`; the VideoProc comment says `paneHasStream`; the first `utcOffsetAt` (tz database load) measured
    **7 ms** — left on the UI thread.
  - **Tests added (843 now):** live-kind /series/ and /movie/ rows, logins "Movie"/"series" (short URLs,
    trailing slash, a '/' in the query), 29 February 2026 refused / 2028 read, the login through
    `parseXtreamPlaylistUrl` (query '+' vs path '%20'/'+'), the match rule both ways, zone agree/refuse
    incl. the DST instant 2026-10-25 01:00Z, `serverZoneToStore`'s six cases, the longest/tie picks in
    guide + search + `GuideArchivePicks` (by row and by search hit), per-block limits and "more" flags on
    both search paths (and the one-flag fallback), no-archive = plain search. **Mutation-tested (24
    mutations over rounds 3–8, all caught; a 25th — judging a zone name "known here" at the probe's
    unchecked timestamp instead of now — cannot be caught on MSVC, whose tz database answers even at a
    microsecond stamp: kept as a defensive change).** The clock's log line says what the URLs will read the
    server's clock by (the zone, the measured or stored offset, or UTC) and why a zone named is not used.
  - **Left, noted (BACKLOG):** **L2** — late player events carry no stream generation (VlcPlayer
    `handleVlcEvent` posts (event, pane) only), so an event of the PREVIOUS stream processed after a new
    play marks/messages the new one: pre-existing for channels (a late Error marks the NEW channel dead),
    for catch-up the "Not in the archive" line. Fix sketch: a UI-thread request counter bumped in
    `play()`, carried in the Play command, stored by the worker AFTER the old player's events are
    detached, packed into the event's LPARAM high bits, and compared on the UI side. **L3** — a
    re-buffer / PIP swap / split→single restarts a catch-up from its start (films do the same).
    Not tested (GUI): `epgGuideUpdateArchive`, WM_APP_VOD_ARCHIVE, `researchInPlace`, the headings.
- **Build copy for the owner:** `build\check-0221-catchup\` — REFRESHED after round 8
  (`scripts\run-profile.ps1 -Exe build\check-0221-catchup\RabbitEars.exe`).

**(3) Photoreal — stage A (meter SIZE) — COMMITTED 2026-09-26 (after `10174c4`; not pushed); the owner's two
decisions TAKEN (own row; bridge stays owned); three review rounds; the owner, live: Large "very good".** The owner chose all three size routes; stage A builds them, stages B (new photoreal looks:
LED lenses whose cells scale with the meter, physical light) and C (skins as materials, skins driving
meters) follow — PHOTOREAL.md.
- **Built:** `Win32/ui/MeterTray.h` (header-only, also used by RabbitEarsRender and the CLI): the meter
  height (`meter_height`, 30..120 dp) → the strip and the tray widths (`trayWidth` = the 30-dp width ×
  height/30). **At 30 dp the meters sit inline in the 50-dp strip, exactly as before; taller, they get a
  ROW OF THEIR OWN above the transport row** (the owner's choice 1b, 2026-09-26): strip = 10 dp + meters +
  the 50-dp transport row, capped at half the video panel, the meters no taller than lets the tank (always
  shown) fit the row's width; when the limits leave no room for meters taller than standard, the standard
  strip. In the own row the meters run from the panel's left edge, the seek bar no longer yields to the
  tank, the status label takes the transport row's width. The edge drag maps the strip's top edge to a
  height (`meterHeightForStripPx`): the standard strip until an own row of taller meters fits (a detent of
  ~41 dp), then the edge follows the cursor; its range is `maxMeterHeightDp`. `layout()` uses it and records `st->stripEdge` (the strip's top 4 dp); the strip
  paints use `stripHeight(st)`. **The drag** on that band (IDC_SIZENS; a 3-dp threshold before anything
  changes; paced repaint of the strip AND its meters; `setMeterHeight` persists on release; a double-click
  resets to 30; fullscreen / video-only mid-drag cancels it to the starting height — `cancelStripDrag`).
  **Settings ▸ Meters** is a submenu: Meter setup… (`MenuMeterSetup`, a NEW key → 639), Standard / Large /
  Extra large (2034–2036, checked at 30/50/72), a grayed drag hint, Meter bridge window (2037, checked
  while open). **The bridge** (`Win32/ui/MeterBridge`, now in CMake and compiled): restored after the main
  window shows (not on a wake launch); normal rect saved/restored through Get/SetWindowPlacement, a
  saved rect used only if ≥ 120×60 dp of it is on a work area; its tank follows the tray tank's hidden
  state and its own Hide goes to the tray's `buffer_hidden`; nothing shown when no meter is on; meters no
  taller than 120 dp; relayout + repaint after the Meters dialog; theme (with RDW_FRAME) and caption
  follow skin / language switches. **Mirrors:** `bufferMeterSetMirror` now starts the twin at the tray
  tank's fill/flow/readout (it used to stay empty through a steady stream); no mirror cycles (a mirror
  gets none of its own — `isMirror`). MiniMeter's class got `CS_HREDRAW | CS_VREDRAW` (a size change
  repaints a meter whole; moves are unaffected).
- **Verified (round 1):** both theme flags build; `--selftest` ALL PASS (847 — 4 new: the standard height IS
  the historical tray at 96–192 dpi, the Large/XL numbers, the cap, the clamp; 851 with 1b's); the 56 standard-height renders
  **byte-identical** to before (checked twice). RabbitEarsRender now renders the strip at any
  `--meter-height` (and hides meters that do not fit beside the transport controls, as layout() does);
  `--bench-paint` times every look's tick+paint per frame (144 dpi, ms): at 120 dp Tube Bitrate 5.8,
  Tube Frames 5.1, LED/LCD ≤ 1.9, VU ~0.04, the tank 0.7; the owner's tray (LED Spectrum, Tube Signal,
  LCD Bitrate, VU Frames + tank) ≈ 2.2 ms/frame at 72 dp, 3.4 at 120. Review round 1 (8 findings + nits)
  acted on except the two below; **its fixes are NOT yet re-reviewed**.
- **✅ The owner's decisions (2026-09-26):** (1) the width problem — inline, a taller tray ran out of width
  beside the transport controls (the owner's four meters + tank need 481 / 784 / 1115 dp at 30 / 50 / 72;
  on a 1920 screen at 150 % Large showed 2 meters, XL 1, and the tank could cover the buffer slider) →
  **1b, an own meter row at Large+** (built; on an 1100-dp panel Large shows all four + the tank, XL drops
  Spectrum; sheet `stageA_ownrow_sheet.png`). (2) **The bridge stays an OWNED window.**
- **Review round 2 (acted on):** the bridge no longer drifts in size across launches on a monitor of
  another scaling (created ON its monitor — workspace→screen by the monitor's work-area offset — and
  `Bridge::placing` keeps the placed size through SetWindowPlacement's WM_DPICHANGED); the drag's paced
  repaint UpdateWindow()s only the five meters (not the video tiles — their erase flashed black); a
  capped strip shows a whole-dp height (`maxMeterHeightDp`) the drag can keep; hysteresis at the
  standard↔own-row switch (`meterHeightForDrag`, 6 dp either way); `finishStripDrag` saves only when the
  strip's height really changed (a capped window's drag no longer overwrites the chosen height); the
  drag's range follows a window resized mid-drag; limits of at least 1 px. **Mutation-tested:** the
  whole-dp cap, the hysteresis, the tank limit (all caught). `--bench-paint` also at glass 69 %: +5–10 %.
- **Verified after round 3's fixes:** both flags; `--selftest` ALL PASS (853); the 56 standard renders
  byte-identical (checked after every round).
- **Owner checks (dev profile, AFTER the catch-up checks; copy `build\check-0221-meters\`):** (1) Standard:
  the strip exactly as today. (2) Settings ▸ Meters ▸ Large / Extra large: the meters move to a row above
  the buttons (all four + the tank at Large on a wide window); Standard: back to today's strip. (3) Drag the
  strip's top edge (↕ cursor) up: nothing for ~40 dp, then the meters take their own row and follow the
  cursor; down past a small margin: the standard strip; the height survives a restart; double-click the
  edge: Standard. (4) Meters ▸ Meter bridge window: a resizable window of the same meters, scaling with
  it; closed stays closed, open reopens at its place at the next launch; dragged to the other monitor it
  keeps its size. (5) The bridge follows the tray: the Meters dialog's on/off, looks, palette, glass; the
  tank's right-click Hide on either hides both. (6) Open the bridge DURING playback: its tank is full at
  once. (7) A skin and a language switch with the bridge open. (8) XL + the bridge open while playing: the
  UI stays smooth.
- **The Bitrate history fix — COMMITTED right after `b5e141d`** (the STATE block has the detail): at Extra large
  and in a large bridge the Bitrate dial's left stayed empty (a 64-sample history); now 256 — Standard / Large
  and the Scope trace byte-identical.
- **Next:** the owner's glance at the Bitrate fix → push → stage B (scaled LED/LCD/Tube cells as NEW looks —
  also the Tube look's cost at size).

### ✅ 0.2.20 — SHIPPED (2026-09-25), both appcasts LIVE @ `528cd9a`

**Released:** tag **`v0.2.20`** @ `74a3b9a` (verified: `git ls-remote origin refs/heads/main` == HEAD
before building AND before tagging), full version **`0.2.20.441`**, GitHub release "RabbitEars 0.2.20"
with three installers — uploaded sizes match, and ALL THREE downloaded back from the release are
byte-identical to the local builds:

| installer | bytes | SHA-256 |
|---|---|---|
| `RabbitEars-0.2.20-setup.exe` (x64) | 35,548,064 | `B1676322F4B0E9A50EF43B06105CC381F94FD2CFD310CF04BCBF5E2220D438CB` |
| `RabbitEars-0.2.20-arm64-setup.exe` | 30,385,798 | `5707F74F3C71DE9205E688F13ECE53B80D640E8587C14C3DDE74F09DEF27A190` |
| `RabbitEars-0.2.20-universal-setup.exe` | 63,634,320 | `F0FB895028FFB4A76F0B69E0770D54BE4EA3823E3F7191E7CCB2915980510368` |

Both theme flags built and `--selftest` ALL PASS (750) on the release commit (x64); both build dirs at
THEME_ENGINE=ON / BUILD_GUI=ON; ARM64 PE machine `0xAA64` (cross-compiled). ⚠️ The **universal**
installer's first build failed — Inno's "Resource update error: EndUpdateResource failed, try excluding
the Output folder from your antivirus software (110)", a transient lock on the share, leaving a 950 KB
stub — and succeeded on a plain retry; check its size (~63.6 MB) before uploading. Signed by the owner
on the Mac with the long form (`SIGN_UPDATE=… SIGN_UPDATE_ARGS="--account SQLTerminal"`) — the new
`sign-release.sh` defaults (`5de5b83`) are still untried on the Mac; both signatures verified on
Windows against the app's EdDSA key over the DOWNLOADED bytes (valid on their own installer, INVALID
swapped). The release notes warn users not to go back to 0.2.18 or older (schema v11 triggers).

**What 0.2.20 contains:** `e300dec` dark TV-Guide scroll bars + live skin restyle · `5de5b83`
`sign-release.sh` defaults · `5b23f91` the coverage line, all-day times, the Set Guide URL playlist
warning, live-first `channelByTvgId`, and channel search on FTS5 (schema v11) · docs (`b4b32eb`,
`74a3b9a`). The block below is the pre-release record.

### 🛠️ 0.2.20 — guide polish + channel search (owner's list, 2026-09-25)

On `main` since 0.2.19: `e300dec` dark TV-Guide scroll bars + a live skin switch restyling an open
guide · `5de5b83` `sign-release.sh` finds `sign_update` and passes `--account SQLTerminal` itself.
Built for 0.2.20 (the owner picked all four; details and file pointers in BACKLOG's EPG section):
- **Guide coverage line** — "ⓘ Guide data for N of M channels with a guide ID" in the guide toolbar, a
  click explaining the rest; the counts in the diag log; "Also in your channel list, not in the guide:
  N" in the guide search. Prompted by a user who saw ~20 guide channels (their feed and playlist mostly do
  not match — the log now says so).
- **All-day programmes** — "13:00 – 13:00 (24 h)".
- **Set Guide URL warns on a playlist link** (Yes/No, No re-opens the prompt).
- **Channel search on FTS5** — **[`docs/CHANNEL_SEARCH.md`](../docs/CHANNEL_SEARCH.md)**: names only,
  kept by triggers, **schema v11**; 0.1–1 ms vs 120–180 ms on the owner's 410k channels; a **~4 s
  one-time upgrade** at the first open (logged in `db opened: … in N ms`); FTS5-less builds (≤ 0.2.18,
  mac 0.2.17) can no longer add, refresh or delete playlists or sync movies on a v11 database — the
  owner's accepted price for triggers.
- `APP_VERSION` 0.2.20.

**Committed `5b23f91`. Owner-verified live (dev profile, 0.2.20.439, 2026-09-25):** the first launch
("longer than normal, but it launched ok" — the log: `db opened … in 4797 ms incl. any schema
upgrade`), the main window's search, the coverage line and its explanation (the log: 2,473 of 3,397 ids
with rows, 924 without despite a link, 441 guide channels matching none), the guide-search note, an
all-day programme, the Set Guide URL warning, the dark scroll bars + a live skin switch. A guide search
session now starts in 8–10 ms (was ~100 ms). Both theme flags, `--selftest` ALL PASS (750); three
adversarial review rounds, all findings fixed.

### ✅ 0.2.19 — SHIPPED (2026-09-24), both appcasts LIVE @ `d2401b5`

**Released:** tag **`v0.2.19`** @ `5a2378d` (verified: `git ls-remote origin refs/heads/main` == HEAD
before building AND before tagging), full version **`0.2.19.434`**, GitHub release "RabbitEars 0.2.19"
with three installers — the uploaded sizes match, and the two per-arch assets downloaded back from the
release are byte-identical to the local builds:

| installer | bytes | SHA-256 |
|---|---|---|
| `RabbitEars-0.2.19-setup.exe` (x64) | 35,539,018 | `B74C01ADCBC32F1757C7AFEC7272452941A653EEC1F467D3CA644C83D8EE05ED` |
| `RabbitEars-0.2.19-arm64-setup.exe` | 30,374,457 | `A16F1D6A198CDD7428B9032AE8561151524F36ECCBBA96133BE4FD3C364FA6E0` |
| `RabbitEars-0.2.19-universal-setup.exe` | 63,614,899 | `A2EF1BB6A8A434C4D95E68E55D15AB9B259AE96B9623A2FBA99682AA562F9F26` |

Both theme flags built and `--selftest` ALL PASS (709) on the release commit (x64); both build dirs
cached at THEME_ENGINE=ON / BUILD_GUI=ON; the ARM64 exe's PE machine is `0xAA64` (cross-compiled — this
x64 box cannot run the ARM64 selftest). Signed by the owner on the Mac with the 0.2.18 recipe below
(`SIGN_UPDATE=… SIGN_UPDATE_ARGS="--account SQLTerminal" scripts/sign-release.sh`, first try); both
signatures verified on Windows against the app's EdDSA key over the DOWNLOADED bytes (valid on their
own installer, INVALID swapped); `make-appcast.ps1 -Tag v0.2.19` for both arches.

**What 0.2.19 contains:** `609b31b` guide-refresh progress + Set Guide URL address extraction + log
credential masking (step 1) · `0892cf4` the TV Guide's one search box — channels + FTS5 programme
search, schema v10 (step 2) · `35b8826` Greek/Romanian case folding in recording rules · docs
(`50af36c`, `7325974`, `5a2378d`). The release notes are user-facing, in the 0.2.18 style.

**Shipped with less than a full owner run:** the search's filter chip, the jump from a result and
typing over the grid (in the owner's test list, nothing reported against them — the screenshots
covered the results list); the recording-rules fold (selftest only — no Greek series rule has run).
**To watch after release:** schema v10 on other people's libraries (a table-creation migration, far
milder than v9's rewrite), and the mac team's first compile of the new `common/db` code.

### 🛠️ 0.2.19 — the owner's two EPG requests (2026-09-24)

The owner asked for **(1) full-text search in the EPG** and **(2) a calendar in the EPG** to see when a
show airs in the future. Agreed order (owner, 2026-09-24): step 1 refresh feedback + log hygiene →
step 2 a real guide search box + FTS5 programme search (descriptions INCLUDED, owner's call) → step 3
the calendar, only once there is guide data that reaches far enough ahead to fill one.

**Step 1 — DONE, owner-verified live (dev profile, 2026-09-24): "can see progress - good", Set Guide
URL "works", VOD played with its line masked.** Win32-only except one additive `common/` overload:
- **Guide refresh progress.** A running MB count while the XMLTV downloads (Win32-only
  `httpGetWithProgress`, `Win32/platform/HttpProgress.h`), a running programme count while it parses
  (new overload `parseXmltv(bytes, onProgress)` in `common/core/XmltvParser` — the one-argument form
  keeps its signature and results; mac calls only that), and the loading box now STAYS UP through the
  UI-thread store and the series-rule pass ("Saving N programmes…", "Checking your recording rules…")
  — before, it closed first and a 190k-programme store left a window that did not respond with
  nothing on screen. `updateLoadingDialog` now paints its line before returning.
- **Per-step timings in the log** (`EPG timings for "<playlist>": download … gunzip … parse … store`).
- **Set Guide URL keeps just the address** out of pasted text (`extractHttpUrl`,
  `Win32/platform/UrlRedact`): the owner had pasted `EPG Link : http://…` from the provider's email,
  which was saved as-is and failed every refresh with "Invalid URL.". A lone address is kept EXACTLY as
  typed (a password may end in `.`/`!`/`)`); text with no http(s) address gets a notice and the prompt
  reopens with the text kept. Two new i18n pairs (595 keys now).
- **🔒 The diagnostic log no longer records provider logins.** It did, in clear: an Xtream login is in
  every playlist/guide URL (query) and every stream URL (path, `/USER/PASS/123`) — all 410,154 of the
  owner's stream URLs carry it, and `play:` lines, playlist/guide lines and libVLC messages logged them.
  Now `Win32/platform/Log.cpp` masks EVERY line (`redactUrls`): user-info, credential-named query
  values and Xtream stream-path logins by shape, plus registered secrets anywhere as whole tokens
  (registered from each playlist's URLs at startup, on download/add/Set Guide URL, and a known
  account's path spelling on play/record — `Win32/platform/LogSecrets.h`). **The previous session's
  log is scrubbed at startup** (`scrubPreviousLog`, temp-file + swap, 64 MB cap, WARN on any failure)
  so the pre-fix log does not survive the upgrade. libVLC lines are no longer cut at 1,023 bytes (a cut
  could leave half a password). **Verified:** the REAL `UrlRedact.cpp`, run over all 410,154 real stream
  URLs by a throwaway harness: 0 still carry the login — by shape alone, with startup registration, and
  quoted without a scheme; the owner's own logs after the test: 0 occurrences in either file, and the
  10:57 log's three clear lines now read `username=***&password=***`. ⚠️ **The mac log sink
  (`mac/platform/Log.mm`) masks nothing** — flagged for the mac team in BACKLOG, their tree untouched.

**Verified:** both theme flags build clean at /W4, `--selftest` ALL PASS (632 checks; new blocks for
the parser progress, the masking and the URL extraction — including a pin of the path-encoding mirror
against XtreamClient's real encoder), `gen_i18n --check` OK. **Adversarially reviewed in three
rounds:** R1 (code+security, claims) 11 claims findings + 3 medium code findings (a new playlist's
guide URL not registered until the next launch; a clean guide URL losing a trailing `!`; masking
garbling unrelated words) → fixed; R2: 2 medium (lookalike URLs registering ordinary words as secrets
for the whole session; the old-log scrub was quadratic — 79 s on 16 MB) → fixed (gated registration,
single-pass replace); R3: no high/medium, 4 low + 4 nits → all fixed. Reviewed state snapshot:
tree `c0b12fe` (pre-R3 fixes). **Deferred to BACKLOG:** a warning when the pasted guide link looks
like a playlist link; the topmost loading box staying above other apps during the ~1 s store.

**What the investigation found — read before steps 2 and 3** (all measured on the owner's real data):
- **The owner's provider publishes only ~6 hours of future guide.** 192,595 programmes over 2,881
  channels; median channel horizon **5.8 h** after a refresh (p90 7.2 h; 13 channels ≥ 24 h), plus
  ~1.8 days of past. A calendar cannot show airings the provider never sends.
- **Its Xtream API publishes NO guide at all:** `get_simple_data_table` and `get_short_epg` returned
  empty lists for 18 channels across 6 regions (USA/FR/DE/CA/UK/PL) with the account authenticated
  (Active) and `get_live_streams` returning 15,345 streams. `xmltv.php` is the only source. So the
  calendar needs a SECOND guide source (today: one URL per playlist, and a refresh wipes the whole
  playlist's programmes) — or stays parked.
- **298 of 15,345 live channels have catch-up** (`tv_archive`, 1–3 days): past search results could
  be playable on those — a possible later feature, not scoped.
- **Refresh timings (two runs):** download of 61 MB **7.4–9.9 s** (75–85 % of the refresh), gunzip
  5 ms, parse 0.72 s, store **0.78–1.28 s on the UI thread**, rule pass 0 ms (no rules). The guide's
  first open: **1,221 ms** on the UI thread for 2,410 channels (46,776 programmes in its window) — the
  first measurement ever of BACKLOG's deferred "TV Guide off-thread" item.
- **Search, benchmarked on the real 192,595 programmes** (Python's SQLite 3.50, same engine): today's
  kind of scan (`LIKE`, NOCASE is ASCII-only) 29–35 ms titles / 46–70 ms with descriptions, and it
  MISSES accents and non-Latin case ("quebec" 10 titles vs 59; a Greek query 0 vs 20). FTS5: <1 ms for
  typical queries, 8–22 ms for "news". Index: titles trigram 12.6 MB (rebuild 0.34 s), titles
  unicode61 4.5 MB (0.17 s), + descriptions unicode61 +30 MB (1.21 s), + descriptions trigram 145 MB
  (4.55 s — too big). The feed has NO sub-titles, categories or episode numbers; titles 17 % non-ASCII
  (Latin accented, Greek, Cyrillic, Arabic; no CJK). **FTS5 is NOT compiled into our SQLite** on
  either platform (`CMakeLists.txt:81` — the amalgamation's `SQLITE_CORE` compiles FTS5 out unless
  `SQLITE_ENABLE_FTS5`); enabling it is one define that reaches the mac build too.
- **The guide's corner search box has no caret** (owner): it is painted, not an EDIT — step 2 replaced it.

**Step 2 — DONE, committed `0892cf4`, owner-tested live** (dev profile, build 431, 2026-09-24), plus
**`35b8826`**, a recording-rules fix found on the way. The design AND the as-built record:
**[`docs/EPG_SEARCH.md`](../docs/EPG_SEARCH.md)** (§7 = the owner's decisions).
- **One search box** — "Search channels and programmes…" — in a new guide toolbar with a **Now** button;
  the corner cell's painted type-to-filter is gone. *The owner's first live look at a TWO-box build
  ("two search bars?") changed decision §7.1 to one box.* Results replace the grid: **matching channels
  first** (in memory, by name, case- and accent-blind; its one item — selected by default, so
  "toronto, Enter" — narrows the grid and shows a **"toronto ✕" chip** in the corner; click or Esc
  clears it), then **upcoming programmes** (FTS5), title matches before description-only ones, by day,
  the match marked, "On now" badges. Click jumps to the programme in the grid; double-click / Enter
  opens the programme dialog; right-click = Play / Schedule / Record series / Show in guide.
- **Shared core (reaches the mac build):** `SQLITE_ENABLE_FTS5` on the root `sqlite3` target (mac builds
  that target too); **schema v10** — external-content FTS5 tables (titles trigram, descriptions
  unicode61), rebuilt after each guide store, stamp-checked so a stale index is never read, a v9
  database never re-runs v9's rewrite, an FTS5-less build stays at v9 and searches by LIKE;
  `Database::searchProgrammes` / `refreshProgrammeSearchChannels` / `programmeSearchState` /
  `rebuildProgrammeIndex`; `common/core/SearchFold.h` (the accent-blind fold used to mark matches —
  "quebec" marks "Québec" — and for the guide's channel matching). 14 new i18n keys (609; CJK drafts).
- **Measured live** (owner's dev profile, 201,962 programmes, 2,474 guide channels): a refresh =
  download 8.0 s, parse 0.71 s, store 0.83 s, **index rebuild 1.53 s** (its own loading-box line,
  "Indexing the guide for search…"); a search session's first query +0.1 s (the channel set);
  searches **0.3–2 ms** typical, ≤ 61 ms worst seen; the guide's first open 1.4 s. The v10 upgrade on
  a copy of the real library: 26–41 ms.
- **Owner-verified:** the results for "toronto" and "quebec" (screenshots: the channels block, marked
  titles — "Québec" included — centred labels, the shorter rows), then asked to commit. The chip, the
  jump and type-over-the-grid were in the test list; nothing was reported against them.
- **Verified:** both theme flags build, `--selftest` ALL PASS (709), `gen_i18n --check` OK; four
  adversarial review rounds on the first (two-box) build, three on the one-box rework and the folds —
  every finding fixed.
- **`35b8826` — recording rules:** `foldChar` (case-only) now folds the Greek capitals with a tonos,
  Ϊ Ϋ and final ς, and Romanian Ș Ț, so a rule for "άρης" matches "ΆΡΗΣ"; the PERSISTED episode keys
  are re-folded before comparing (so rows stored by the older fold still dedup), which needed the fold
  to be idempotent — kra (ĸ) no longer pairs with Ĺ.
- 🍎 **Not compiled with Apple clang here** — the mac team's first build of `main` with `0892cf4` is the
  first compile of the new `common/db` code on their side; flagged in BACKLOG. A mac build on it
  migrates its database to v10 (empty FTS tables; nothing on mac searches yet).

**Shipped in 0.2.19** (step 1 + step 2 + the rules fix — see the block above). **Step 3 (the
calendar) stays parked** — see "What the investigation found".

### ✅ 0.2.18 — SHIPPED (2026-09-24), both appcasts LIVE @ `2df99ea`

**Auto-update LIVE (2026-09-24):** both appcasts `0.2.18.426` committed + pushed @ `2df99ea`. Owner-signed
on the Mac (`sign_update --account SQLTerminal` — see the signing note under "Release / auto-update");
**both signatures verified on Windows against the app's EdDSA public key before publishing** (each valid
on its own installer, INVALID when swapped), both feeds HTTP 200 serving `0.2.18.426` byte-identical to
the committed blobs, and both enclosure URLs downloaded end-to-end: HTTP 200, the signed length, the
recorded SHA-256, and the signature valid on the downloaded bytes.

**Released:** tag **`v0.2.18`** @ `3c14828` (verified: `git ls-remote origin refs/heads/main` == HEAD
before building AND before tagging), full version **`0.2.18.426`**, GitHub release "RabbitEars
0.2.18" with three installers — sizes and SHA-256 (the uploaded sizes were checked against these):

| installer | bytes | SHA-256 |
|---|---|---|
| `RabbitEars-0.2.18-setup.exe` (x64) | 35,418,641 | `151087AA85325B2E7A32ABA85E3F05EF69355C6306C5FD3CEEE61CDC52AE3C30` |
| `RabbitEars-0.2.18-arm64-setup.exe` | 30,261,202 | `29949469F6E743E461981FFB19BC33D3EED4F4E95C5ADCE9D587BE6113D103B8` |
| `RabbitEars-0.2.18-universal-setup.exe` | 63,373,548 | `A32D396096994B72CB8D011AB8E2C0982329A6B6117654230D464AC9B49310A9` |

Both theme flags built and `--selftest` ALL PASS on the release commit; the ARM64 exe's PE machine is
`0xAA64`; both build dirs cached at THEME_ENGINE=ON / BUILD_GUI=ON.

✅ **The appcast step, as it actually ran** (the recipe for the next release): the owner signed on the
Mac — the first attempt failed with `sign_update not found`, because `scripts/sign-release.sh` looks
only in `./bin` and on PATH, while `sign_update` lives in the mac build dir, and because the family key
needs `--account SQLTerminal`, which the script does not pass by default. What worked, from the repo
root on the Mac:
`SIGN_UPDATE="$(ls build-mac*/sparkle/bin/sign_update | head -1)" SIGN_UPDATE_ARGS="--account SQLTerminal" scripts/sign-release.sh <installer>`.
**Since 0.2.19 the script defaults both** (it looks in `build-mac*/sparkle/bin` and passes
`--account SQLTerminal` unless `SIGN_UPDATE_ARGS` is set), so plain `scripts/sign-release.sh
"<installer>"` is enough; the long form above still works.
Then `make-appcast.ps1` twice with `-Tag v0.2.18`, each signature checked on Windows against the public
key in `Win32/platform/Updater.cpp` (Python `cryptography`, Ed25519 over the file's raw bytes), commit +
push, and both feeds + both enclosures verified.

**What 0.2.18 contains** (four commits on top of `b4b3e4c`, plus the two already pushed before):
`b5c016f` search debounce · `b4b3e4c` lost schedule-status writes · `e8886cb` RabbitEarsRender
(photoreal Phase 0) · `ad5f315` Phase 1 — the six meter defects · `aefadf2` dev side profile +
`APP_VERSION` 0.2.18 · `3c14828` the VU instruments (backlit "VU needle" + new "Silver VU", PEAK lamp
lights red in the red zone). The rows below are the pre-release record of each.

⚠️ **Shipped without an owner run:** the search debounce and the lost-status-write fix (its six owner
checks are in the "Lost schedule-status writes" block — the ordinary scheduled-recording path first);
the Light-skin meter fixes; and the final PEAK-follows-the-needle rule (no separate review pass).
**Owner-seen live before the cut:** the tank readout ("good — looks nice"), the VU dials ("look
amazing").

### ▶️ The 0.2.18 changes, as recorded before the cut (2026-07-29 → 2026-09-24)

| change | status | owner check |
|---|---|---|
| 🔎 **Search debounce** (`b5c016f`) | pushed | typing in search feels smooth; a nav click right after typing shows the node |
| 🔴→✅ **Lost schedule-status writes** (`b4b3e4c`) — flagged by the mac team; can truncate a recording or silently mark it Missed | pushed | the six checks in the "Lost schedule-status writes" block below — the ordinary scheduled-recording path FIRST, because the start order changed |
| 🖼️ **Photoreal Phase 0 — `RabbitEarsRender`**, a headless render tool | see git | none needed (dev tool; the app is unchanged) — but the **six photoreal decisions** in `docs/PHOTOREAL.md` are yours |
| 🖼️ **Photoreal Phase 1 — the six meter defects fixed** (red zone, VU shadow, tank readout, Light-skin LEDs + underglow, glow clipping) | working tree, **uncommitted** | ✅ owner, live: *"tank readout is good — looks nice"*, *"the VU meter is nicer"* (its VU parts were then superseded, below). Still unseen: the Light skin |
| 🎛️ **The VU instruments** — "VU needle" rebuilt as the owner's backlit reference meter; NEW "Silver VU" after their cassette-deck photo (`Win32/ui/VuDial`) | working tree, **uncommitted** | ✅ owner, live: *"the VU meters look amazing"*. Then, on request: the PEAK lamp lights red whenever the needle is in the red zone (every kind) — not yet seen live. See PHOTOREAL.md "The VU instruments" |
| 🧪 **Dev side profile** — `scripts\run-profile.ps1` runs a build BESIDE the installed app on a snapshot of the library (`Win32/platform/Profile.h`) | working tree, **uncommitted** | ✅ used for the checks above. Never touches the wake task or WinSparkle |
| 🔢 **`APP_VERSION` 0.2.17 → 0.2.18** (`cmake/AppVersion.cmake:11`; the mac override untouched) | working tree, **uncommitted** | bumping is not releasing — the tag + two appcasts still gate it |

**The biggest change to how this project works:** visual work no longer has to go to the owner blind.
`build\Win32\RabbitEarsRender.exe <outdir>` renders every meter look, the buffer tank and every skinned
transport strip to PNG from the REAL paint code, byte-reproducibly, and the assistant can read those
PNGs. Details, limits and the photoreal proposal: **[`docs/PHOTOREAL.md`](docs/PHOTOREAL.md)**.

### ✅ 0.2.17 — SHIPPED (2026-07-28) — the big-library release

**Released:** tag **`v0.2.17`** @ `3660441`, full version **`0.2.17.388`**; three installers on GitHub
release `v0.2.17` — x64 `35,376,445` / arm64 `30,241,924` / universal `63,319,122` bytes — **two
appcasts** (`0.2.17.388`) committed @ `fe3d872` and LIVE (both feeds HTTP 200, and both enclosure URLs
downloaded end-to-end with the byte count matching the signed length). Owner-signed on the Mac; the
two feeds cross-checked so the x64 and arm64 signatures cannot be swapped.

**The theme: the library is TEN TIMES bigger than the design assumed.** Every item traces back to the
0.2.16 on-device pass discovering a real **411,149-row** library where `docs/XTREAM_VOD.md` had
planned for 44k. `--benchdb`'s defaults still model the small shape — see BACKLOG.

| what | why | verified |
|---|---|---|
| **v8 migration fix** (`aad57f5`) | five `ALTER`s shared ONE guard, so a partial failure latched `user_version=8` over a half-migrated table and every channel query then failed to prepare — **library silently empty, permanently**. Present in the v0.2.16 binaries. | selftest |
| **`canonicalStreamUrl()` + schema v9** (`22253b6`, `9eed4ff`, `986df48`) | the m3u writes `host:80`, the VOD sync builds `host` → the dedupe index saw two strings and **every film was stored twice**. v9 rewrites stored URLs and merges the rows that become equal. | dry run on a COPY of the real DB (454,195 → 410,596 rows, 0 duplicates, 14/14 favourites kept, integrity ok), then ✅ **ran on the owner's live DB** |
| **Grid row cap** (`04b4d22`) | All Channels **1485 → 108 ms**; search **1626 → ~134 ms PER KEYSTROKE**. The two view filters moved into SQL so the cap composes with them. | ✅ *"all channels appears instantly, search much more responsive"* |
| **Skip back / forward** (`3660441`) | ±10 s buttons flanking the scrub bar, sharing its visibility exactly. | ✅ *"used forward back — works good, looks good"* |

⚠️ **Two things shipped that no one has exercised**, recorded here rather than discovered later:
1. **Schema v9 runs on every user's first launch.** It is a no-op on a live-TV-only library (nothing
   to canonicalise, nothing to merge) and the transaction retries rather than half-applying — but the
   owner's is the **only real library it has ever touched**, and it is the first migration here that
   rewrites existing rows rather than adding columns. *First place to look if anyone reports a wrong
   channel list after upgrading.*
2. **The VOD sync's DELETION path still has no live run.** A first sync only inserts; the **second**
   is the one that calls `retireMissingChannels` in anger. `0 removed` is the healthy answer.

**The three lessons this line actually taught** (all three cost real time, none was a coding error):

- **A confident claim in a comment is not a verified fact.** `bulkInsertChannels` documented that the
  m3u and sync URLs "collide on idx_channels_dedupe BY DESIGN" — a real provider falsified it with
  one `:80` and doubled a 43,599-film library. Two more of the same shape shipped in this line:
  "macOS needs no source change" (it did not compile — `_wtoll`), and "pinned by a selftest" twice
  over, where the tests did not execute the code they claimed to cover.
- **One sample is not an answer about a class.** The live-scrub-bar question was recorded as
  ANSWERED off a single channel; a second look found `is_seekable` varies **per channel on one
  provider**, and the bar is a *working rewind* rather than the bug it was nearly suppressed as.
- **A fix can be the regression.** Arming the exit watchdog before the worker joins (to stop them
  skipping the wake-task registration) put two unbounded joins inside a 4 s budget, which would have
  force-exited past the only code that finalises an in-progress recording.

## Previous release — **v0.2.16 SHIPPED (2026-07-28)** · macOS 0.2.15

### ✅ 0.2.16 — SHIPPED (2026-07-28) — the Xtream VOD release

**Released:** tag **`v0.2.16`** @ `d83b002`, full version **`0.2.16.377`**; three installers on GitHub
release `v0.2.16` — x64 `35,370,751` / arm64 `30,218,567` / universal `63,289,025` bytes — **two
appcasts** (`0.2.16.377`) committed @ `0344b54` and LIVE (both feeds HTTP 200, and **both enclosure
URLs downloaded end-to-end with the byte count matching the signed length**, which is the check that
catches a bad `-Tag`). Owner-signed on the Mac; the two feeds cross-checked so the x64 and arm64
signatures cannot be swapped.

⚠️ **The pre-release verification returned NO-GO once, on the same class of blocker as 0.2.15** — the
docs commit `d83b002` had not reached the remote when the release was called for. `gh release create`
tags the REMOTE head, so building then would have stamped `0.2.16.377` while the tag pointed at
count 376. Caught by `git ls-remote origin refs/heads/main` before anything was built. **That check
has now saved two consecutive releases; run it before you build, not after.**

**✅ OWNER-VERIFIED ON-DEVICE before the cut** — the two things the sandbox cannot check:
- **The scrub bar is INVISIBLE on live TV and works on seekable content.** Confirmed on the real
  provider: absent on `NL - SPONGEBOB` (a 24/7 feed), present and tracking on a series episode
  (`0:49 / 43:30`). This was the release's top risk item and it closed as GO.
- **Glass bezel and the empty-tank fix: "look fine"** — clearing the one reservation carried over
  from 0.2.15 ("needs work — but ok for this release").

⛔ **What shipped UNVERIFIED, and it is the riskiest thing in the release: the VOD sync itself.** The
owner's Xtream line expired before a real sync could run, so insert + `retireMissingChannels` has
never executed against a live provider — only against selftests. Mitigated by design rather than by
luck: it is user-triggered, invisible without an Xtream playlist, gated on playback/recording, and
refuses to delete anything when too much of the response was unusable. **First real sync is still
outstanding — see "What still needs the owner".**

> ### ⚠️ Version note — the two PLANNED releases merged into one shipped 0.2.16 (owner's call, 2026-07-28)
>
> The plan was 0.2.16 = groundwork, 0.2.17 = the Xtream client. **0.2.16 was version-bumped but never
> tagged and never given an appcast, so no user ever had it** — so both halves shipped together as a
> single **0.2.16**. What merged is the *release plan*, not the version numbering: **0.2.17 is simply
> the next version, unused and available.** Practical consequences: no bump was needed for this cut
> (`APP_VERSION` already read `0.2.16`); and text elsewhere that says "0.2.17" where it means "the
> Xtream VOD work" predates this call — commit messages (`538f0b2`, `e4e01a7`) say it too and cannot
> be rewritten. Read those as *the VOD half of 0.2.16*.

> **`main` is clean and fully released.** `APP_VERSION` is `0.2.16` (`cmake/AppVersion.cmake:11`; the
> `if(APPLE)` override is untouched at `0.2.15`) — **the next release bumps it to `0.2.17`**, or to
> `0.3.0` if series lands first and you want the minor bump to mark the capability.
>
> The Xtream VOD epic's two gates are both CLOSED and **movies have SHIPPED**. The design doc —
> written off a REAL provider's measured answers, not estimates — is
> **[`docs/XTREAM_VOD.md`](docs/XTREAM_VOD.md)**; read it before touching the epic. **Series
> (0.3.0) is the remaining half**, and §1 already has the measured shape for it.

### ✅ 0.2.15 — SHIPPED (2026-07-26)

**Released:** tag **`v0.2.15`** @ `1324f5f`, full version **`0.2.15.365`**; three installers on GitHub
release `v0.2.15` — x64 `35,350,517` / arm64 `30,194,643` / universal `63,242,002` bytes — **two
appcasts** (`0.2.15.365`) committed @ `77035ed` and LIVE (both feeds HTTP 200 **and both enclosure URLs
verified HTTP 200**, which is the check that actually catches a bad `-Tag`). Owner-signed on the Mac;
every signature byte-length-verified against its file, the two appcasts cross-checked against each
other, and all three installer hashes confirmed unchanged across the round trip to the Mac.

⚠️ **The pre-release verification returned NO-GO first, on a real blocker** — worth reading before the
next release, because the failure was invisible and permanent. The last commit (`1324f5f`, docs only)
was **unpushed**, so `origin/main` was at commit count 364 while the binaries were already stamped
`0.2.15.365`. `gh release create` tags the REMOTE head, so the tag would have pointed at source that
did not contain what shipped, and anyone rebuilding from the tag would get `0.2.15.364` — a *lower*
WinSparkle version than the release. **Push before tagging, and verify `git ls-remote origin
refs/heads/main` matches HEAD.** (Also: push promptly — the mac team pushes to `main` too, and a
commit landing between the build and the tag moves the count and permanently mismatches the
already-built installers.)

`APP_VERSION` is **`0.2.15`** (`cmake/AppVersion.cmake:11`; the `if(APPLE)` override is separate and
untouched). The `0.2.15-dev` branch was merged and pruned; everything is on `main`.

**✅ OWNER-VERIFIED ON-DEVICE (2026-07-26, x64 build `0.2.15 (362)`)** — the whole line was checked in
one pass: *"tank looks better … VU meters better … VU color change good … About box looks good"*.
The one reservation: **glass bezel "needs work — but ok for this release"** (see BACKLOG). This
matters because 0.2.15 is almost entirely VISUAL, and visual work is the one thing the dev sandbox
cannot check at all.

- **About-box tip section** (`e02e140`) ✅ — the Buy-Me-a-Coffee / Ko-fi buttons finally say what they
  are. Deliberately silent on how the two backends differ (owner's 0.2.13 call). The box grew
  dp(470)→dp(530) and is now **capped to the work area**: dp(530) is 795px at 150%, and a 1366×768
  laptop has ~708px of work area, so uncapped the entire button row sat under the taskbar.
- **PIP right-click menu + PIP⇄main swap** (`e02e140`) — the floating PIP gets its own menu instead of
  the main window's view menu. The swap is **allowed while recording**: recording runs on a separate
  headless player (`VlcPlayer::rec_`) and `doStop()` never touches it. *Not exercised in the pass.*
- **Dead-link checker graduated** (`e02e140`) — flag *and* branch deleted. Safe because a sweep is
  user-triggered and now **undoable**: Settings ▸ Channels ▸ "Clear dead-link results".
- **Splash**: the "Arch cookies" line became `SplashWrappingTinFoil`.
- **Glass "framed pane"** (`5f447b7`) ⚠️ — three bands: the theme's own 1px border left bit-identical,
  an opaque hard-stepped bezel in the chrome gutter, and the dial carrying only the bezel's cast
  shadow (`add` is exactly 0 over content — the invariant that forecloses the old "reads as blur"
  failure). Costs **zero dial pixels**; footprint went *down* 42.4%→38.2%. **Owner: needs work.**
- **Look-aware meter knobs** (`80e3a38`, `9bb9f7a`) — the slider band is now a function of
  (kind, LOOK), not kind alone. Two of VU's three sliders were DEAD, and `Sens` was a real bug
  (`scalarLevel` never applied it). Completing it also removed four dead `Glow` sliders that shipped
  in the DEFAULT configuration, since `glow` is only read by Tube and Scope.
- **VU bottom-lamp lighting** (`b07ef8c`) ✅ — `common/ui/VuLamp.{h,cpp}`, pigment × light. The face
  was a gradient brighter at the TOP (i.e. a lamp *above* the dial) and the needle's shadow offset
  down-right. Now a bulb below the bottom edge and left of centre, a needle shadow that is the needle
  ROTATED 2.6° about the pivot (a fixed offset gives constant separation, which reads as two
  needles), and **blue via `palette.bg`** — hue only, black restores the stock bulb.
- **Data-flow tank: top-centre pour, floor drain** (`e4d24e5`, `ad2d738`) ✅ — the drain is a dish in
  the level controller's OWN target rather than a velocity sink, so it shares the controller's fixed
  point instead of fighting the buffer-health readout. Unclaimed win found by review: per-column
  waterline spread collapsed **7.66 → 1.72 rows** (the old right→left drift piled water 9 rows deep
  on the left wall and 1.3 on the right). Resting level moved 5→6 of 10 LED rows at full health;
  `kVisibleFill` 0.68 kept, owner-accepted.
- **User-selectable fluid colour** (`2071aa4`) ✅ — one global swatch in the Data-flow row (that row
  has no `MeterConfig`). Depth shading is Beer-Lambert and reproduces the old default **byte-identically
  at every depth**.

**Two review lessons worth carrying forward.** (1) A design panel's *reasoning* can be wrong even when
its *conclusion* is right: the buffer drain's "a velocity sink is unsolvable here" was disproven by
experiment (`ad2d738`) — a sink survives projection at 68% because `ITER = 8` is nowhere near
converged. (2) A test can pin the flattering pixel: the VU lamp's original assertions covered only the
hotspot, which sits in the bottom rows furthest from every marking, while the scale band the user
actually reads had gone 16% darker. Both were caught by adversarial review, not by the build.

### v0.2.14 — previous release

**Released:** **`v0.2.14`** (2026-07-26), tag `v0.2.14` @ `aa8580f`, full version **`0.2.14.349`**; three
installers on GitHub release `v0.2.14` — x64 `35,334,214` / arm64 `30,189,007` / universal `63,226,356`
bytes — **two appcasts** (`0.2.14.349`) committed @ `d594fd0` and LIVE (both enclosures HTTP 200).
Owner-signed on the Mac; each signature byte-length-verified against the built file, and the two
appcasts cross-checked so the x64/arm64 signatures cannot be swapped.

⚠️ **The biggest single release of the 0.2.x line, and the least runtime-verified** — six features plus a
background network worker. Mitigated by design, not by luck: the dead-link checker is **inert unless its
beta flag is ticked**, and the glass overlay is **off at strength 0**, so a user who touches neither gets
0.2.13 plus bug fixes. Owner did verify the System dialog, the PIP toggle, VU, glass and **a real
dead-link sweep** (31 alive / 22 dead / 53 written on a 442-channel library) before the cut.

**Features**
- **⚙️ Settings ▸ System…** (`0ff649e`) — the first "organise the settings" dialog, built to grow:
  titled sections, themed hairlines. Carries the **log level** and the **beta-feature switchboard**.
- **📊 Log levels** (`0ff649e`, instrumented `61773c4`) — standard Trace/Debug/Info/Warn/Error with a
  runtime threshold. **Header-only by necessity**: mac implements the same `common/platform/Log.h`
  (`mac/platform/Log.mm`), so adding a function to it would break their link — the levels, threshold and
  codec are inline over a function-local atomic, and **neither platform sink changed**. Deliberately **no
  "Off"**: the log exists so a tester can send it after a failure. Instrumented in the same release
  because levels with no call sites are a setting that lies — DEBUG carries every libVLC state
  transition + the scheduler verdict, TRACE the 250ms flow snapshot.
- **🧪 Beta feature flags** (`common/core/FeatureFlags.h`) — opt-in switches persisted as `beta_<id>`,
  default OFF, with the rules written into the header (inert when off; the id is stable because it is
  the settings key; delete the flag *with* its branch when a feature graduates). This is what let the
  dead-link checker ship at all.
- **🔗 Dead-link checker, BETA** (`081faf9` core + `57d4fbb` sweep) — `common/core/DeadLinkCheck` holds
  the verdict logic (17 selftests) because that is where the danger is: a bad sweep marks thousands of
  channels dead and, with "Hide unavailable" on, **the library disappears**. Hence: a failure to CONNECT
  is *Inconclusive*, never Dead; **an entire sweep is discarded unless enough of it reached a server**;
  5xx is inconclusive (an overloaded provider recovers); only 401/403/404/410 mark Dead. New
  **`httpProbe()`** seam — `httpGet` is unusable here (a live stream's body never ends), so it reads
  headers and closes; GET not HEAD (edges mishandle HEAD), redirects NOT followed (a 3xx is healthy).
  Bounded at 250/run, sequential, paced — a greedy 12k sweep reads as a scraper and an Xtream
  connection cap can kick the user's actual playback. Own sqlite connection; joined in `WM_DESTROY`.
- **📻 VU needle meter** (`10dae97`, thinned `c87a6e9`) — fifth `MeterStyle`. **Real ballistics**: ~300ms
  and *symmetric*, because a VU lags going down as much as up and that weight is the instrument; reusing
  the LED attack/decay envelope would make it a peak meter. Integrates every tick regardless of the
  active look, so switching to it shows a needle already tracking.
- **🔍 Glass overlay** (`6c7ec62`, reworked `d3ce334`) — `common/ui/GlassMask` precomputes two LUTs
  applied over the finished frame (frame-invariant ⇒ zero per-frame maths). Now a **beveled plate**:
  clear centre, all the optics in a rim band. A first attempt spread gradients over the whole face and
  read as *blur* — the owner's Phase Linear 400 photo is why. Free win alongside: `MiniMeter` now caches
  a DIB instead of creating+destroying one **every paint** (~240 GDI ops/sec across the tray).
  **Global** strength, not per-meter: the buffer meter has no `MeterConfig`, the knob band is full, and a
  6th `MeterTuning` field would break mac's exact-arity parser.
- **🖼️ PIP "Keep above other apps"** (`9774418`) — off ⇒ topmost only while RabbitEars is foreground,
  re-raised on `WM_ACTIVATEAPP`. It can never be left plain non-topmost: an owned popup then composites
  UNDER the main window's libVLC D3D surface.
- **⏭️ `ScheduleStatus::Skipped`** (`af6592d`) — cancelling one airing of a series rule already behaved
  correctly (any-status row is a tombstone); it just *said* "Cancelled", which reads as if the series was
  stopped. The mac `switch` case shipped in the SAME commit — it is `-Wswitch -Werror` there.

**Fixes**
- **PIP no longer hijacks the main view on exit** (`a4b93aa`) — `applyViewMode` carried the active pane's
  stream into pane 0, right for Split (equal tiles) but wrong for PIP (a secondary overlay).
- **PIP resize snaps to the video aspect** (same commit) — needed a new worker-sampled
  `VlcPlayer::videoSize()` (libVLC calls stay off the UI thread), published as one atomic.
- **Unicode case-fold for rule matching** (`c7ec7b0`) — `foldTitle` used `towlower` under a comment
  claiming it handled "any language". The app never calls `setlocale()`, so it folded **only A-Z**: a
  Contains rule for "café" never matched "CAFÉ", "тв" never matched "ТВ" — silently. Explicit simple-fold
  table (Latin-1, Latin Ext-A, Greek, both Cyrillic blocks); `common/` cannot use `CharLowerW`/ICU.
- **`PRAGMA busy_timeout`** (`bb110c3`) — five writers discard `stepDone()`, so a contended write was a
  *silently lost setting*. Also the prerequisite for any second connection.

**Deferred with evidence — TV Guide off-thread.** Both premises fail: `programmesInWindow` **already**
bounds by the window (the backlog's "cheap win" is a no-op, and index variants all regressed in
benchmarking), and the owner's library has **zero `epg_programmes`**, so the diag timer has never fired.
See `BACKLOG.md` for how to get a real number before anyone tries again.

---

📚 **Release history for v0.2.13 and older lives in [`HANDOVER-ARCHIVE.md`](HANDOVER-ARCHIVE.md).**
Split out 2026-07-26 (this file was 1,503 lines). The archive holds the contemporaneous per-release
accounts back to v0.1.1 — read it before re-litigating an old decision or re-trying an idea that may
already have been reverted. Everything needed to work on the app *today* is in this file.

## Engine (Layer A — complete, /W4 clean, proven)

- **M3U/M3U8 parser** (`src/core/M3uParser`): full EXTINF dialect — `#EXTM3U`
  (+ `x-tvg-url`/`url-tvg`), `#EXTINF` attrs (`tvg-id`/`-logo`/`-name`/`group-title`/
  `tvg-chno` + inline `http-user-agent`/`http-referrer`), `#EXTGRP`, `#EXTVLCOPT`,
  bare-URL playlists. Splits the display name on the **first *unquoted* comma**;
  strips BOM; tolerates CR/LF/CRLF.
- **SQLite store** (`src/db/Database`): typed DAO, RAII `Stmt` (bound params) + `Tx`
  (one `BEGIN IMMEDIATE` bulk insert), WAL + FK, schema on open,
  `%LOCALAPPDATA%\RabbitEars\rabbitears.db` (env `RABBITEARS_DATA_DIR`). Idempotent
  refresh via `ON CONFLICT(playlist_id,stream_url)` preserving favourite + LCN.
  `deletePlaylist`, `channelsByGroup/Playlist`, `favourites`, `searchChannels`,
  `setDeadStatus`, settings K/V.
- **RabbitEarsCli** (`src/cli/RabbitEarsCli.cpp`): `--selftest` (30 assertions),
  `--fetch <url>` (WinHTTP + parse), `--import <url|file>` (into the DB; respects
  `RABBITEARS_DATA_DIR`), `<file.m3u>` dump. Runs headlessly in the sandbox — use it
  to repro core/parse/store issues.

## Release / auto-update (LIVE — see `docs/RELEASING.md`)

- Shares the **family Ed25519 key** with the siblings: the WinSparkle public key in
  `Win32/platform/Updater.cpp` (`sKPprIa95Hw+…`) equals the macOS `SUPublicEDKey`, so
  installers are **signed on macOS** with the same private key.
- **Per release:** bump version in 4 places (`APP_VERSION` in `cmake/AppVersion.cmake`
  — now the single source shared with the macOS build, `MyVer` in
  `packaging/installer.iss`, VERSIONINFO in `packaging/RabbitEars.rc`,
  `assemblyIdentity` in `packaging/app.manifest`) → commit → `scripts\build.cmd
  -DRABBITEARS_BUILD_GUI=ON` → `scripts\build-installer.cmd` (Inno at
  `%LOCALAPPDATA%\Programs\Inno Setup 6`) → **sign on the Mac**, from the repo root there:
  `SIGN_UPDATE="$(ls build-mac*/sparkle/bin/sign_update | head -1)" SIGN_UPDATE_ARGS="--account
  SQLTerminal" scripts/sign-release.sh RabbitEars-<ver>-setup.exe` (the script finds neither the tool
  nor the account on its own — 0.2.18) → verify each signature on Windows against `Updater.cpp`'s
  public key → `scripts\make-appcast.ps1 -Version A.B.C.<build>
  -SetupExe … -Signature <sig> -Tag v<ver>` → `gh release create` with the installer
  → commit/push `appcast.xml` (repo root). Build number = git commit count (baked
  after the commit).
- **Caveat:** 0.1.0 shipped before signing, so **0.1.0 users can't auto-update** —
  0.1.1 is the baseline; 0.1.1 users get 0.1.2+ automatically. **Authenticode**
  signing (to silence SmartScreen) is still not set up.

## Architecture (bottom-up)

```
sqlite3               third_party/sqlite/  vendored public-domain amalgamation. Static lib.
RabbitEarsCore        common/core, db,     platform-neutral engine: M3uParser, Database,
                      models, ui/DockLayout DockLayout. Links only sqlite3 (no UI/HTTP/OS
                                           paths). Built on BOTH Windows and macOS.
RabbitEarsPlatformWin Win32/platform/      Windows platform layer: Http (WinHTTP) + Paths
                                           (%LOCALAPPDATA% db path). Linked by CLI + GUI.
RabbitEarsCli         Win32/cli/           headless core tool (--selftest/--fetch/--import).
RabbitEarsRender      Win32/render/        headless render tool (GUI-gated): meters + skinned
                                           strip -> PNG from the real paint code. docs/PHOTOREAL.md.
RabbitEars            Win32/ (ui, WinMain, Win32 GUI (gated: RABBITEARS_BUILD_GUI).
 (GUI)                audio, platform/)    MainWindow (chrome+layout+wiring), ChannelGrid-
                                           Control (D2D grid), BufferMeter (LED), VlcPlayer
                                           (worker libVLC + recorder), Dialogs (About/prompt),
                                           Splash (layered), Log (diagnostics), Updater
                                           (WinSparkle).
```

> Layout note: the tree is split into `common/` (shared engine, both OSes), `Win32/` (the
> Windows app), and `mac/` (the macOS app), built by one unified root `CMakeLists.txt`. Some
> inline `src/...` paths elsewhere in this doc predate that split.

## Toolchain (non-obvious)

- **VS 2026 Community** at `C:\Program Files\Microsoft Visual Studio\18\Community`
  (MSVC + bundled CMake/Ninja). `cmake`/`cl` are **not** on PATH.
- Build: **`scripts\build.cmd`** (vcvars64 + PATH; `-G Ninja
  -DCMAKE_BUILD_TYPE=RelWithDebInfo`). Pass extra args, e.g.
  `scripts\build.cmd -DRABBITEARS_BUILD_GUI=ON`. From PowerShell, invoke it as
  `& "G:\RabbitEars\scripts\build.cmd" …` (a bare `scripts\build.cmd` after `;` can
  be mis-parsed as a module).
- **RelWithDebInfo, not Debug** (Debug CRT heap lock stalls the UI thread).
- **`LINK1168: cannot open RabbitEars.exe`** = an instance is running (usually the owner's) → close it
  with `WM_CLOSE` (`(Get-Process RabbitEars).CloseMainWindow()`), then rebuild. **Never force-kill it**:
  a normal close is the only path that finalises an in-progress recording (an mp4 without its moov atom
  is unplayable).
- Static CRT (`/MT`) — the exe needs no VC++ redist.

## Build, test, verify

```
scripts\build.cmd -DRABBITEARS_BUILD_GUI=ON -DRABBITEARS_THEME_ENGINE=ON   :: GUI + tools (libVLC once)
build\Win32\RabbitEarsCli.exe --selftest          :: the full core selftest (~6 s; must print ALL PASS)
build\Win32\RabbitEarsCli.exe --import <url|file> :: exercise fetch+parse+store headlessly
build\Win32\RabbitEarsRender.exe <outdir>         :: meters + skinned strip -> 56 PNGs (~10 s)
build\Win32\RabbitEars.exe                        :: the app (owner runs; the sandbox can't)
scripts\build-installer.cmd                       :: -> build\installer\RabbitEars-<ver>-setup.exe
```
Always build BOTH theme flags before committing (`-DRABBITEARS_THEME_ENGINE=OFF`, then `=ON`, leaving
the cache at ON). The render tool is how a visual change gets looked at before the owner sees it:
render before, change, render after, compare — see `docs/PHOTOREAL.md` for what it can and cannot show.

## Gotchas to carry forward

- **libVLC 3.x `stop()`/`release()` are SYNCHRONOUS/blocking** — keep ALL media-player
  lifecycle on the `VlcPlayer` worker thread (both `mp_` playback and `rec_` recorder).
- **libVLC event callbacks run on a libVLC thread** — only atomics + `PostMessage`.
- **`set_hwnd` before `play()`** or libVLC opens its own top-level output window.
- **libVLC `i_read_bytes` is 0 for HLS/adaptive** — don't trust the input-byte
  counter for those; consumption (`i_demux_read_bytes`) is the reliable rate.
- **VLC sout single-quoted values**: a literal `'` must be **doubled** (`''`), else
  the chain parser truncates the path. Sanitize filenames; double quotes in the dir.
- **Playback uses the GPU by default** (DXVA2/D3D11VA decode + Direct3D11 vout — we
  don't override `--avcodec-hw`/`--vout`). Recording is a **stream copy** → no
  decode/encode → no GPU.
- **`WM_CTLCOLORSTATIC` must return an opaque themed brush + `SetBkColor`** (else
  ghosting / broken ClearType).
- **`EnableWindow(mainHwnd, FALSE)` doesn't cascade** to the custom command bar —
  track `busy` explicitly during playlist fetch.
- **Modal dialogs must read their controls BEFORE `DestroyWindow`** — the Add-Playlist
  prompt bug was reading the edit box after destroy → empty URL → silent no-op.
  (Fixed; watch for the pattern in `Dialogs.cpp`.)
- **libVLC is LGPLv2.1** — dynamic-link + ship unmodified DLLs/plugins; include the
  attribution; no GPL-only plugins.
- **WASAPI process-loopback needs a Win11-era NTDDI** — `AUDIOCLIENT_ACTIVATION_PARAMS`
  et al. are `#if`'d out at the project-wide `NTDDI_VERSION=0x0A000006`, so
  `SpectrumTap.cpp` `#undef`+`#define`s `NTDDI_VERSION 0x0A00000C` **before** the first
  Windows header. Runtime still degrades gracefully on older Windows (meter idle).
- **`themeBrush()` caches only 12 colors and LEAKS beyond that** — the LED meters draw
  every cell with the **GDI DC brush** (`SetDCBrushColor` + `GetStockObject(DC_BRUSH)`),
  never `themeBrush`, so many per-cell colors cost no allocations.
- **Stop the `SpectrumTap` before the meter HWNDs die** — its capture thread pushes to
  `meterSpectrum`, so `WM_DESTROY` calls `spectrumTap.stop()` (joins the thread) first;
  child windows are destroyed only after the parent's `WM_DESTROY` returns.
- **`make-appcast.ps1 -Tag` defaults to `v<Version>` — i.e. `v0.2.12.325`, NOT `v0.2.12`.** Omit it and the
  enclosure URL points at a release tag that doesn't exist, so every auto-update 404s. **Always pass
  `-Tag v<marketing.version>` explicitly** (bitten twice; `docs/RELEASING.md` step 5 now shows it).
- **`build-arm64.cmd` needs the right vcvars for the HOST** — `vcvarsarm64.bat` is the ARM64-**native**
  toolchain and exists only on a Windows-on-ARM box; on an x64 dev machine the same VS component installs
  `vcvarsamd64_arm64.bat` (x64→ARM64 **cross**). The script prefers native and falls back to cross (0.2.12).
  Both target ARM64 — `LibVlc.cmake` keys on `CMAKE_CXX_COMPILER_ARCHITECTURE_ID` (the **target**), not the
  host, so the arm64 libVLC/WinSparkle slices are picked either way. **Verify the output is really ARM64**:
  PE machine at `e_lfanew+4` should be `0xAA64`.
- **"Every modal disables the main window" is ALMOST true — two surfaces are MODELESS**: the TV Guide
  (`epgGuideOpen()`) and the topmost "please wait" box (`st->loadingDlg`, with `st->busy` for its worker).
  Anything gating on `IsWindowEnabled(hwnd)` must name those explicitly. Worse, a dialog opened *from* the
  live guide calls `EnableWindow(mainWnd, TRUE)` on exit, which can **re-enable the main window underneath
  an unrelated nested modal loop** and silently break its modality.
- **`KillTimer` does not purge a `WM_TIMER` already posted** — if the handler then runs a nested modal
  loop, that stale message can re-enter it. Use a re-entry latch (see `maybeShowSupportPrompt`).

## Backlog

Moved to **[`BACKLOG.md`](BACKLOG.md)** — the parked work, headlined by the **theme engine** (0.2.x
epic: full reskin + selectable D3D11/shader skins). Also there: JSON profiles, scheduled recording,
recording formats, EPG + dead-link checker, resume-last-channel, named saved layouts, group-title
country fallback, the dialog work-area clamp + shared-`runModalLoop` cleanup, DPI-change relayout,
Authenticode + portable-zip. `HANDOVER.md` stays focused on **current state**.

## Git state

**As of 2026-09-27:** origin/main @ `98cde52`; local `main` two commits ahead (`a592ee9` + the handover docs
commit), NOT pushed; tags through **`v0.2.20`** @ `74a3b9a`; **the next tag is `v0.2.21`**. The current state is
the "⏸ STATE" block at the top. Everything below this line is history.

Owner-owned repo `github.com/arcanii/RabbitEars`. **Development is on `main`** — `0.2.15-dev` was
merged and deleted, and the four stale mac-side PR branches were pruned with it, so `main` is now the
only branch local and remote. (All five were verified fully merged with zero unmerged commits and no
open PRs before deletion; four of them belonged to already-merged macOS PRs #33/#34/#35/#42.)
Tags `v0.1.0`…**`v0.2.18`** (0.2.18 @ `3c14828`, `0.2.18.426`, published 2026-09-24 — appcasts
pending, see "Current state"); **the next tag is `v0.2.19`** (or `v0.3.0` if series lands first).
**v0.2.17 released @ `3660441`** (full `0.2.17.388`; both appcasts @ `fe3d872`) — the big-library
release: canonical `stream_url` + **schema v9** (the duplicate-films merge), the grid row cap, skip
back/forward, and the v8-migration fix. Prior: **v0.2.16 released @ `d83b002`** (full `0.2.16.377`;
both appcasts @ `0344b54`) — the Xtream VOD release: movies sync into a 🎬 Movies root, player seek +
scrub bar, buffer-meter glass. Prior: **v0.2.15 released @ `1324f5f`** (full `0.2.15.365`; both appcasts @
`77035ed`) — the instruments release: VU relit from a bottom bulb + optional blue lamp, framed glass,
the data-flow tank reoriented to pour in at the top and drain at the floor, user-selectable fluid
colour, look-aware meter knobs, About tip section, PIP menu + swap, dead-link checker out of beta.
Prior: **v0.2.14 @ `aa8580f`** (`0.2.14.349`, appcasts @ `d594fd0`) — System settings, beta flags, the
beta dead-link checker, VU + glass meters, two PIP fixes. Prior: **v0.2.13 @ `93dea6f`** (`0.2.13.329`, appcasts @ `d57997f`) — Ko-fi; **v0.2.12 @
`76c6a46`** (`0.2.12.325`) — Buy Me a Coffee + CJK QA + Xtream countries + schema v7. The **mac line is
decoupled** (`if(APPLE)` in `cmake/AppVersion.cmake`, currently **0.2.17** — the mac line caught up in
Aug 2026, and declares the theme engine *N/A by design*) and the mac team pushes to
`main` too, so **`git fetch` + rebase before every release** — the 0.2.0 cut had a push rejected mid-flight
by a concurrent mac commit. **Release-tooling note (0.2.2):** this machine now
has **`gh` CLI (2.96) AND Inno Setup**, so the whole release ran locally: commit → push → build →
`build-installer.cmd` (Inno) → `gh release create v0.2.2` + upload → `make-appcast.ps1` → commit/push
`appcast.xml`. **Only EdDSA signing stays on the Mac** (`scripts/sign-release.sh` → `sign_update` + the key).
The `raw.githubusercontent.com` feed caches ~5 min (`max-age=300`) — an installed app won't see the new appcast
until that expires (looked like "0.2.1 doesn't detect the update" for a few min; not a bug). Prior: **v0.2.1 @
`79ab12c`** (`0.2.1.148`). Earlier: **v0.2.0
@ `343aa0e`** (`0.2.0.107`; appcast @ `7b3946a`), the theme engine, theme-ON by default. The `theme-engine`
branch was **merged to `main` + deleted** (only
`main` remains; PR #16 superseded + closed). **The macOS team pushes to `main` too** (mac Phase-1), so
**`git fetch` + rebase before a release** — the 0.2.0 push integrated a concurrent mac commit mid-flight
(the first push was rejected until re-fetched).
**As of 2026-09-23** the search debounce (`b5c016f`) and the lost-status-write fix (`b4b3e4c`, on top
of the mac team's 30 commits — their VOD, seek layer and **v0.2.17-mac**) are both **pushed**; the
photoreal Phase 0 render tool came after and may not be committed yet — **run `git status` and
`git log origin/main..` to see.** Whatever
this paragraph says, it goes stale the moment anyone pushes — the repo has two writers — so **re-verify
`git ls-remote origin refs/heads/main` == HEAD immediately before building anything for a release**,
because the build number is the commit count. That check has caught a real blocker on two consecutive
cuts.
Build number = git commit count, baked at CMake configure time
**after** the commit — so a build must follow the release commit to stamp the matching `0.2.0.<count>`. Commit/push only when the
owner asks; stage **specific paths** (the owner keeps adding `art/*.png` — never `git add -A`); end
commit messages with the Co-Authored-By trailer.

## Immediate next steps (pick up here)

> **Superseded — the current next steps are in the "⏸ STATE" block at the top.** What follows is the 0.2.16-era
> record, kept for history.

### 📦 What went into 0.2.16 (2026-07-27 → 28) — six commits, all now released

`APP_VERSION` was already `0.2.16` when these landed, so the cut needed no bump. Both theme flags
build clean at /W4 and `--selftest` is ALL PASS after every one of them.

| commit | what |
|---|---|
| `ffb69dc` | groundwork: player seek + scrub bar, `common/core/Json`, schema v8, buffer-meter glass, the `--xtream` recon probe |
| `1a486be` | gate 2 — [`docs/XTREAM_VOD.md`](docs/XTREAM_VOD.md), written off the real provider run |
| `538f0b2` | the Xtream client core: `common/core/XtreamClient`, DAO plumbing, **APP_VERSION → 0.2.16** (its message says "0.2.17 core" — that was the pre-collapse plan) |
| `1d59783` + `7751cdc` | the perf work: country views made immune to VOD size, then the **Movies nav root** data model |
| `e4e01a7` | **the VOD UI**: Movies nav root wired, `Win32/ui/VodSync.{h,cpp}`, Settings action, 15 i18n keys (message says "0.2.17" — same reason) |

#### The Xtream client core (`538f0b2`)

`common/core/XtreamClient.{h,cpp}` — **pure, no network by design.** The caller fetches and hands
bytes in, because with `max_connections: 1` whether a sync may run at all depends on whether a pane
is playing, and only the caller knows that. Burying the fetch would hide that decision somewhere it
cannot be made correctly.

`Database` gained `retireMissingChannels()` (the other half of a sync — a catalogue churns, so
without it the library only ever grows) and `bulkInsertChannels` now carries `kind`/`added_at`.

#### The Movies nav root (`7751cdc`) — owner's call, data model only

Movies live under **one "Movies" root**, not as ~67 sibling categories in the live tree.
`listGroups()` is now live-only; `listVodGroups()` / `moviesByGroup()` / `allMovies()` serve the new
root. The two trees are separate namespaces — a category name present on both sides returns only its
own rows to each accessor, which is pinned by selftests.

**⚠️ The nav is NOT wired yet.** `ViewKind` has no `Movies`/`MovieGroup`, `refreshNav` does not build
the root, and `loadForFilter` cannot select it. The DB is ready; the UI is not.

#### Perf — measured, not guessed (`1d59783`, `7751cdc`)

New **`RabbitEarsCli --benchdb [movies] [live]`** (defaults to the owner's real 43,599 / 442). The
design doc called this the epic's biggest risk and said measure BEFORE the sync ships. It was real:

| query | live-only | +43,599 movies | after |
|---|---|---|---|
| `listCountries()` | 0.12 ms | **13.01 ms** | **0.09 ms** |
| `channelsByCountry()` | 0.13 ms | **6.38 ms** | **0.12 ms** |
| `listGroups()` | 0.11 ms | **8.21 ms** | **0.07 ms** |

**Every live-TV path is now immune to VOD library size.** The bigger half was CORRECTNESS, not speed:
a movie has no country, but its category name goes through the country-prefix fallback — a provider
with `NL - FILMS` categories would have filed all 43,599 films under the Netherlands. The owner's real
categories dodge it only because `VOD` is three letters, which is luck, not design.

Left as measured, all on non-interactive paths: `moviesByGroup()` 2.38 ms (the real browse path),
`listVodGroups()` 9.7 ms (nav refresh), `allMovies()` **77 ms** (materializes 43,599 rows),
`searchChannels()` 7.9 ms (movies stay searchable on purpose), bulk insert ~260 ms.

**A dead end, recorded so nobody retries it:** widening the VOD partial index to
`(kind, group_title)` and inlining `kind` as a literal did NOT fix `listVodGroups` (8.9 → 9.7 ms,
noise). The composite index is kept because it does serve `moviesByGroup`. Not worth chasing further
on a once-per-nav-refresh path.

- **Player seek + scrub bar + time readout** — `VlcPlayer` gains `timeMs/lengthMs/isSeekable/seekTo`,
  sampled on the worker beside `videoSize()` and published as atomics. The bar appears only when
  libVLC reports the media seekable with a real length; seeks commit on `TB_ENDTRACK` only (one seek
  per gesture, not per drag tick — a network stream would re-buffer continuously).
  ⚠️ **"Invisible on live IPTV" is libVLC's judgement, not an invariant we enforce.** An HLS feed with
  a DVR window can legitimately report seekable, and a fair number of IPTV channels are exactly that.
  Showing a scrub bar there is arguably CORRECT — but it means the "strip is unchanged for existing
  users" claim needs an eye on a real channel list. **This is the top thing to check on device.**
- **`common/core/Json.{h,cpp}`** — hand-rolled JSON reader (house style). Tolerant exactly where
  panels are non-standard, strict on structure. 32 selftests.
- **Schema v8** — `channels.kind/duration_sec/resume_sec/watched/added_at`. A movie is a channel row,
  not a second table. All columns default to the live-TV answer; verified by migrating a hand-built
  v2 DB and asserting a pre-v8 row comes back `kind=Live`.
- **Buffer-meter glass** — the backlog's likeliest answer to the 0.2.15 "bezel needs work". Grid
  geometry lifted into `BufferMeter.h` so `--selftest` can pin the one property that cannot be
  eyeballed: glass OFF is bit-identical to the pre-glass renderer at every size/DPI.
- **`RabbitEarsCli --xtream`** — the reconnaissance probe (below).

**Three defects an adversarial review caught in the seek work, worth remembering:** pressing **Stop**
stranded the scrub bar on screen forever, because `doStop()` DETACHES its libVLC callbacks before
teardown (deliberately, so a dying stream cannot post stale events) — so **no event follows a stop**
and `sampleStats()` has already quit. Nothing existed to retire the bar. Also: a pane switch between
two *seekable* panes never flipped visibility, so pane A's seek target drove pane B's thumb; and a
Seek queued behind a Play landed the old film's position on the new stream (now stamped with a stream
generation). The pattern in all three: **state cleared only on a visibility TRANSITION is not cleared
at all when the transition doesn't happen.**

### ✅ The VOD UI is DONE and COMMITTED (`e4e01a7`, pushed) — ▶️ PICK UP AT "What still needs the owner"

All three remaining items landed. Both theme flags build clean at /W4 and `--selftest` is ALL PASS.
**None of it has been seen running** — see "What still needs the owner". This completes 0.2.16;
nothing is left to build before the release except the owner's on-device pass.

1. **Movies nav root — settled as CATEGORIES-ONLY.** `ViewKind` gained `Movies` + `MovieGroup`.
   `refreshNav` builds the root from `listVodGroups()` and **omits it entirely when there are no
   movies**, so the sidebar is byte-identical for every existing live-TV-only user. Unlike
   Groups/Countries the root IS selectable (`ViewKind::Guide`'s precedent): selecting it clears the
   grid, expands its category list and says so, rather than leaving the previous view's rows sitting
   under a heading that says Movies. `MovieGroup` → `moviesByGroup()` (2.4 ms). **`allMovies()` is
   never called from the UI** — 43,599 rows is not a browsable view.
2. **`Win32/ui/VodSync.{h,cpp}`** — own sqlite connection, joined in `WM_DESTROY`; three requests per
   playlist (auth probe + categories + streams, ~13.5 MB); `bulkInsertChannels` then
   `retireMissingChannels` behind a trust guard that INSERTS but refuses to RETIRE below 50% usable
   items. Syncs every enabled Xtream playlist in one run.
3. **Settings ▸ Channels ▸ "Sync movies from provider"** — `ID_VOD_SYNC = 2027`, `WM_APP+8/+9`,
   15 i18n keys × en/ja/zh-Hant (zh-HK inherits).

**The three constraints, and how they are actually met** (all three needed more than the obvious):

- 🔴 **`max_connections: 1`.** The gate refuses on `isPlaying()` **OR `isRecording()` OR
  `nowPlayingId != 0`**, across `panes` *and* `dyingPanes`. All three terms are load-bearing:
  `rec_` is a **second libVLC player with its own socket** that `doStop()` never touches, so a
  scheduled recording runs with nothing "playing"; and `playing_` is set from the
  `libvlc_MediaPlayerPlaying` **event**, so it is false for the whole open/buffer window while the
  socket is already claimed. The gate is also **not start-only** — `playChannelInPane`,
  `onToggleRecord` and `onSchedulerTick` all call `cancelVodSync()`, because the user's stream
  always wins. Finally the sync and the **dead-link sweep now exclude each other** (both refuse, and
  the menu greys both while either runs): they are the two provider-facing workers, and a sweep
  whose probes get refused for capacity can persist `dead_status=Dead` on live TV.
- 🔴 **`retireMissingChannels()` reentrancy** — worker has its own connection; joined at
  `WM_DESTROY` **after** the players, see the shutdown-order note below.
- 🔴 **Trust** — the guard reads `XtreamVodResult`'s counts in 64-bit arithmetic (`total` is
  provider-controlled, and the multiplication is the one place a broken panel could overflow into
  *deleting* the library). A run that refuses retirement says so in its own status message.

**Three defects three review rounds caught that are worth carrying forward as patterns:**

1. **A fix can be a regression.** Moving `armExitWatchdog` ahead of the worker joins (to stop them
   skipping the wake-task registration) put two *unbounded* joins inside a 4 s budget sized for
   libVLC teardown — so `ExitProcess` would fire mid-join and skip `player.shutdown()`, **the only
   thing that finalizes an in-progress recording** (an mp4 with no moov atom is unplayable). The
   order is now: wake-task registration → cancel both workers → arm watchdog → libVLC teardown →
   *then* join the network workers. **Recordings finalize before anything unbounded is waited on.**
2. **"Survive the error" can be worse than failing.** An unparseable `get_vod_categories` was
   originally survived by falling back to one group — but `bulkInsertChannels` writes
   `group_title=excluded.group_title` **unconditionally**, so that would have rewritten all 43,599
   stored movies to "Movies" in one committed transaction and flattened the whole tree, on a
   transient hiccup, with no undo. It now aborts the sync.
3. **A modal loop pumps posted messages.** The playlist context menu bounds-checked its `navFilters`
   index before `TrackPopupMenu` and re-read it after. `WM_APP_VOD_DONE` is the app's first posted
   message that calls `refreshNav()` — so the menu's Rename/**Delete** could name a different
   playlist than the one right-clicked. The id is now read before the menu.

Also still open from the design doc, and **deliberately not decided here** — they are owner calls,
and the design doc's "success = … resume works" line depends on all three: where duration comes from
(the API has none for movies — cache `VlcPlayer::lengthMs()` at play time), the `watched` threshold,
and resume-prompt vs silent-resume. **As it stands the VOD feature is browse-and-play, not resume**,
and resume is listed under 0.3.0 anyway ("resume everywhere"). Decide whether 0.2.16 ships without
it — the recommendation is yes, since resume cannot be designed against a library nobody has used.

#### ⚠️ One measured regression this release ships with — an owner decision

**The search box is now 0.63 → 80.00 ms on the FIRST KEYSTROKE** (126×, `--benchdb`). `EN_CHANGE`
runs `searchChannels()` synchronously on the UI thread with no debounce, no minimum length and no
`LIMIT`, and the query carries no `kind` predicate — so one letter matches and materializes most of
a 43,599-film library. The 7.9 ms figure previously signed off here was measured with the term
`"Channel 1"`, which matches **zero** movies, so it timed the scan and none of the materialization;
`--benchdb` now reports both. Movies staying searchable is a deliberate design-doc position, and how
to degrade it (LIMIT / debounce / minimum length) changes what the user gets — so it is left for the
owner rather than settled here. See BACKLOG.

`allChannels()` (0.73 → **80.4 ms**) and `channelsByPlaylist()` (0.59 → **80.0 ms**) also grow with
VOD size. That one is a deliberate position — "the All view legitimately grows with the row count" —
and the post-sync UI is careful never to land on it. What was NOT deliberate and is now fixed: those
two views ORDER BY `kind` first, because an Xtream playlist and its VOD sync write to the **same
playlist row** and `bulkInsertChannels` restarts `sort_order` at 0 per batch, so 43,599 movies
numbered 0..43598 interleaved straight through 442 live channels numbered 0..441. For a live-only
library every row is `kind=0`, so the ordering is byte-identical — macOS included.

### 🎬 Xtream VOD — both gates CLOSED, and what reconnaissance found

`RabbitEarsCli --xtream` ran against the owner's real provider (2026-07-27): `player_api.php` **works**,
**43,599 movies** / **13,152 series**, `container_extension` on 100% of movies, play URL **HTTP 302
reachable**, all 8 bodies parsed cleanly. The design doc is
**[`docs/XTREAM_VOD.md`](docs/XTREAM_VOD.md)** — written off measured numbers, with the shared-core
boundary flagged to the macOS team in its §2.

**Three findings changed the plan** (full detail in BACKLOG + the doc): **`max_connections: 1`** is the
governing constraint; **movies carry NO metadata** (`get_vod_info` returns 204 bytes with an empty
`info`, so duration must be cached from `lengthMs()` at play time); and **poster art inverts** —
`stream_icon` is empty on ~90% of movies but series `cover` is populated, so **movies stay in the text
grid and posters become a SERIES feature**.

⚠️ **The biggest risk is not VOD** — 43,599 rows is ~4× the current library, in the same `channels`
table that already needed a SQLite scalar to keep the country filter under ~30 ms/keystroke at 14k
rows. ✅ **Re-measured with `--benchdb` before shipping — but AGAINST THE WRONG SHAPE.** At the design
doc's 43,599 movies + 442 live, the country/group paths came out immune and only the search box
degraded (0.63 → 80.00 ms per keystroke). Then the on-device pass showed the owner's real library is
**410,147 rows, ALL `kind=Live`** — the provider lists movies and series flat in the m3u — where the
same queries cost **0.6–1.4 SECONDS**. ✅ **FIXED in 0.2.17** by the grid row cap (All Channels 1485 →
108 ms; search 1626 → ~134 ms). **Read the numbers and the analysis in BACKLOG before doing any more
perf work on this table — `--benchdb`'s DEFAULTS still model the 44k shape, not the real one.**

### 🔎 Search debounce — DONE, committed + pushed as `b5c016f`, needs the owner's keyboard (2026-07-28)

The first work after v0.2.17, and the "cheap next step" BACKLOG named after the grid cap. The search
box's `EN_CHANGE` used to run `searchChannels()` synchronously on the UI thread **on every
keystroke** — ~134 ms each on the real 411,149-row library. It now arms a 200 ms one-shot timer
(`kSearchDebounceTimer` = `0xA4`, a genuine gap; the main window's only other timers are `0xA1`-`0xA3`)
and the tick re-reads the box, so a typing burst is one query instead of one per letter.

Three files, +~80 lines, all Win32-only — **nothing under `common/`, so mac is untouched.**
`Win32/ui/MainWindow.cpp` (arm / tick / `WM_DESTROY`), `Win32/ui/MainWindowData.cpp` (`applySearch`,
`cancelSearchDebounce`, the cancel inside `loadForFilter`), `Win32/ui/MainWindowInternal.h`.

⚠️ **It reduces the NUMBER of stalls, not the length of one** — one search is still ~134 ms of frozen
UI thread. The floor is the `LIKE` scan; **FTS5 is still the real fix.** Don't read "search is fixed"
into this.

**Verified:** both theme flags build clean at /W4, `--selftest` ALL PASS, and an adversarial review
(4 lenses × independent refutation, 19 agents) raised 15 findings of which **0 survived**. Two
refutations conceded their mechanism while disputing the harm; both are now written into the code as
comments rather than left implicit. One of my own comment claims was false on inspection and was
corrected before review — it called `loadForFilter`'s load "uncapped" when `gridFilter(st, capped=true)`
plainly caps it. *Same trap as ever: a comment asserting behaviour is a claim, not a fact.*

🔴 **NONE of that is runtime verification.** `applySearch` sits in a GUI TU the CLI does not link, so
the change has **zero automated coverage** and the sandbox cannot launch the GUI. The owner's checks
are listed in BACKLOG — in short: typing feels smooth, results land after you stop, clearing returns
to the nav view, and a nav click right after typing shows the NODE rather than the search results.

### 🔴→✅ Lost schedule-status writes — FIXED and committed (unreleased), needs an on-device pass (2026-09-23)

The macOS team's 2026-08-09 finding (top of BACKLOG): `updateScheduleStatus` returned `void`, and
`planScheduler` learns that a *schedule* holds the recorder only from the row status. A `Recording`
write lost to contention (a VOD sync holding the writer lock past `busy_timeout`) left the row Pending
while the recorder ran, so the next tick re-started it over the file in progress, **leaving a
truncated fragment** — and again on every further lost write. If the retries kept losing, the row
ended `Missed` while the recorder ran on past the window. **The lost write itself was never logged.**
Windows was the more exposed platform because wake-to-record fires unattended.

**The fix, in one line each** (full rationale in BACKLOG):
- `updateScheduleStatus` → **`bool`** (shared; source-compatible for mac, which ignores it everywhere).
- **Persist `Recording` first, start the recorder only if it landed** — the new shared
  `beginScheduledStart`. This **departs from the proposed fix** (start, then stop on failure) because
  `startRecording` only enqueues; stopping afterwards would open a provider connection and leave a
  near-empty file for every lost write.
- The **startup reconcile retries** instead of latching after one attempt (a lost reset used to block
  every schedule until that row's stop time).
- **Lost terminal statuses are write-behind**: remembered, replayed each tick, overlaid on the rows the
  planner sees, and flushed once more at exit (best-effort). ⚠️ Each decision is pinned to its row's
  **identity**, not its id — SQLite reuses a deleted top rowid, and the first draft, keyed by id, would
  have stamped a stale "Cancelled" onto the next new schedule. **The adversarial review caught that,
  independently from all four of its lenses.**
- `deleteSchedule`, `deleteRule` and `clearPendingForRule` also return `bool`. A lost delete of a
  one-off Pending/Recording row falls back to an inert Cancelled. `deleteRule` is now **one
  transaction** (false = nothing changed; it used to be two DELETEs that could orphan rows). A rule edit
  **spares**, and a rule delete **defers**, any queued airing whose Skip/Cancel/Missed has not landed,
  so no re-expansion can re-create it. `addRule`'s failure is now checked.
- **Pre-existing fix, found by the review — a deleted series-rule airing could come back.** Deleting one
  *while it was recording* let the rule re-create it and restart the programme you had just deleted;
  and deleting its Cancelled/Skipped entry a *second* time did the same for any airing not yet over. A
  row whose series rule **still exists** is now never hard-deleted until its own window has ended: a live
  one becomes Cancelled; an already-decided one is kept and not relabelled, with a new status line (new
  i18n key `StatusAiringKeptRule`) saying it can't be removed until its scheduled recording time is over
  (nothing removes it automatically — Delete works after that). Rows of a *deleted* rule, and one-offs,
  delete as before; a row the Delete's listing misses is skipped, never deleted blind. The mac app
  already had this guard. Residual, pre-existing and shared with mac: another rule matching the same
  airing, or a guide refresh that extends the programme, can still re-queue it after the row is deleted.
- The wake task reads through the overlay, so **within the session** an un-landed cancel does not arm
  a wake. That lasts only as long as the in-memory overlay: after a relaunch that followed a pre-empted
  exit flush, the DB alone decides again.

**Verified:** both theme flags clean; `--selftest` ALL PASS with two new blocks (28 assertions). The
core of the first runs the **real** `beginScheduledStart` while a second connection holds
`BEGIN IMMEDIATE`, and checks the write genuinely waited ~5.4 s on the lock (so it cannot pass on an
unrelated failure), returned `NotPersisted`, never started the recorder, and left the row Pending for
a clean retry; the rest of that block covers the uncontended DAO results, `Started`, `RecorderFailed`
and a pure ordering pin. The second drives **real SQLite rowid reuse** through the real overlay/flush
functions and proves a new schedule that inherits a dead row's id is still **started by the planner**,
and that a flush stops writing after its first loss.
**Adversarially reviewed in rounds, each on the code as it then stood.** Round 1 (18 agents): 12
confirmed — 1 code defect found by all four lenses (rowid reuse), 1 further lost-write site, 1
wake-task gap, 9 over-claiming comments. Round 2, on the fixed version (13 agents): the core confirmed
sound, plus 9 low-severity findings (rule-edit gap, `deleteRule` orphaning, read-back fragility, a
selftest false-green, UI-thread stall amplification, 4 over-claims) and 4 doc residues. Round 3, on
the round-2 fixes (19 agents): 15 findings — the same gap on rule *delete*, `deleteRule`'s split case
(→ made transactional), a real **pre-existing** ordinary-path bug (the recording-rule-row restart
above), misleading log text, and doc/count fixes. Round 4, on the round-3 fixes (17 agents): 15
findings, 2 medium — both the SAME hole: round 3's restart fix covered only the first Delete, and a
second Delete on the resulting tombstone re-opened it. Also a finished recording being mislabelled
Cancelled, a rule edit that could silently skip its clear (a regression round 3 introduced), an owner
check that could not tell old from new, and doc gaps. All addressed. Round 5, on the rewritten delete
decision (14 agents): 12 findings, 2 medium — both the same misleading status line on a kept row (→ a
new i18n string); also relabelling of already-decided rows, a silenced "stale row" log line, the
active row's saved copy not used as a fallback, and residual gaps now documented. All addressed.
Round 6, on the round-5 fixes (14 agents): 12 findings, 2 medium — both the new string's wording (it
implied the row disappears on its own, and blamed "the rule" even when the rule was deleted); also a
regression (rows of a deleted rule could not be removed for up to 14 days → keep only while the rule
exists), a row the listing missed still being deleted blind (→ skipped), a stale-reset id dropped on
one missed read (→ kept), and comment/doc wording. **All applied; by the owner's call the change was
committed after round 6's fixes WITHOUT a seventh round** — so the round-6 fixes themselves are
reviewed only by construction (each is the reviewers' own suggested correction), not re-reviewed.
**The pattern worth knowing:** the change's own lost-write core has held since round 2; what kept
producing findings was the adjacent manager glue, where each fix exposed a neighbouring pre-existing
assumption. If a problem turns up in the Scheduled Recordings **Delete** path, start there.
**Not verified, and not verifiable here:** only `updateScheduleStatus` via `beginScheduledStart` is
tested under real contention. Not tested: the lost paths of `deleteRule` / `deleteSchedule` /
`clearPendingForRule`; the Win32 glue in `onSchedulerTick`, `applyViewMode`, `syncWakeFromSchedules`,
the `WM_DESTROY` flush and the two managers (GUI code the CLI does not link); and any real recording.

**What the owner must check on device**, in value order (Settings ▸ System… → log level **Debug**
first, so the scheduler's lines reach the log):
1. **The ordinary path is unchanged — this matters most, because the start order changed.** Schedule a
   short recording (Settings ▸ Scheduled Recordings… ▸ New…) starting a minute or two out. It should
   start on time, show `Recording` in the manager, finish as `Done`, and the file should play to the end.
   The log should read `scheduled recording started` then `scheduled recording finished`.
2. **Cancel one mid-recording** from the manager: the recorder stops, the row reads `Cancelled` (or
   `Skipped` for a series-rule airing), and the partial file plays.
3. **The contention path, if a live Xtream line is available:** start a movie sync (Settings ▸ Channels
   ▸ Sync movies) so that a scheduled recording falls due mid-sync. The scheduler cancels the sync; the
   write should simply land (mac measured the contention at ~0.2 s). If the log instead shows
   `Recording status write was lost … will retry next tick`, the next tick (~30 s later) must start it,
   and there must be **exactly ONE** file for that airing — two short files is the old bug.
4. **Close mid-recording, relaunch inside the window:** a normal close finalises the file; on relaunch
   the stale `Recording` row is reset and the airing resumes into a new file (or is marked Missed if the
   window has passed).
5. **Edit a series rule** (Settings ▸ Recording Rules… ▸ Edit, change the padding): its upcoming airings
   are re-queued with the new padding, an airing you had **Skipped** stays skipped, and deleting a rule
   still removes its queued airings but keeps recordings that already ran.
6. **Delete a series-rule airing while it is recording** (Scheduled Recordings… ▸ Delete) — pick a
   programme with well over a minute left. The recorder stops and the row stays listed as `Cancelled`.
   **Press Delete on it again:** it must stay listed, and the status line must say it can't be removed
   until its scheduled recording time is over. Then FORCE a rule
   expansion — deleting does not trigger one, and on its own it runs only every 15 minutes: close the
   manager, open Settings ▸ Recording Rules…, and turn any enabled rule off and back on. Within one tick
   (~30 s) the airing must **not** start recording again. (Before this change, that expansion re-created
   the row and restarted the programme.) Without forcing an expansion you would have to watch for 16+
   minutes, on a programme with more than that left.

Any log line containing **`database busy`** or **`still unlanded`** is worth sending (search
case-insensitively — the start-write line says `was lost` in lowercase). Before this fix a lost
scheduler write was completely silent, so nobody knows yet how often it happens. Watch in particular
for **`stale Recording row could not be reset`**: while it keeps repeating, the startup reset has not
landed and no schedule can start. `recording rule delete DEFERRED` is a refusal this change introduced
(not a formerly silent failure): the rule is held back until an airing's status lands.

### 🖼️ Photoreal skins & meters — Phase 0 DONE, Phase 1 fixed (uncommitted), the rest waits on six owner decisions (2026-09-23)

The owner asked to make the skins and meters "more photorealistic". Research (five investigations and
a completeness critic) and the proposal are in **[`docs/PHOTOREAL.md`](docs/PHOTOREAL.md)** — read its
constraints section first: a tray meter's dial is **26 px tall at 100 %**, so realism has to come from
light, colour and crisp 1-px detail, and the biggest lever is making the meters bigger (an owner call).

**Phase 0 — `RabbitEarsRender` — is built and verified:** `Win32/render/RabbitEarsRender.cpp`, a
GUI-gated console tool. It renders every meter look x kind, the tank and every skinned strip to PNG
by driving the meters' real WndProc on hidden windows. Its three production seams are read-only or
test-only (`miniMeterSnapshot`, `bufferMeterSnapshot`, `skin::setStripClockForTest`) and the app never
calls them. Output: 56 PNGs, byte-identical to the scratch proof of concept (itself pixel-identical to
the app's compiled objects) and across runs. Both theme flags build clean; the classic build renders 12.
**Adversarially reviewed** (2 lenses, 25 findings, 24 upheld on verification, 1 refuted): none touched
the production seams; all were doc overstatements in PHOTOREAL.md and tool hardening (`--strip-only`
dropped the VU strip, `--time` unvalidated, unchecked GDI+ startup, a crop guard, `.gitignore` for
`render-out/`), all applied — the render output stayed byte-identical. Two were answered with
documentation instead of changed output, to keep that byte-identity: the `default` strip shows all four
meters (not the default install's two), and the tray-sheet title prints `windowBg` as a raw COLORREF
(`0x00BBGGRR`). Either is a one-line change if a future sheet needs it — then re-baseline the PNGs.
**Not committed at the time of writing** — the owner commits.

**It found six existing visual defects** — Phase 1 candidates, listed in PHOTOREAL.md: the VU "red
zone" is near-white, the VU needle's shadow reads as a second needle, the tank's readout covers half
the tank, the Light skin's unlit LEDs are near-black, the Light skin's underglow is invisible, and
Tube/Scope glows bleed over the border.

**Phase 1 — the six defects — is FIXED in the working tree (2026-09-23), not committed.** Win32-only
(`MiniMeter`, `BufferMeter`, `Dialogs`, `underglow.hlsl`; nothing under `common/`). Each was rendered
before/after and compared pixel by pixel, per meter: on a dark panel LED/LCD/Tube are byte-identical
inside every dial, the dark skins' strips are byte-identical outside the meters, and the VU at 100 %
scaling differs only at the red zone. **Adversarially reviewed** (code + every claim against the
pixels): 1 medium — the Meters colour picker, seeded with a RESOLVED Light-skin colour, would have saved
it on an unchanged OK and broken the meters on the next dark skin — plus an idle Scope trace
half-clipped, a peak role that ran the Light Bitrate ramp backwards, and several over-claiming comments;
all fixed and re-verified. Both theme flags build clean, `--selftest` ALL PASS, the classic build's dark
sheets are still byte-identical to the engine's. Full table, the taste calls it leaves and one tiny
pre-existing gutter overlap it found: **PHOTOREAL.md "Phase 1"**.
⚠️ Phase 0 and Phase 1 touch the same files (`MiniMeter.*`, `BufferMeter.cpp`). To commit Phase 0 on
its own first, its exact state was saved as git tree **`228ddb5`** (all twelve Phase 0 paths, including
the untracked `render/` and `PHOTOREAL.md`) — `git restore --source=228ddb5 --staged -- <paths>` stages
Phase 0 without touching the working tree. (An unreferenced tree object: `git gc` may prune it after
~2 weeks.)

**Next:** the owner looks at the Phase 1 before/after sheet and the live tray, and answers the six
decisions at the bottom of PHOTOREAL.md (the size question matters most) — ideally with the Phase
Linear 400 photo, the mockups, and one real screenshot. Keep rendering before/after sheets for every
visual change and hand the owner the pair, not the live app.

### 🧪 Dev side profile — run a build beside the installed app (2026-09-23, uncommitted)

```
powershell -File scripts\run-profile.ps1            # build\Win32\RabbitEars.exe as profile "dev"
powershell -File scripts\run-profile.ps1 -Refresh   # re-take the library snapshot first (dev copy closed)
```
`RABBITEARS_DATA_DIR` pointed at `%LOCALAPPDATA%\RabbitEarsProfiles\<name>` makes an instance a
**side profile** (`Win32/platform/Profile.h`): its own single-instance mutex (hash of the data dir),
"RabbitEars · <name>" in the title bar, and it **never** touches the per-user wake-to-record task (the
toggle is greyed) or WinSparkle (per-user registry state; an update from a profile would run the
installer and close the installed app). A data dir that IS the default one is the normal install.
The script snapshots the real DB read-only (SQLite online backup, 0.5 s for 411k rows), strips
`scheduled_recordings` + `recording_rules` from the COPY, refuses an exe that predates profiles (it
would take the normal mutex and clear the real wake task), and validates `-Name`.
⚠️ **Gotcha that cost 25 minutes:** the dev tree is on `G:`, an SMB share, and launching an exe from
there through the SHELL (`Start-Process`, Explorer) raises an "Open File – Security Warning" that
blocks until someone answers it — it looked like the script hanging. The script now uses
CreateProcess (`UseShellExecute = false`). Still shared by both instances: the logo cache, the
recordings folder, and the provider's connection limit.
**Adversarially reviewed** (1 pass): 1 medium (an old exe would clear the real wake task — now
refused) + 3 low (unvalidated `-Name`; WinSparkle shared; the wake toggle promising a wake that could
not happen) + 2 nits — all fixed. **Snapshots of the reviewed trees** for splitting commits: Phase 0 =
`228ddb5`; Phase 0 + Phase 1 + this profile + the 0.2.18 bump = `de8eece` (unreferenced tree objects —
`git gc` may prune them after ~2 weeks; `git restore --source=<tree> --staged -- <paths>`).

### What still needs the owner

**0.2.17 shipped better verified than anything before it** — all four changes were confirmed on the
owner's real 411,149-row library BEFORE the cut, rather than after. What is left:

0. ✅ **THE FIRST REAL VOD SYNC RAN (2026-07-28) — and it works.** Owner's live provider:
   **43,606 movies, 67 categories**, all with group titles and `added_at` populated, the 🎬 Movies
   root appeared in the sidebar when it finished, films play, and seek/pause/scrub work on them.
   The headline feature of 0.2.16 is no longer unexercised.

   ⚠️ It also **doubled** the movie library — the m3u/sync `:80` mismatch — ✅ **FIXED by schema v9
   in 0.2.17**, which merged the 43,599 duplicates away on the owner's live database.

   🔴 **STILL OUTSTANDING, and it is now the single least-exercised path in the app: run the sync a
   SECOND time.** The first can only INSERT; the second is the one that calls
   `retireMissingChannels` in anger and can **DELETE**. *"Movie sync done — N added or updated,
   **0 removed**"* is the healthy answer, and with canonical URLs it should now UPDATE the existing
   movies rather than adding any. A removal count out of proportion to what the provider actually
   dropped is the failure to watch for. If it ever goes wrong the library is rebuildable: delete the
   playlist and re-import.

0b. 🔴 **Schema v9 on somebody else's library.** It ran cleanly on the owner's (454,195 → 410,596,
   integrity ok, 14/14 favourites kept) and is a no-op on a live-TV-only one, but that is the only
   real library it has ever touched, and it is the first migration here that REWRITES existing rows.
   *First place to look if any user reports a wrong or empty channel list after upgrading to 0.2.17.*

1. ✅ **ANSWERED ON DEVICE (2026-07-28) — and the FIRST answer here was WRONG. Read the correction.**
   The initial pass sampled ONE live channel (`NL - SPONGEBOB`), saw no scrub bar, and this entry
   recorded "absent on live channels — 0.2.16 is invisible to existing users". **A wider look
   disproved it the same day:** BBC News shows `0:36 / 0:36`, another channel `1:00`, another
   `1:54` — and **all of them actually rewind.** These are real HLS DVR windows, so libVLC's
   `is_seekable` is telling the truth and the bar is doing something useful.
   **Verdict: leave it exactly as it is.** A short rewind buffer on live TV is a capability, not a
   glitch, and suppressing it would throw away working functionality. What is wrong is only the
   CLAIM: 0.2.16 is *not* invisible on live channels — on any provider offering a DVR window it
   adds a working rewind, which is a nicer surprise than the one we were braced for.
   ⚠️ **The methodological lesson is the point of keeping this entry.** One channel was treated as
   the answer to a question about a whole class of streams, and the wrong conclusion was written
   into three documents before a second sample was taken. `is_seekable` varies PER CHANNEL on one
   provider — sample several before concluding anything about it.
2. **The rest of the 0.2.16 pass** — the glass bezel (does a framed tank beside four framed
   mini-meters resolve the 0.2.15 "needs work"?), the scrub bar on something actually seekable, and
   the two 0.2.15 leftovers below (the empty-tank fix, the bezel).
3. **A real VOD sync**, once the worker exists — against a 1-connection line, not during playback.

⏳ **The recon account expired ~2026-07-28** (`exp_date` 1785276000 against a server clock of
1785155974 — ~33 h after the run). Anything needing a live VOD stream needs a renewed line. The
recon report itself is saved and re-runnable: `RabbitEarsCli --xtream` against any provider.

---

✅ **0.2.15 SHIPPED** (2026-07-26) — tag `v0.2.15` @ `1324f5f`, `0.2.15.365`, three signed installers on
GitHub release `v0.2.15`, both appcasts LIVE @ `77035ed` (feeds AND enclosure URLs verified HTTP 200).
See the "Current state" block for the full feature list, the NO-GO blocker the pre-release check caught,
and the two review lessons worth carrying forward.

**Owner-verified on-device before the cut** — unusually thorough for this line, and it mattered because
0.2.15 is almost entirely visual: tank, VU meters, VU colour change, About box, PIP swap all confirmed
on the real x64 build. That leaves **only two things unseen** in the shipped release:
- **the empty-tank fix** (`200e5bc`) — landed after the pass. Play a channel, stop it, and the tank
  should drain COMPLETELY rather than leaving a dim bottom stripe; the sim should also go idle a
  couple of seconds later, where before it ran forever.
- **the glass bezel**, which the owner explicitly accepted as-is: *"needs work — but ok for this
  release"*. Deferred to **pass 4** in `BACKLOG.md`, written as an investigation with a shortlist of
  suspects rather than a fix, because "needs work" does not say which way it is wrong.

**🎬 The next EPIC, if it is wanted: Xtream VOD + Series (`BACKLOG.md`, scoped 2026-07-26).**
RabbitEars has **no VOD support at all** today — no seek API in the player, no scrub bar, no
duration/resume/watched in the `Channel` model, and no Xtream `player_api.php` client (the Xtream
handling that exists treats those playlists as flat lists of live channels). Also: **there is no JSON
parser in the repo**, and `player_api.php` is JSON-only. Estimated ~15–22 focused days; BACKLOG holds
the full breakdown, the risks, and a three-release plan that lands at **0.3.0** rather than starting
there. **Two things must happen first, in order:** a 30-minute reconnaissance of the owner's real
provider (panels are wildly non-standard and some disable the API), then a design doc
`Win32/docs/XTREAM_VOD.md` written BEFORE any code — exactly as `THEME_ENGINE.md` was for the one
prior epic of this size, and with the same obligation to flag the shared-core boundary to the macOS
team, since the client, parser, schema and models all land in `common/`.

**Candidates for 0.2.16** (as judged before the work started; ✅ = now landed in `ffb69dc`):
✅ **wire the glass into the buffer meter** — done, and it was indeed the item with the clearest
rationale; whether it resolves the bezel reservation is still an owner call. Glass bezel **pass 4**
remains open and is now better informed (the tank is no longer the unframed odd one out, so if the
bezel still reads wrong, the suspects narrow to the three luminance steps / the light skin / the
corner pip). Still open and untouched: the **buffer-depth tester task** (does `bufferedBytes` report
at all on IPTV?); the About box's **"Bg" swatch not saying it is the VU lamp**; the **x86-64 arch
label**; and Authenticode signing (still owner-gated, also unblocks the Microsoft Store track).

**Still open from 0.2.14:** the 22 dead-link verdicts from that release's one real sweep have never
been confirmed as true positives — much less pressing now that "Clear dead-link results" makes a wrong
verdict one click to undo, which is precisely what made graduating the checker safe.

✅ **0.2.14 SHIPPED** (2026-07-26) — tag `v0.2.14` @ `aa8580f`, `0.2.14.349`, three signed installers on
GitHub release `v0.2.14`, both appcasts LIVE @ `d594fd0`. Six features + a background worker — see the
"Current state" block above for the full list and the reasoning behind each.

**Pending the owner's on-device pass** (0.2.14 shipped with less runtime verification than usual):
- **"Skip this airing"** has never been exercised on a real series rule.
- **The Unicode case-fold fix** has never been tested against a non-English guide (the owner's library
  has no EPG at all — see the deferred TV-Guide item).
- **The dead-link checker** got one real sweep (31 alive / 22 dead / 53 written). Worth confirming those
  **22 are genuinely dead** rather than false positives — with "Hide unavailable" on they vanish from the
  grid, and a wrong verdict is invisible until a user goes looking for a channel.
- Everything else (System dialog, log levels, PIP toggle + both PIP fixes, VU, glass) was owner-seen.

**Candidates for 0.2.15:** the About-box tip section (owner-requested — the tip buttons have no
explanation); further **glass** work (a bezel/frame is the top idea — see BACKLOG for the explicit "do
NOT reintroduce" list); the **PIP right-click menu + PIP⇄main swap**; graduating the dead-link checker
out of beta once it has mileage; Authenticode signing (also unblocks the Microsoft Store track).

📚 **The shipped-release blocks for v0.2.13 and older moved to
[`HANDOVER-ARCHIVE.md`](HANDOVER-ARCHIVE.md)** — including the long write-ups for localization,
wake-to-record, the recording scheduler, saved layouts, favourites I/O and the ARM64 port.

## Seed prompt for a new session

Paste this verbatim to start a fresh session with working context restored:

> You are continuing **RabbitEars**, a native **Windows Win32 / C++20** IPTV player on **libVLC
> 3.0.23** with a shared **`common/`** core (also feeds the macOS app), dark "Claude-desktop" chrome
> (coral `#D97757`, custom `WM_NCCALCSIZE` title bar), CMake + Ninja + MSVC (VS 2026), deps
> vendored/NuGet. Repo `G:\RabbitEars` (a TrueNAS SMB share).
>
> **Read `Win32/HANDOVER.md` first — its top block "▶️ RESUME HERE" is where things stand and what is next**; the
> "🧹 0.2.22-dev — the cleanups batch" block under it is this cycle's work so far, the "✅ 0.2.21 — SHIPPED" block the
> last release's record, and the "⏸ STATE 2026-09-27" blocks under that what went into 0.2.21. Plus `Win32/BACKLOG.md` (the next cycle's candidates) and `Win32/docs/PHOTOREAL.md` (the
> photoreal epic — stages A, B and C are done; the owner's decisions are recorded there). Older history:
> `Win32/HANDOVER-ARCHIVE.md`.
>
> **State:** **0.2.21 SHIPPED 2026-09-27** (tag `v0.2.21` @ `6fe1164`, 0.2.21.454) and its auto-update is LIVE (the
> owner pushed; both appcasts serve 0.2.21.454). macOS is at 0.2.17. **0.2.22-dev:** the owner's first pick, "the
> cleanups batch" (libVLC's routine HTTP/2 resets at Debug; a guide link naming several guides; search marking that
> follows the match — an exact FTS5 fold table; the mac flags) — see HANDOVER's "🧹 0.2.22-dev" block for whether it
> is committed and owner-checked. `--selftest` 919 checks; i18n 649 keys × 4; `APP_VERSION` is 0.2.22.
>
> **What 0.2.21 changed that you need to know:** the meters can be Standard / Large / Extra large (an own row above the
> transport row; the strip-edge drag; the pop-out meter bridge; optional labels — `Win32/ui/MeterTray.h`,
> `MeterBridge`, `MeterLabels`); three NEW looks, Studio LED / Backlit LCD / VFD, whose cells scale with the meter
> (`Win32/ui/PhotoCells.{h,cpp}` — a GDI-free rasteriser with a per-meter sprite cache; the classic painters untouched);
> skins as materials (`SkinMaterial` in `common/ui/Skin.h`: Dark Anodised, Light Satin, Cyberpunk NeonGlass, Steampunk
> Brass — the new looks' frames `paintPhotoBezel`, the GPU strip `underglow.hlsl applyMaterial`); the tank's opt-in growing
> dots (Settings ▸ Meters, id 2039, `BufferMeter.h bufferLedPitch`); the Spectrum needle reads the programme's RMS level
> whatever the volume (`SpectrumTap`); catch-up playback (experimental); the TV Guide's ~0.25 s first open. **The
> owner's rules for meters and skins:** the classic looks (LED, Tube, LCD, Scope, VU, Silver VU) and the classic tank
> stay byte-identical; new looks are APPENDED to `MeterStyle` (the Meters dialog's combo index == the enum;
> `kMeterStyleCount`; the codec is header-inline and round-tripped by --selftest); a skin's material goes on the new
> looks only; the four built-in skins may be upgraded in place.
>
> **Next — ask the owner which first** (all in BACKLOG): the status line stuck on "Buffering 100%" during playback (in
> the owner's latest screenshot); catch-up scrubbing (a new timeshift request at the target time); C3 — owner-drawn
> transport controls so the strip's material shows everywhere (the owner put it on the backlog); the tank's own frame
> when its dots grow; stronger Dark / Light strip materials; the dock gutters and title bar as materials; `wordish` vs
> unicode61's separators (search marking); the mac team's flags (BACKLOG 🍎).
>
> The repo has TWO writers (the mac team pushes to `main`): run `git fetch`, `git status`,
> `git log origin/main..` and `git log ..origin/main` first; verify `git ls-remote origin
> refs/heads/main` == HEAD immediately before building anything for a release.
>
> **Tools that change how visual work is done:**
> * `build\Win32\RabbitEarsRender.exe <outdir> [--skin ID] [--no-strip | --strip-only] [--meter-height DP]
>   [--meter-labels] [--bench-paint]` renders every meter look, the tank and every skinned strip to PNG from
>   the REAL paint code, byte-reproducibly; `--bench-paint` times every look's per-frame tick+paint at
>   30/50/72/120 dp (144 dpi). The classic sheets (`tray_*`, `preview_*`) must stay byte-identical; the photoreal
>   looks go to their own files (`looks_*` — each beside its classic twin, their tank with the growing dots —
>   `lookspreview_*`, `strip_*_{studioled,backlitlcd,vfd}_dots*`); every `strip_*` changes when a skin's material
>   does. Take "before" renders from the current HEAD, render after, byte-compare, read the PNGs yourself (crop and
>   zoom with Pillow), and hand the owner a labelled sheet. The "150dpi" sheets are 156 % scaling.
> * `powershell -File scripts\run-profile.ps1 [-Refresh] [-Exe <copy>\RabbitEars.exe]` runs a build
>   BESIDE the installed app as profile "dev" on a snapshot of the real library (its log:
>   `%LOCALAPPDATA%\RabbitEarsProfiles\dev\rabbitears.log`). Give the owner a COPY of the build
>   (`build\check-…\`: the exe, libvlc*.dll, WinSparkle.dll, plugins\) so your next build does not collide
>   with their test (LNK1168); two copies cannot run at once (one profile). **This sandbox cannot drive the
>   GUI — the owner drives the screen; tell them exactly where to look** (e.g. catch-up: none of their
>   favourites keeps an archive — use "UK - BBC 1 UHD" in |UK| GENERAL). The owner runs at 150 %; their last
>   screenshot: Dark skin, an own row at about Extra large, Studio LED Spectrum + Bitrate, a classic LED Signal, a
>   Silver VU on Frames, labels on. **Hash-check a copy's exe against the build before handing it over.**
> * `RabbitEarsCli --guidebench <copy> [now]` / `--epgsearch <copy>` time the guide build and searches
>   on a COPY of the real library (never the live DB — opening it can migrate it).
>
> **The one number that matters for perf:** the owner's library is **411,149 rows** (366k "live" — mostly
> Xtream SERIES EPISODES, which are kind 0 too; only 4,795 carry a tvg-id). Measure against it.
>
> **Traps that have cost real time:**
> * **A confident comment is not a verified fact** — every review still finds over-claims, including in
>   HANDOVER, commit messages and your own test messages. Verify or weaken (count the mutations, recompute the numbers,
>   look at the pixels — two visual defects this time were in the renders all along).
> * **`common/` is shared with mac** (Apple clang, not compilable here): additive changes only; grep
>   `mac/` first; update `docs/SKIN_MODEL.md` when the skin model changes; flag rather than edit their tree.
> * **The working tree may NOT be overwritten in place** (the permission classifier blocks
>   `git checkout-index -a -f` / restoring a tree over it). To build or commit a tree that is not the working tree:
>   `git archive <tree> | tar -x -C <scratch>\src`, copy `build\libvlc_pkg` into `<scratch>\src\build\libvlc_pkg`,
>   build both flags there with `<scratch>\src\scripts\build.cmd -DRABBITEARS_BUILD_GUI=ON -DRABBITEARS_UPDATER=ON
>   -DRABBITEARS_THEME_ENGINE=<flag>` (a FRESH configure defaults the GUI OFF and builds only the CLI — a "both flags
>   pass" that never compiled the GUI files), selftest; build the commit tree with a temporary
>   index (`GIT_INDEX_FILE=<tmp> git read-tree HEAD; git add -- <paths>; git write-tree`) and check it equals what
>   you built. Every commit this cycle was built from a clean export of exactly its tree first. Snapshot the working
>   tree the same way before a risky step.
> * **Patch scripts:** write them to a FILE (Write tool) with r'''…''' raw strings — inline heredocs mangle escapes,
>   and in a normal Python string a Windows path's `\b` is a backspace. Assert every anchor exactly once before writing;
>   keep CRLF/LF (files are mixed). The scratchpad helper `ph.py` did this — recreate it if the scratchpad is gone.
>   `PYTHONIOENCODING=utf-8` to print non-ASCII.
> * **Build through PowerShell** (`cmd /c "scripts\build.cmd …"`) — `cmd //c …` from Git Bash once did nothing
>   silently and a selftest ran an old binary. Confirm a rebuild (the exe's time, a changed message) before trusting a run.
> * **MSVC evaluates `expect(cond, msg)` arguments in no fixed order** — compute the state first when the
>   message quotes it. A background `python` run buffers its output until it exits (`python -u`).
> * **Never pipe `--selftest` into `Select-Object -First`/`head`** — the next selftest shares its fixture DBs:
>   bogus [FAIL]s. Write it to a file (`*> st.txt`) and read the file. `Remove-Item` on scratch folders is blocked.
> * **Reviewers:** background agents, told in so many words never to open anything under `%LOCALAPPDATA%\RabbitEars*`,
>   never to build or edit; give them a FROZEN copy (a diff file + copies of the changed files) — the working tree may be
>   mid-mutation. One reviewer for the code, one for claims vs evidence (with the renders).
> * **Mutation-test every new check** (patch, `cmake --build build --target RabbitEarsCli`, `--selftest` to a file,
>   restore byte-for-byte, rebuild). **The script's verdict is only as good as its matcher:** a reworded check turns a
>   caught mutant into "MISSED" — read the FAIL lines; re-anchor mutants after every refactor (a stale anchor aborts the
>   run); a mutant that removes a bounds check can read out of range — make it write into the forbidden region instead.
>   Check a mutant is not EQUIVALENT (e.g. a "warm cache == fresh cache" test cannot see a bug both caches share —
>   compare against a cache that never evicts). GUI-only code (menus, the dialog's knob rules, the drag) has no
>   selftest — say so. Pure math the GUI uses goes header-inline so the CLI can test it.
> * **The glass cover** (`common/ui/GlassMask`) paints an ABSOLUTE grey bezel over a meter's chrome band: a look that
>   draws its own frame must build the mask at the frame's width and neutralise that band (MiniMeter `ensureBack`).
> * **HLSL:** a `sin()` hash is outside D3D's accuracy range at large arguments (differs by GPU) — use integer (PCG)
>   hashes; the strip shader reads `SkinMaterial` as a NUMBER (static_assert in SkinStrip.cpp) — append, never reorder.
> * **SQLite:** an error can end the WHOLE transaction (SQLITE_FULL/IOERR, RAISE(ROLLBACK)) — check
>   `sqlite3_get_autocommit` before carrying on. Another connection's commit moves `PRAGMA data_version`;
>   the app's connection is not the only writer of `epg_programmes` (EpgStore). Schema v11 put TRIGGERS on
>   `channels`; workers open with `upgradeSchema=false`. Alias a subquery's columns (`AS`).
> * **Pixel diffs:** Pillow's `getbbox()` on an RGBA difference looks at ALPHA only — convert to RGB first.
>   PowerShell: `"h$h:"` is a scope-qualified variable — write `"h$($h):"`.
> * **Launching an exe from `G:` through the SHELL** raises a blocking security prompt — use CreateProcess
>   (`run-profile.ps1` does). **`LNK1168`** = RabbitEars is running: close with `WM_CLOSE`, never kill.
> * **Command ids:** a genuine gap only (computed ranges 2051–2062, 2079–2098, 2100+ have no literal);
>   2034–2039 are the Settings ▸ Meters items (2038 = Meter labels, 2039 = the tank's growing dots); 2040–2043 are
>   free. WM_APP+12 is WM_APP_VOD_ARCHIVE (+10 is ChannelGrid's).
> * **Release** (docs/RELEASING.md): bump ONLY `APP_VERSION`; the owner pushes; `ls-remote` == HEAD before building and
>   before tagging; build x64 (`-DRABBITEARS_THEME_ENGINE=ON` explicitly) + `build-arm64.cmd -DRABBITEARS_THEME_ENGINE=ON`
>   + the three installers (the universal one can fail once — "EndUpdateResource … antivirus" — re-run, check ~63 MB);
>   give the owner the installers' SHA-256s; they sign on the Mac with the long form
>   (`SIGN_UPDATE="$(ls build-mac*/sparkle/bin/sign_update | head -1)" SIGN_UPDATE_ARGS="--account SQLTerminal"
>   scripts/sign-release.sh "<installer>"`) from copies on their share; verify each signature on Windows (Python
>   `cryptography` Ed25519, the key in `Win32/platform/Updater.cpp`) over the local bytes and again over the bytes
>   downloaded back from the release (valid on its own file, INVALID swapped); `make-appcast.ps1 … -Tag v<ver>` (check the
>   printed url=); the GitHub release needs the owner's explicit yes (it is public); commit the appcasts ONLY after the
>   release exists — the owner's push of that commit is what makes auto-update live.
> * **Provider logins are secrets** (query or path — including `/timeshift/USER/PASS/`): never print a URL
>   from the DB or a log unmasked, never put one in a doc or commit. The log masks them by shape.
> * **Build with `-DRABBITEARS_THEME_ENGINE=ON` explicitly** and verify BOTH flags before committing
>   (leave the cache at ON).
> * **i18n:** edit `common/i18n/*.json` (CRLF, 2-space indent, exactly `json.dumps(…, indent=2, ensure_ascii=False)`
>   layout) → `python tools/i18n/gen_i18n.py` (`--check` must pass); never hand-edit `common/core/Strings.*`; append
>   keys at the END of `keys.json`; 649 keys × 4 languages; `zh-HK` is an override layer; CJK is a machine draft (use
>   the glossary's words — e.g. zh-Hant 量表 for "meter"); avoid plurals in English templates. A key's `comment` is
>   what the translator sees — keep it true (thresholds, where the string shows).
>
> **Working rules:** every change adversarially reviewed (background agents) + built with BOTH theme
> flags + `--selftest` ALL PASS before committing; render before/after for anything visual (the existing
> looks must stay byte-identical — the owner's rule); hand every runtime check to the owner with exact
> steps and a hash-checked copy; never conclude anything about a class of streams from one channel. Commit only when
> asked; stage specific paths (never `git add -A` on the real index); end commit messages with the Co-Authored-By
> trailer. Anything public (a release, a tag, a push) needs the owner's explicit yes — the owner pushes.
