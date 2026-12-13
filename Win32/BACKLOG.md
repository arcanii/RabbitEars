# RabbitEars — Backlog

Parked / not-yet-scheduled work, split out of `Win32/HANDOVER.md` (which stays the single entry
point for **current state**; this is the parking lot for **what's next**). Ship small items as 0.1.x
point releases; the **theme engine** is the big 0.2.x epic. Windows-team doc — kept under `Win32/`
so it doesn't collide with the macOS team's root-level edits (they own `mac/`).

---

## 🤖 Agent control (MCP) on Windows — 0.2.22-dev (2026-12-13)

Built from `Win32/docs/AGENT_CONTROL_PROMPT.md`; the record is HANDOVER's "🤖" block, the design
`docs/AGENT_CONTROL.md`. Left open:
- **The wake task after an agent's schedule is not verified end to end.** `schedulesChanged` and
  `rulesChanged` call `syncWakeFromSchedules`, as the guide's Schedule recording and Record series do, but
  the end-to-end run (`scripts/agent-control-e2e.py`) uses a `RABBITEARS_DATA_DIR` profile, and a profile
  never touches the wake task, by design. Check on a normal install once 0.2.22 is out, with nothing
  else scheduled: schedule a recording from an agent, then Settings ▸ Recording ▸ Run wake task now is
  enabled (it is for any pending schedule, so an otherwise empty queue is what makes it a test).
- **The Windows dead-link sweep does not stand down for playback** — a click's or an agent's (mac's does).
  Pre-existing: only `WM_DESTROY` cancels it, so on a one-connection line a sweep's probe can collide with
  the stream the user just started.
- **Not exercised by any test** (the self-test runs as one user on one machine):
  `PIPE_REJECT_REMOTE_CLIENTS`; a client of another account actually being turned away (the comparison
  itself is tested, against SYSTEM's SID); the relay turning away a foreign or Low-integrity server (the
  integrity comparison is tested against a real Low child; the accepting path runs in every test); a
  Low-integrity client being kept out by the pipe's (absent, so Medium) integrity label; the reuse of an
  instance a client left at once — reviewed, not tested. Nor is `CREATE_BREAKAWAY_FROM_JOB` exercised
  against a real MCP client's job object.
- **Smaller points the reviews left** (2026-12-13): the 5 s recording latch is keyed by the player's
  address, so a pane rebuilt at the same address within 5 s could inherit it; a minimized window that
  was maximized comes back at its normal size when an agent plays into it (`SW_SHOWNOACTIVATE`, not
  checked); the wake note follows the setting, not whether `syncWakeTask` registered the task; a
  background pane an agent stops keeps its last frame on screen; a same-user client that floods the pipe
  can starve its own replies and hold the UI thread in `drain`; the client and server identity checks go
  by process id (a reuse race — `ImpersonateNamedPipeClient` would close it); a send that times out just
  as it completed is retried, so that call can run twice (as on mac); an elevated relay with a
  non-elevated app (or the reverse) is untested (the rule allows it: Medium or the relay's own level).
- **From the fourth review** (of the fixes, 2026-12-13): `set_view` reports success with the layout
  unchanged in the one case `applyViewMode(…, askUser = false)` refuses after `layoutBlocked` passed (a
  recorder starting in between) — the reply's `layout` shows it, but `setLayout` has no way to say why;
  the copy command does not escape `$`, a backtick or `%` in a profile path; with two connections, one
  whose wake-up post fails can leave the other's line waiting for the next line (needs a refused
  `PostMessage` at that instant); the end-to-end "still stopping" check passes with zero refusals (it
  depends on the recorder still closing — every recorded run saw one); a pipe that stopped itself (its
  name taken) shows as on in the menu (the setting) and tells the user nothing until they toggle it.
- **From the review of the lapsed-guide notes** (2026-12-13): **whats_on (`programmesForChannel`) and get_status's
  `on_now` (`nowNext`) match a channel's tvg-id EXACTLY**, while the TV Guide and the guide search match the
  normalised id (before '@', lower-cased) — a channel tagged `CNN.us@SD` shows its programmes in the guide but an
  empty `whats_on` (now without a wrong note: `guideEndUtc` falls back). Shared code (mac too): an exact query first,
  then a normalised fallback, as `guideEndUtc` does. Also: a NON-empty `whats_on` that the guide's end cuts short says
  nothing ("tonight" asked at 6 pm, the guide ending at 8); `guideEndUtc` reads "no rows", "a read error" and "only
  programmes without a stop time" all as 0; the notes are read outside the result's snapshot (a refresh in between
  could make them disagree — harmless); untested — a search where only some playlists' guides lapsed (the one note
  that names playlists), disabled playlists, the gap case (the fixture's only gap is shorter than the 1-hour window).
- **The Settings ▸ AI Agents menu** is GUI-only: the Yes/No question, the check mark and the copied command
  are checked by hand (HANDOVER says whether that has happened).

---

## 🔎 EPG search + calendar — the active work (owner request, 2026-09-24)

The plan, what step 1 shipped, and every measurement behind it: **`Win32/HANDOVER.md` → "0.2.19-dev —
the owner's two EPG requests"**. In short: step 1 (refresh progress, Set Guide URL, log masking) and
**step 2** (ONE guide search box for channels + programmes, FTS5 + schema v10 — `0892cf4`, design and
as-built record in `docs/EPG_SEARCH.md`) SHIPPED in 0.2.19; **step 3 (calendar) is parked** —
the owner's provider publishes ~6 h of future guide and its Xtream API none.

Open items this work left or found (none blocking):
- ✅ **FIXED after 0.2.19 (unreleased): the TV Guide's scrollbars were light in the dark theme** — the
  window's own `WS_HSCROLL`/`WS_VSCROLL`, which `applyDialogDarkMode`'s child pass never reached. Now
  `themeGuideChrome` (`Win32/ui/EpgGuideControl.cpp`) also calls `SetWindowTheme` on the guide window
  itself (`DarkMode_Explorer` for a dark skin; the theme REMOVED for a light one) — shown on a captured
  test window to darken a top-level window's own bars, and removing it to bring the light bars back.
  Also: **a live skin switch now repaints an open guide** (`epgGuideRefreshTheme`, from
  `applyActiveSkin`) — it never did, since the main window's redraw does not reach this separate
  top-level window. Owner check: the bars beside the guide and its results are dark; switching skin
  with the guide open restyles it at once.
- ✅ **DONE for 0.2.20 (unreleased) — the owner's 0.2.20 list (2026-09-25):**
  - **The guide coverage line** (from a user who saw ~20 guide channels): "ⓘ Guide data for N of M
    channels with a guide ID" in the guide toolbar; a click explains the rest — ids in playlists with no
    guide link, ids the guide has no programmes for, guide channels matching none of the user's — and the
    same counts go in the diag log (`TV guide first-open` / `TV guide: no rows`) and under an empty
    guide's notice. Counted in `onEpgGuide` with `Database::distinctLiveGuideIds()` + `liveGuideIds()`
    (two queries on the tvg-id index, ~3 ms each).
    In search: "Also in your channel list, not in the guide: N" (`countUncoveredChannelNames`).
  - **All-day programmes** read "13:00 – 13:00 (24 h)" (`timeRange`, `GuideTimeRangeLong`).
  - **Set Guide URL warns** when the address looks like a playlist (`looksLikePlaylistUrl`: get.php, the
    XUI path form …/m3u_plus, type=m3u[_plus], .m3u/.m3u8); No re-opens the prompt; a line naming both
    links takes the guide one.
  - **The main window's channel search on FTS5** — names only, triggers, schema v11:
    **[`docs/CHANNEL_SEARCH.md`](../docs/CHANNEL_SEARCH.md)** (0.1–1 ms vs 120–180 ms; a one-time
    3.9–4.5 s upgrade on the owner's 410k channels; FTS5-less builds ≤ 0.2.18 can no longer add, refresh
    or delete playlists or sync movies on a v11 database — accepted).
- ✅ **FIXED in 0.2.22-dev — marking gaps:** a result is now marked the way the search matched it. Through
  the index: `ftsFold` (`common/core/SearchFold.h`), a table of FTS5's own per-character fold generated from
  SQLite by `tools/fold/gen_fts_fold.py` (1,262 BMP characters) and checked by `--selftest` against the
  vendored SQLite for every BMP and plane-1 character. The old hand-written `searchFold` lacked 975 of
  FTS5's folds (Vietnamese / pinyin / Latin Extended-B, polytonic Greek, extended Cyrillic, Georgian,
  fullwidth …: found, left unmarked), folded 12 letters FTS5 keeps (Ø Đ Ħ Ŀ Ł Ŧ: marked where the index
  had not matched them) and compared the 25 combining accents FTS5 drops. By LIKE: the whole typed text,
  ASCII case only. An excerpt never ends inside the match. `searchFold` (the guide's channel filter) is
  now `ftsFold` + Ø Đ Ħ Ŀ Ł Ŧ, one for one — every fold it made before, it still makes. **Left:**
  `wordish` (Database.cpp) is not unicode61's separator set — 5,295 BMP characters are separators to
  unicode61 but word characters to it (◆ ・ ★ × …, common in Japanese EPG text), so a word right after
  one is found but left unmarked (measured by the 0.2.22 review against Python's SQLite 3.50.4); it also
  decides which typed words are searched, so changing it is a change of its own. Description marking
  still takes every typed word as a prefix (the index only the last).
- ✅ **Past programmes in search** (hidden by decision §7.4) come back in 0.2.21-dev (uncommitted) on the
  channels whose archive still holds them — "Already aired — catch-up", playable (catch-up, below).
- ✅ **FIXED in 0.2.21-dev (committed 2026-09-26): the loading box floated over other apps** — for the WHOLE
  refresh, not just the store (it is TOPMOST so it stays above the TV Guide window). Now MainWindow's
  WM_ACTIVATEAPP drops it while another app is in front, as the PIP policy does; and the store itself is
  off the UI thread (`Win32/ui/EpgStore`, HANDOVER "0.2.21-dev").
- **Found by the 0.2.21 reviews, pre-existing, not fixed:** (a) a Refresh Guide result (WM_APP_EPG_DONE /
  _STORED) that arrives while the user has a modal dialog open shows its own modal results box, whose
  close re-enables the main window under the outer modal (`showInfoDialog`, Dialogs.cpp) — the
  refresh's ~10 s download was always that window; (b) `applyPipTopmost` demotes with HWND_NOTOPMOST
  alone, which puts the PIP at the top of the ordinary windows — possibly above the app just switched
  to (the loading box now inserts itself below that app's window; the PIP could do the same, once the
  owner has looked); (c) `deletePlaylist` is void and ignores its step result, so a delete that times
  out behind another connection's write lock still reports "Playlist deleted".
- **A second guide source** is what the calendar needs. Today: one `epg_url` per playlist (since
  0.2.22-dev it may LIST several guides, merged per channel before the store — `core/GuideSources.h`), and
  `bulkInsertProgrammes` wipes the whole playlist's programmes on every refresh — a second source would
  need per-source rows (or merging) and a channel-id mapping (a third-party XMLTV rarely uses the
  provider's tvg-ids).
- ✅ **Catch-up — committed in 0.2.21-dev, labelled "(experimental)"** (HANDOVER item (2), eight review
  rounds; the owner's live test: the timing is right): 299 of the owner's 15,345 live streams keep an
  archive (1–3 days). Drop the "(experimental)" label once users report it works. Left open, reviewed and
  noted:
  - **No scrubbing:** libVLC does not treat the timeshift stream as seekable (no scrub bar — seen by the
    owner). A seek would have to be a NEW timeshift request at the target time (the archive's URL takes a
    start and a duration), with the scrub bar driven by the programme's own times rather than libVLC's.
  - **The status line can stay on "Buffering 100% — …" while a stream plays** (pre-existing, seen in the
    owner's screenshots): libVLC keeps sending Buffering events after Playing, and the handler rewrites the
    line on each; a Buffering event at 100% while playing could say "Playing — …" instead.
  - **Player events carry no stream generation** (pre-existing, found by the catch-up review, L2):
    `VlcPlayer::handleVlcEvent` posts (event, pane) only, so an event the PREVIOUS stream fired after the
    user started a new one — posted before the worker detached the old player's events — is handled as
    the new stream's: a late Error marks the NEW channel dead (`setDeadStatus`), a late EndReached says
    "Not in the archive" for the new catch-up. Sketch: a request counter bumped on the UI thread in
    `play()`, carried in the Play command, stored by the worker after `doStop` detaches the old events,
    packed into the event's LPARAM high 32 bits (x64/ARM64 only), dropped on the UI side when it is not
    the pane's latest. Touches every channel's playback — its own reviewed change.
  - **A catch-up restarts from its start** on a re-buffer (buffer slider), a PIP swap or split→single
    (L3; films do the same) — a resume position would need the archive's own time base.
- ✅ **0.2.22-dev — multi-URL `x-tvg-url`:** a guide link may list several guides (commas or spaces before
  each `http(s)://`). Refresh Guide splits it (`common/core/GuideSources.h`), fetches and parses each, and
  merges them — a channel's programmes from the FIRST guide listing it with a readable start; a guide that
  fails while others load is named in the results ("guide 2 of 3: …"); Set Guide URL keeps a typed list
  of guide-shaped links (or the playlist's own stored ones); the log registers each guide's login. Stored
  as before (no schema change). **Correction** to the note that stood here: the whole list does NOT fail
  with "Invalid URL." — WinHTTP parses it as ONE URL and asks the first host for a nonsense path (checked
  with `WinHttpCrackUrl` by the 0.2.22 review). Still never seen on the owner's playlists; mac still
  downloads the whole link (🍎 (7) below).
- ✅ **0.2.22-dev — libVLC noise:** libVLC's HTTP/2 resets `local stream N error: Cancellation (0x8)` (an
  HLS FAST channel, `*.wurl.com`, every ~6 s while playing normally — ~150 lines in 15 minutes of the
  owner's test) and `… Stream closed (0x5)` (in the owner's 2026-09-27 log: five within 2 ms of a
  Cancellation, on the same stream) are logged at Debug after the session's first
  (`Win32/ui/VlcLogFilter.h`); the app's exit logs how many were hidden, so a stream that keeps
  cancelling still shows at the default level.
- 🍎 **For the mac team (flag, not an edit of their tree):** (1) `mac/platform/Log.mm` masks nothing, so
  the mac log still records Xtream logins in clear — `Win32/platform/UrlRedact.{h,cpp}` is pure C++ and
  could move to `common/` if they want it; (2) ~~`XtreamCreds`' comment overstated '+' in a path~~ —
  fixed in 0.2.22-dev (comment only: `encodeComponent` writes `%2B` in both); (3) **step 2 changed the shared core** (`0892cf4`, `35b8826`) and
  it has only been compiled with MSVC: `SQLITE_ENABLE_FTS5` on the root `sqlite3` target (their build
  uses it), **schema v10** in `common/db/Database.cpp` (FTS5 tables; a mac build on it migrates the DB
  to v10 — empty tables, since nothing on mac rebuilds or searches the index; the next guide refresh
  just marks it stale), the new header `common/core/SearchFold.h`, and `foldChar` in
  `common/core/RecordingRules.cpp` (their series rules now also match Greek/Romanian titles across
  case). A mac search UI would call `refreshProgrammeSearchChannels()` then `searchProgrammes()` —
  `docs/EPG_SEARCH.md` has the contract. (4) **0.2.20 changes `searchChannels`** (`common/db`): channel NAMES only,
  case- and accent-blind, through an FTS5 index kept by triggers (**schema v11**, a ~4 s one-time
  upgrade at 410k channels) — no mac code change needed; mac 0.2.17 (no FTS5) cannot write channels to
  a v11 database. `docs/CHANNEL_SEARCH.md`. Also new and additive: `distinctLiveGuideIds`,
  `liveGuideIds`, `countUncoveredChannelNames`, `channelSearchIndexed`, `open(…, upgradeSchema)`; and
  `MainWindowController.mm`'s search comment (~line 1290, "triple-LIKE") is now stale. (5) **0.2.21-dev
  changes `common/db` (MSVC-compiled only):** new `liveGuideChannels()` — mac's
  `TvGuideWindowController buildRows` has the same 1.2 s `channelsByPlaylist` listing Win32 just
  removed, AND joins films too (no `kind` filter, so a film carrying a tvg-id can name a guide row);
  `programmeSearchState()` now re-checks when `PRAGMA data_version` moves; `searchProgrammes` runs in one
  read transaction (skipped if the caller has one open); `bulkInsertProgrammes` keeps the old guide and
  returns 0 when an error ends its transaction (it used to carry on in autocommit), when the DELETE, the
  refresh-time write or the COMMIT fails, when every row fails, or when the playlist no longer exists —
  and sets `lastError()` (0 with an EMPTY lastError = a guide with no valid programmes, stored, as before;
  see its comment in Database.h). (6) **Catch-up (0.2.21-dev) is additive in `common/`:** a new table
  `channel_archive` created on EVERY open (a mac build will create it too — empty, harmless); new
  `XtreamClient` functions (`xtreamTimeshiftUrl`, `xtreamLiveStreamId`, `parseXtreamLiveArchive`,
  `xtreamServerUtcOffset`, `XtreamAccount::timezone/serverLocalTime`); `Database::replaceChannelArchive`,
  `channelArchiveDays`, `liveChannelUrls`, `GuideChannel::id/archiveDays`, `ProgrammeHit::archive*`,
  and `searchProgrammes(…, bool withArchive = false, bool* truncatedPast = nullptr)` (defaults =
  unchanged behaviour; with archive the aired block has its own limit, in one pass by a window function —
  a subquery with explicit column aliases), `liveChannelUrls(pid, username = L"")`; the search's archive
  pick is the LONGEST archive among a guide id's channels (`refreshProgrammeSearchChannels`). 14 i18n
  keys. mac needs none of it; a mac catch-up would call those plus its own tz lookup (Win32 uses C++20
  tzdb) and should mirror `Win32/ui/CatchupSync` (which zone to trust, when a list may replace flags).
  (7) **0.2.22-dev changes `common/` (MSVC-compiled only):** `core/SearchFold.h` rewritten on a new
  GENERATED header `core/FtsFoldTable.h` (1,262-entry `inline constexpr` arrays; regenerate with
  `tools/fold/gen_fts_fold.py`) — both compiled into mac's `Database.cpp`, never yet by Apple clang;
  `searchFold` keeps every fold it made; `Database.cpp`'s search marking changed (mac does not call
  `searchProgrammes`); a new header `core/GuideSources.h` (`splitGuideUrls`, `mergeGuideSources`) — mac's
  Refresh Guide (`mac/src/app/MainWindowController.mm` ~3373) still hands a multi-guide link to one
  `httpGet`, which asks the first host for a nonsense path; 2 i18n keys (649). mac routes no libVLC log,
  so the Cancellation noise does not reach it.
  (8) **0.2.22-dev — agent control on Windows changes `common/mcp`, additively** (never compiled by Apple
  clang yet): two `AppControl` hooks whose defaults keep mac's behaviour — `layoutBlocked(ViewLayout)`
  (asked before every `setLayout`; "" = go ahead) and `canWakeToRecord()` (false = the "only while
  RabbitEars is open and the computer is awake" note) — and Windows wording in `McpTools.cpp` under
  `#if defined(_WIN32)` (mac compiles the `#else`, its text unchanged); 2 i18n keys (`…Win`, 662). Worth a
  look on mac: its **Copy Claude Code Setup Command** puts `-e RABBITEARS_DATA_DIR=…` BEFORE the server
  name, and Claude Code's `-e` / `--env` takes several values, so the name may be read as one more
  (not run — read from Claude Code's own help text, whose example puts the name first, as Windows does;
  profiles only); a mac `layoutBlocked`, if a mac layout switch can stop a recording; and mac's
  `friendlyName` (`MainWindowController.mm` ~431), which falls back to the host WITH any `user:pass@`
  for a URL with no file segment, and to the whole URL (query included) when even that is empty —
  `list_playlists` now masks such names for agents (`agentPlaylistName`, shared), but the playlist list
  still shows them. `kWakeNote` (Windows-only in effect) and `agentPlaylistName` are new in
  `McpTools.cpp`. The lapsed-guide notes (both platforms) changed after the mac selftest got its five checks:
  `Database::guideEndUtc(channel)` now falls back to the normalised id, `Database::guideHasProgrammesAfter` is new,
  the notes' hints differ (Set Guide URL when a playlist has no guide link) — mac's five still hold; the three new
  checks are Windows-only (port them to `mac/src/tools/selftest.cpp`), and none of it has met Apple clang yet.

---

> **🍎 2026-11-16 — the mac team caught up with every flag above (mac 0.2.22 on `main`, PRs #49–#55; not yet released).**
> Answers, for the Windows team: (1) masking — `UrlRedact.{h,cpp}` + `LogSecrets.h` MOVED to `common/platform/`
> (include names unchanged; `core-selftest` green); (3)/(4) schema v10/v11 + FTS5 — mac's guide search calls
> `refreshProgrammeSearchChannels`/`searchProgrammes`, the main search's stale "triple-LIKE" comment is fixed, and
> your programme-search / marking / channel-search blocks now also run in the mac selftest under Apple clang (the
> `FtsFoldTable.h` per-character check included — it passes); (5) `TvGuideWindowController` builds rows with
> `buildGuideModel` — `GuideModel.{h,cpp}` MOVED to `common/ui/`; (6) catch-up — `CatchupSync` MOVED to `common/ui/`,
> `TimeZone.h` to `common/platform/` as a seam (mac implements it with NSTimeZone; Apple's libc++ has no tzdb);
> (7) multi-guide — mac's Refresh Guide splits + merges; `HttpProgress.h` MOVED to `common/platform/` (mac implements
> `httpGetWithProgress`). The scheduler's mac start site (b4b3e4c's follow-up) is fixed. Photoreal: `PhotoCells`
> MOVED to `common/ui/` behind a new `common/platform/WinTypes.h` (`<windows.h>` itself on Windows — no code change
> there; `DockLayout.h`'s private RECT shim uses it too). mac draws skin materials as Flat (no skin engine). Every move
> kept the `"platform/…"` / `"ui/…"` include names, and the Win32 CMake only dropped the moved `.cpp`s (they build in
> `RabbitEarsCore`). The Win32 GUI build was NOT compiled here (CI's `gui-build` dies at `fxc` configure) — the next
> Windows build is the check that those moves are invisible to it.

## 🖼️ Photoreal skins & meters — decisions answered; stage A (meter size) committed 2026-09-26, stage B next

> **Update 2026-09-26:** the owner answered the six decisions (PHOTOREAL.md, "The owner's answers");
> Phase 1 and the VU instruments shipped in 0.2.18; **stage A — meter size (Large / Extra large, the
> strip-edge drag, the meter bridge) — is committed** (Win32/HANDOVER.md item (3)). The paragraph below is
> the 2026-09-23 record. Stage A left these for stage B:
> - **The fixed-pitch looks' cost at size.** A Tube-look Bitrate meter at 120 dp costs ~10 ms a frame at 100 %
>   and 150 % scaling, ~15 ms at 115 % (its history now fills the dial; `--bench-paint` runs at 144 dpi only —
>   the CHEAPEST case, `dpx(3)` rounds 4.5 up to 5 there). Stage B's cells that scale with the meter are the fix.
> - **Tall Bitrate dials show older peaks flat-topped** after the rate drops: the adaptive ceiling halves every
>   ~11 s (0.985 a sample at the default Breathing, ~4 samples a second), and a 120-dp dial spans 28–37 s. By
>   design (the same happened within 64 samples); revisit if it reads wrong on stage B's looks.
> - **Meter labels at the standard height:** Settings ▸ Meters ▸ Meter labels shows nothing while the tray is
>   Standard and the bridge is closed (labels need an own row — Large and up); the menu does not say so (the key's
>   translator comment does). A grayed hint, as for the drag, would cost one i18n key.
> - **Render tool, tall heights:** the Silver VU's "VU" legends can differ by a few anti-aliased pixels
>   between runs (GDI+ text — seen once in four runs at 120 dp, 150 dpi). Compare tall renders from one run,
>   or mask the legends; the standard-height renders never draw them (always byte-identical).
>
> **Stage B (the Studio LED / Backlit LCD / VFD looks — committed 2026-09-27, owner-checked; see HANDOVER) leaves:**
> - **mac has none of the three looks** (its `MeterStyle` in `mac/src/app/MeterModel.h` stops at Scope; its parser
>   falls back on the `led_studio` / `lcd_backlit` / `vfd` tokens as it does on `vu` / `vu_silver`) — for the mac
>   team; its settings live in its own database, so nothing crosses over today.
> - ~~The buffer tank keeps its fixed 3-px dot grid~~ — the owner chose an opt-in: Settings ▸ Meters ▸ "Data-flow dots
>   grow with the meter" (2026-09-27, with stage C). Open: whether the tank should also take the skin's frame then.
>
> **Stage C (skins as materials — the new looks' frames, the strip; built 2026-09-27) leaves:**
> - **mac draws no material** (it compiles `SkinMaterial` and ignores it — Flat, its current look); the mac team's call.
> - **Stage C3 — owner-drawn transport controls** (buttons, sliders, status text), so the strip's material shows across
>   the whole strip, not only its top and bottom bands and round the meters. Large. **On the backlog — the owner's
>   call, 2026-09-27** (after checking stage C: "put C3 on backlog").
> - **The tank's own frame** when its dots grow (so it matches the framed new looks beside it) — not asked for yet.
> - **The dock gutters** (PSEdge) have no material yet; the title bar and panels neither ("the skinned chrome").
> - **The Dark and Light strip materials are subtle by design** (brushed at a few levels, a lit / shaded edge) — stronger
>   if the owner asks.
> - **The Meters dialog's tank preview** (76 dp) sizes its growing dots for its own height, beside 86-dp meter previews —
>   so its pitch is a step off theirs (6 vs 7 px at 100 %). Each preview shows its meter at its own size.
> - **A Frames flare / Signal trouble fade re-shades their cells every frame** while the colour moves (a new colour
>   is a new sprite; the cache holds 48, least recently drawn out first). Cheap at the sizes measured (the bench's
>   Frames Studio LED is 0.17 ms at 120 dp), but unmeasured mid-fade at 500 %.
> - **The ja / zh-Hant look names are machine drafts** (スタジオ LED, バックライト LCD, 蛍光表示管 (VFD); 錄音室 LED,
>   背光 LCD, 真空螢光顯示器 (VFD)).

Design notes, research and the phased proposal: **[`docs/PHOTOREAL.md`](docs/PHOTOREAL.md)**. Phase 0
(`RabbitEarsRender`, a headless PNG renderer for the meters and the skinned strip) is built and verified.
**Phase 1 — the six existing visual defects the renders exposed — is FIXED in the working tree
(uncommitted), awaiting the owner's eye** (VU red zone near-white; VU needle shadow reads as a second
needle; tank readout covers half the tank; Light-skin unlit LEDs near-black; Light-skin underglow
invisible; Tube/Scope glow not clipped). What changed, what was measured byte-identical, and four taste
calls it leaves open: PHOTOREAL.md "Phase 1". **The VU instruments** (the owner's two reference photos:
the Backlit "VU needle" + a new "Silver VU") are built too — owner: *"look amazing"*. **Phases 2–4 wait
on six owner decisions** listed at the bottom of PHOTOREAL.md — the biggest being whether the 26-px
meters may get bigger (the new dials' numerals need ~50 px).

Follow-ups the VU work left, none urgent:
- **`common/ui/VuLamp` is dead in the app** — only `vuLampIsUnset` is still called; the mask/colour code
  and its `--selftest` block remain. It lives in `common/` (mac compiles it), so remove it with the mac
  team rather than unilaterally.
- **No selftest covers `Win32/ui/VuDial`'s scale tables** — a GUI translation unit the CLI does not
  link. Split the pure tables + `vuDialPositionOfDb` into a small TU the CLI links if they grow.
- **Signal meter, 144+ dpi:** the tallest bar's top cell pokes 2 px into the chrome gutter (pre-existing;
  hidden when glass is on) — `paintSignal` walks down from `B` in whole cell pitches.

---

## 📼 A scheduled recording whose stream dies mid-airing stays `Recording` until its stop time · flagged by the macOS team, 2026-11-16

Found on device during the mac 0.2.22 checklist and fixed on mac in 0.2.23 (PR "mac 0.2.23 — on-device
fixes"). **Windows very likely has the same gap; not reproduced there.** `VlcPlayer::doRecordStart` creates
`rec_` and plays it, but attaches **no** event manager to it (`Win32/ui/VlcPlayer.cpp`, the
`libvlc_media_player_new_from_media(m)` call), so the only failure the scheduler ever sees is
`ScheduledStart::RecorderFailed`, which is a refusal *at start*. A stream that answers 404 after the recorder
opened, or a provider that drops the connection an hour in, leaves the row reading **Recording** until the
stop time and then lands it as **Done**, with an empty or truncated file. Until then the recorder is still
counted as busy, so the next scheduled airing on that line can be blocked, and so can a VOD sync, which
refuses while a recording is running.

**What mac did (a model, not a prescription):** mac has no libVLC events at all, so it polls
`libvlc_media_player_get_state(recorder)` on the 30 s scheduler tick. `Ended`/`Error` → stop the recorder,
delete the file only if it is 0 bytes (otherwise keep the partial), mark the row **Failed** through the
status writer, and show `StatusScheduledRecordingFailed` ("Scheduled recording of {0} failed — the stream
stopped before the programme ended.", a new shared id with en/ja/zh-Hant). On Windows, attaching
`libvlc_MediaPlayerEndReached` + `libvlc_MediaPlayerEncounteredError` to `rec_`'s event manager and posting
to the UI thread would be the native shape; the string is already in the catalog.

Related, same PR: mac's **Cancel Selected** now stops a scheduled recording that is *in progress* (it used
to return silently; Win32's `cb.cancel` already did this, so nothing to do on Windows there).

---

## ✅ FIXED ON WINDOWS (UNRELEASED) — `updateScheduleStatus` is unverifiable, and a VOD sync can turn a recording into a silent `Missed` · flagged by the macOS team, 2026-08-09

> ### What Windows did (2026-09-23), and the 🍎 follow-up it leaves for the macOS team
>
> **Shared (`common/`) — mac inherits on the next merge, source-compatible:**
> - `Database::updateScheduleStatus` now returns **`bool`**: true only when the UPDATE completed
>   **and** matched a row. Every mac caller uses it as a bare statement (`MainWindowController.mm`
>   1885/1897/1901/1931/1934, `RecordingsWindowController.mm` 313), so ignoring the result compiles
>   unchanged. No `[[nodiscard]]`, deliberately, so it cannot trip a `-Werror` build.
> - New **`beginScheduledStart(persistRecording, startRecorder)`** in `core/RecordingScheduler`,
>   returning `ScheduledStart::{Started, NotPersisted, RecorderFailed}`. It **persists `Recording`
>   FIRST and starts the recorder only if that write landed.**
>
> ⚠️ **This deliberately differs from the fix proposed below** ("start, and if the write is lost, stop
> the recorder"). `VlcPlayer::startRecording` only *enqueues* — it fails synchronously only when
> there is no libVLC instance (`Win32/ui/VlcPlayer.cpp:729`) — so start-then-stop would open a
> provider connection (against a `max_connections: 1` line) and leave a near-empty file on disk for
> every lost write. Reordering reaches the same end state — row still Pending, no ownership committed,
> clean retry on the next tick — without ever starting a recorder that is thrown away.
>
> **Beyond the proposal — the same pattern at the OTHER call sites** (the audit):
> - **Startup reconcile no longer latches after one attempt** (Win32). A reset lost to contention used
>   to leave the stale `Recording` row in place until its stop time — and since any `Recording` row
>   means "recorder busy", it silently blocked **every** schedule for that long, after which `plan.stop`
>   closed it out as a false `Done`. The stale ids are now captured once and retried each tick until
>   the reset lands (`AppState::staleRecordingIds`) — an id is kept even when one listing misses its row,
>   since a failed read looks like "gone". Only those ids are ever reset, so a retry can never demote
>   the row this session is genuinely recording.
> - **Terminal statuses are write-behind.** The pure core is shared — `PendingStatusWrite`,
>   `overlayPendingWrites`, `flushPendingWrites` in `core/RecordingScheduler` — and Win32 keeps the queue
>   (`AppState::unsyncedScheduleStatus`): a lost Done/Missed/Failed/Cancelled/Skipped is replayed at the
>   top of every tick, **overlaid on the listed rows until it lands**, and flushed once more at
>   `WM_DESTROY` (best-effort — the exit watchdog can pre-empt it). Without it: a lost view-switch `Done`
>   orphans the row at `Recording` (blocking other schedules until its stop time), and a lost manager
>   **cancel** leaves the row `Pending`, so the airing the user just cancelled is recorded anyway.
> - ⚠️ **Each remembered decision is pinned to the row's IDENTITY** (start/stop/created/stream URL), not
>   its id. `scheduled_recordings.id` is a plain `INTEGER PRIMARY KEY` — no `AUTOINCREMENT` — so SQLite
>   hands a deleted top id to the next insert. The first draft keyed decisions by id and would have
>   stamped a stale `Cancelled` onto an unrelated NEW schedule; **adversarial review caught it from all
>   four of its lenses independently.** No statement ever updates those four columns in place
>   (`updateScheduleStatus` touches only `status` and `file_path`), which is what makes them a stable
>   identity — a future feature that edits one of them must flush or re-pin first. Identity is pinned
>   from the caller's own listed row, never from a read-back after the loss (a failed read looks like
>   "row gone" and would silently drop the decision).
> - `deleteSchedule`, `deleteRule` and `clearPendingForRule` → **`bool`** as well (shared,
>   source-compatible — mac calls all three as bare statements). A lost delete of a one-off Pending or
>   Recording row falls back to an inert `Cancelled` (queued, not re-attempted — see latency below);
>   otherwise the row would record (Pending) or block every schedule (Recording). **`deleteRule` is now
>   ONE transaction** (it was two autocommit DELETEs that could split either way: a lost drop plus a
>   landed rule delete orphaned rows that record and arm wakes; the reverse unqueued the rule's airings).
>   False now means neither table changed. ⚠ It opens its own `BEGIN IMMEDIATE`, so mac must not call it
>   inside a transaction (no current caller does).
> - **Rule edit and rule delete respect un-landed decisions.** Both remove rows by RAW status
>   (Pending), so they would delete an airing whose Skip/Cancel had not landed — and a re-expansion (this
>   rule's, after an edit; another matching rule's, after a delete) would re-create the very airing the
>   user skipped. Both now flush first. The edit then spares any raw-Pending row with such a decision (it
>   stays as a slot claim until the next flush turns it into a real tombstone). The delete **refuses**
>   instead, logging `recording rule delete DEFERRED`: the rule stays listed and the delete can simply be
>   retried, which also avoids losing an un-landed `Missed` that `deleteRule` would otherwise delete.
> - **Pre-existing, fixed alongside — deleting a series-rule airing could bring it back.** A row whose
>   series rule **still exists** is now never hard-deleted while its own window (programme stop + trail,
>   **as the guide stood when it was queued**) has not ended — `expandRules` re-creates any programme that
>   has not ended and is not claimed by a row:
>   - a **live** row (Pending or Recording, window not yet ended) becomes a `Cancelled` tombstone.
>     Before, deleting one *mid-recording* hard-deleted it, the next expansion re-created it with a start
>     in the past, and the recorder **restarted the programme the user had just deleted**;
>   - an **already-decided** row — a tombstone (Cancelled / Skipped / Failed, or Done after a view-switch
>     stop), or a row whose decision is still queued in the write-behind — is kept (not relabelled), with
>     a new status line, `StatusAiringKeptRule`, saying it can't be removed until its scheduled recording
>     time is over. Nothing removes it automatically; after that time, Delete removes it. Before, a
>     *second* Delete removed it and re-opened the same hole. (The mac Recordings window already had this
>     guard; its comment says Win32 "guards the same case" — that is now true.)
>   A row whose rule has been **deleted** (`deleteRule` keeps a rule's history with a dangling
>   `rule_id`), and a one-off, delete as they always did. A row the Delete's own listing **misses** (a
>   failed read, or already gone) is left as is and logged `schedule DELETE SKIPPED`, never deleted blind.
>   **Residual gaps, pre-existing and shared with mac:** another enabled rule that matches the same airing
>   can still re-queue it; a later guide refresh or a second enabled feed that moves the programme's stop
>   past the row's window lets the rule re-queue the remainder; and deleting a finished row that has an
>   episode key releases its claim on that *episode*, so a later repeat inside the 14-day horizon may
>   queue.
> - 🌐 **One new shared i18n key, `StatusAiringKeptRule`** (en / ja / zh-Hant, plus a zh-HK override
>   using 劇集), appended so no existing `StringId` value moved; `gen_i18n --check` passes. It names no
>   status and promises no automatic removal. Win32 uses it; mac is free to (its own sheet text opens
>   "It's cancelled", which is wrong for a Skipped or Done row). CJK is a machine draft, like the rest of
>   the catalog.
> - **Wake task:** `syncWakeFromSchedules` reads through the overlay, so **within the session** —
>   including the task registered at exit, which runs before the exit flush — an un-landed cancel does
>   not arm a wake. That protection is in memory only: after a relaunch that followed a pre-empted exit
>   flush, the DB alone decides and still says Pending.
> - **Latency:** SQLite has one writer lock, so once a write is lost the rest would each wait out
>   `busy_timeout` too. A flush, the reconcile retry and a rule edit's per-row clear stop writing after
>   their first loss; the reconcile retry and a rule delete also skip their write when the leading flush
>   just lost (both retryable: the reset next tick, the delete by the user, who still sees the rule
>   listed); a lost schedule delete queues its fallback instead of a second attempt. **A rule edit's clear
>   is deliberately always attempted once** — a lost clear is invisible (the manager shows the new
>   values) and nothing retries it, so the old predictions would silently record. A single action can
>   therefore still cost more than one wait — e.g. an edit's unchecked `updateRule` plus its clear.
>
> ⚠️ **The audit covered the scheduler's own status and delete writes, plus `addRule` (now checked:
> a lost add is logged and nothing is expanded). Two unchecked rule writers remain** — `updateRule` and
> `setRuleEnabled` (both `void`) — whose loss is visible (the rules manager still shows the old values)
> rather than a silent wrong recording decision; left as they are.
>
> **Verified:** both theme flags clean at /W4; `--selftest` ALL PASS with two new blocks (28
> assertions). *"Schedule status writes that can be LOST"* drives **real contention** — a second
> connection holding `BEGIN IMMEDIATE` — through the **real** `beginScheduledStart` and asserts the call
> genuinely waited out `busy_timeout` (~5.4 s measured) before reporting the loss, so it cannot pass on
> some unrelated instant failure. *"Lost-status write-behind vs rowid reuse"* reproduces SQLite's rowid
> reuse for real and proves the new row is still **started by the planner**, and that a flush stops
> writing after its first loss. **Cost:** the deliberate wait takes the whole selftest from ~0.5 s to
> ~6 s.
> **NOT verified:** only `updateScheduleStatus` through `beginScheduledStart` is tested under real
> contention. The lost (`false`) paths of `deleteRule`, `deleteSchedule` and `clearPendingForRule` would
> each need a further ~5 s contended wait and are not tested. Nor is any of the Win32 glue, all of it in
> GUI translation units the CLI does not link (`MainWindowCommands.cpp`, `MainWindow.cpp`): the
> `onSchedulerTick` outcome switch and reconcile retry, the view-switch `Done` in `applyViewMode`, the
> overlay read in `syncWakeFromSchedules`, the `WM_DESTROY` exit flush, the rules manager's edit
> sparing, delete deferral and `addRule` check, and the schedule manager's tombstone/keep/delete
> decision and lost-delete fallback. Reviewed, not tested.
>
> **Known limitations, left as follow-ups** (each needs a >5 s write lock to occur at all):
> - a rule delete that is `DEFERRED` or `LOST`, a lost `addRule`, and a lost rule-edit clear give the
>   user **no on-screen message** — the rule is simply still listed (or absent, or keeps its old
>   airings), and only the log says why. Fixing it means `bool` returns on the rules-manager callbacks
>   and new i18n strings;
> - the **schedule manager's list reads the raw DB**, so after a lost Cancel/Skip, or a lost Delete that
>   queued a Cancelled fallback, the row still shows its old status until the queued write lands. The
>   queued decision drives the planner and the wake task, not the list. (Deliberate: the list shows what
>   is actually on disk, which is what a restart would act on.) Only series-rule rows get a status line
>   at all (Skipped / Cancelled / kept) — and that line reports the action even when its write was lost.
>   A lost Delete of a finished or already-decided row queues nothing and is not retried: the row stays
>   listed until Delete is pressed again, and only the log says why.
>
> A real lost write needs a real recording under real contention; see HANDOVER for the owner's checks.
>
> **Still open, pre-existing, NOT addressed here:** `ScheduledStart::Started` means only that the start
> was *queued* — `VlcPlayer::startRecording` enqueues, and a libVLC failure inside the worker's
> `doRecordStart` (`media_new`/`player_new`/`play`) is only logged. The row then reads `Recording` with
> nothing recording until its stop time, blocking other schedules, and ends as a false `Done`. The fix
> wants a completion signal from the worker (or an `isRecording()` check on the next tick).
>
> 🍎 **For the macOS team — three places with the same shape, not edited here (cannot compile mac):**
> 1. **The start site, `MainWindowController.mm:1928-1935`** has the exact bug: it starts the
>    recorder, sets `_activeScheduleId`, then writes `Recording`. Swap in `beginScheduledStart` and
>    commit `_activeScheduleId` only on `Started` (Win32's switch in `onSchedulerTick` is the template).
> 2. **The reconcile, `MainWindowController.mm:1880-1889`** latches `_schedulerReconciled = YES` before
>    it knows a single reset landed — the same failure as above: every schedule blocked until that
>    row's stop time, then a false `Done`.
> 3. **Terminal writes** (1897/1901/1934, the Recordings window's cancel at
>    `RecordingsWindowController.mm:313`, and its `deleteSchedule` at :327) ignore the result. The
>    write-behind's core is already shared (`overlayPendingWrites`/`flushPendingWrites`), so adopting
>    it is only the queue + the call sites. **If you do, key it by `pendingWriteFor(row, …)`, never by
>    the bare id** — see the rowid-reuse note above.
> 4. **`deleteRule` is now one `BEGIN IMMEDIATE` transaction** — you inherit that on merge. Your caller
>    (`RecordingsWindowController.mm:353`) is not inside a transaction, so nothing changes for it; just
>    never call it from inside one. (The Recording-rule-row tombstone fix above does not apply to mac:
>    your Recordings window already refuses to act on a Recording row.)

Found while porting the VOD sync to mac. **This is a Windows bug too** — the mechanism is entirely
in `common/`, and Windows is *more* exposed because it ships wake-to-record, so its scheduled
recordings fire unattended.

**The chain, no bug required in either component:**

1. `Database::updateScheduleStatus` returns **`void`** (`common/db/Database.h:191`,
   impl `common/db/Database.cpp:1550`). The step result is discarded and is not even *available*
   to a caller — matching the warning already written at `Database.cpp:415-420` that a contended
   write here is a **silently lost write**, not an error the user ever sees.
2. `planScheduler` decides "is the recorder busy" from the **DB row status**, never from the
   recorder object: `for (const auto& s : schedules) if (s.status == ScheduleStatus::Recording)
   recorderBusy = true;` (`common/core/RecordingScheduler.cpp:14-15`).
3. So if the `Recording` write is lost while the VOD worker holds its write transaction, the row
   stays **Pending** while the recorder is genuinely recording.
4. Next tick, `recorderBusy == false` → `plan.start` re-emits the **same id** → `startRecording`,
   whose first act is a **blocking stop** that finalises (truncates) the file in progress.
5. The window ends with the row still Pending → `plan.miss` → **`Missed`**.

Net: two truncated files, the DB says `Missed`, nothing logged, and `_activeScheduleId` (Win32:
`st->activeScheduleId`) disagrees with the row, so the `plan.stop` branch never cleanly stops the
recorder either.

> *Windows note on the account above (the mac team's text is kept as written):* two points are
> narrower on Win32. **(2)** `planScheduler` also takes `manualRecordingActive`, which Win32 derives
> from the recorder (`isRecording() && activeScheduleId == 0`); the "never from the recorder" claim
> holds for recordings a **schedule** owns, which is the case that matters here. **The net** depends on
> how many retries lose: one lost write followed by one that lands leaves one truncated fragment plus a
> near-complete file and ends `Done`; the row ends `Missed` only if every retry loses until the window
> closes, leaving one fragment per lost tick while the last recorder runs on past the window. On Win32
> each re-start also logged `scheduled recording started`, so the log was not silent — only the lost
> write itself was.

**The fix we think belongs in shared code (not taken by us — it changes a shared signature):**
make `updateScheduleStatus` return `bool`, and at the scheduler start site only commit
`activeScheduleId` when the `Recording` write actually landed; if it did not, stop the recorder and
leave the row Pending so the next tick retries cleanly. That removes the whole class rather than
one instance of it. Say the word and the mac team will do it — we left it alone because a shared
signature change is yours to sequence.

**⚠ And a warning about the obvious workaround, which we tried and reverted.** mac first mitigated
this by standing the scheduler down while a sync ran (`if (vodSyncRunning()) continue;`). **Do not
do that.** The deferral has no bound: a slow or multi-target sync can push a due recording past its
whole window, and `plan.miss` then marks it `Missed` — silently losing the recording the guard was
protecting. Our adversarial review caught it, and separately *measured* the contention it was
guarding against at **~0.2 s, not 5 s**, with no write discarded at realistic catalogue size. mac
now does what Win32 already does — `cancelVodSync()` and proceed, because a due recording outranks
a catalogue refresh (`Win32/HANDOVER.md:573`). Windows needs no change for that part.

Any pushback → ping the macOS team.

## 🍎 Shared-core changes in v0.2.16 · **for the macOS team**, 2026-07-28

Windows shipped **v0.2.16** (Xtream VOD movies, player seek, scrub bar). Everything below the UI
landed in `common/`, so mac inherits it on the next merge. **The full change-by-change audit — every
claim checked against actual `mac/` call sites — is [`docs/XTREAM_VOD.md`](docs/XTREAM_VOD.md) §2.**

**mac needs no source change to build or run.** Two items are not cosmetic, though:

1. 🔴 **A schema-v8 migration bug that could silently empty a mac library — fixed AFTER the v0.2.16
   tag, so pick up that commit.** The five v8 `ALTER TABLE channels` statements shared one
   `hasColumn("channels","kind")` guard, and the `user_version` probe asked the same single
   question. A partial failure (a disk filling mid-sequence; `exec()` reports nothing) left `kind`
   present, so later opens skipped the other four forever while `user_version` still latched to 8 —
   and because `kChannelCols` names all twenty columns, every channel query then fails to prepare
   and `runChannelQuery` returns empty. Library gone, silently, with no retry. Now individually
   guarded, with all five columns checked.
2. ⚠️ **`Tx::commit()` changed semantics for every transaction**, mac included: a failed COMMIT now
   ROLLS BACK instead of leaving the transaction open. Safe on mac *only because* mac has one
   `Database` and marshals both background writers to the main queue — **revisit if mac ever adds a
   second connection or writes off the main queue.** `bulkInsertChannels`/`bulkInsertProgrammes` now
   return 0 rather than a positive count when their commit fails.

Everything else is behaviour-preserving on mac because mac cannot produce a `kind != 0` row
(`M3uParser` is byte-identical between the tags and never sets `kind`; mac has no `XtreamClient`
caller). The latent divergence to remember: `listGroups()` is now LIVE-only, so **if mac adopts the
VOD sync, movie categories silently vanish from the nav filter and the Categories checklist** unless
mac also builds a Movies root on `listVodGroups()`/`moviesByGroup()`/`allMovies()`.

## 🌍 Shared-core addition: Xtream group-title→country fallback · flagged by the macOS team, 2026-07-16

`common/db/Database.cpp` (PR #41): `listCountries()` / `channelsByCountry()` now derive a channel's
country from an **Xtream-style group-title prefix** (`US| NEWS`, `[UK] SPORTS`, `FR - CINEMA`) when the
tvg-id carries no `".cc"` suffix — so **your Countries nav-tree gains entries for Xtream playlists** that
previously showed none. The tvg-id stays authoritative; the fallback needs an explicit delimiter (a bare
space never counts: "IT MOVIES" ≠ Italy) and deny-lists HD/SD/TV/EN/XX. 3-letter tokens ("USA|") are
deliberately rejected — say the word if you want a small alias map and we'll extend the shared rule.
The rule runs as a registered SQLite scalar (`effective_country(tvg_id, group_title)`, deterministic,
registered in `Database::open`) so `channelsByCountry` filters **server-side** — the adversarial review
benchmarked a C++-side materialize-all filter at ~30 ms/call at 14k channels on a per-keystroke mac path;
the scalar restores the sub-millisecond shape, and the list and the filter share one rule so they can't
drift. Deny-list: HD/SD/TV/EN/XX + **EX** ("EX-YU|" Balkan groups) + **ON** ("ON-DEMAND"). **Known-wrong,
kept deliberately:** "AR|" on pan-Arabic groups files under Argentina in your nav tree (`countryLabel`
renders the localized name) — 'ar' is genuinely Argentina on Latino panels, so neither denying nor keeping
is right for both; an ISO-whitelist or playlist-majority disambiguation would be follow-ups. No schema
change. Twin selftests extended (the CLI "By country" block). Any pushback → ping the macOS team.

---

## 🎬 Shared-core fix landed: padding-proof series-rule dedup + **SCHEMA v7** · flagged by the macOS team, 2026-07-16

`common/` (PR #40) fixes a **Windows bug too**: editing a rule's lead mid-recording (your edit flow:
`updateRule` + `clearPendingForRule` + re-expand, `MainWindowCommands.cpp:~1174`) used to spawn a
duplicate Pending row for the in-progress airing — the slot key is the PADDED start, which the edit
moved — that could never start (single recorder busy) and rotted into a **phantom Missed**; a
**Cancelled** future airing's tombstone was resurrected by the same edit; and two rules with
different padding defeated the "two rules → one recording" collapse.

**⚠ This adds a schema migration — v6 → v7:** `scheduled_recordings.prog_start_utc` (the programme's
UNPADDED start, set by `expandRules`; 0 for manual/pre-v7 rows). Rule rows now dedup on
`(channel, prog_start_utc)` — exact and immune to padding edits. An adversarial review showed why a
heuristic can't do it: a rule row's padded window also *contains* adjacent/nested airings whenever
trail ≥ the next airing's duration, so window containment silently swallowed every second
back-to-back bulletin. Pre-v7 rows fall back to title-scoped containment for the transition (they
age out of the 14-day horizon); manual rows keep slot-only dedup, unchanged. The migrate() gate is
bumped (`v>=7`), the v6→v7 path is empirically verified (hand-built v6 DB → open → v7, rows intact),
and regression tests are in `RabbitEarsCli --selftest` (the "Padding-proof dedup (v7)" block). The
mac rule editor now clamps lead/trail to 0..240 min matching your `readMinutes`. Windows needs no
source change — `addSchedule`/`readSchedule` carry the column via the shared DAO. Any pushback →
ping the macOS team.

---

## 🌐 i18n — native CJK translation review (shared `common/i18n`) · flagged by the macOS team, 2026-07-15

The macOS team ran an AI-assisted, adversarially-verified quality pass over the machine-draft
**JA / zh-Hant / zh-HK** catalog and opened a PR (branch **`i18n-cjk-quality-fixes`**) applying
**36 verified consistency fixes** — *no* mistranslations and *no* placeholder breaks (all terminology,
native-punctuation, or regional word-choice polish). Nothing structural: **no ids added or removed**,
placeholder parity preserved, `core-selftest` green on both platforms. Most fixes touch `Mac*`-prefixed
ids (mac-only display), **but 14 changed ids are Windows-facing** (referenced in `Win32/` source), so they
change what Windows 日本語 / 繁體中文 / 香港 users see — **please eyeball the Windows rendering:**

- **JA "wake" strings — a *Windows* feature (mac can't wake):** `MenuRunWakeTaskNow`,
  `StatusWakeTaskStarted`, `StatusWakeTaskFailed` — unified 復帰 → **スリープ解除** to match the rest of the
  wake-to-record UI (`MenuWakeToRecord`, `StatusWakeToRecordOff`). Worth a native glance since these are
  primarily Windows-facing.
- **JA shared:** `StatusAiringCancelledRule` (シリーズのルール→シリーズルール); `DialogDeletePlaylistBody`
  (half-width `?` → full-width `？`); `AboutLibVlcCredit` (VLC 貢献者 → VLC の貢献者);
  `ExportFavouritesNoneBody`, `ImportFavouritesSkippedLine` (half-width → full-width `（）`).
- **zh-Hant shared:** `RuleColMatch` (相符 → 比對方式); `EpgRulesQueuedDetail` (個新的播出 → 個新的播出項目);
  `TooltipMeterFrames` (掉幀 → 掉影格, the Taiwan form, matching 影格率 in the same string);
  `TermsBodyText` (clause-5 parens → full-width `（）`, body text otherwise unchanged).
- **zh-HK new overrides on shared ids** (these now differ from zh-Hant on Windows too): `RecordSeriesTitle`,
  `RecordSeriesAlreadyHeading`, `StatusAiringCancelledRule` — 影集 → **劇集** (HK reads 影集 as "photo album").

Full per-string rationale + verifier verdicts are in the PR. Any pushback → ping the macOS team and they'll
adjust the JSON (the shared catalog is edited via `common/i18n/*.json` + `tools/i18n/gen_i18n.py`, never the
generated `Strings.cpp`). A separate small macOS PR (`prune-dead-catalog-ids`) removes 6 dead ids
(`LangRestart*` + 2 unused mac ids) — independent, also Windows-safe.

---

## 🎨 Theme engine — ✅ SHIPPED in v0.2.0 (this section is kept as the design record)

All four skins (Dark / Light / Cyberpunk / Steampunk) and the complete authored GPU-effect set
(strip underglow · gutter neon · button glow · Steampunk heat-haze) shipped in **v0.2.0**, theme-ON
by default. **Optional follow-ups still open:** per-skin glow/heat-haze *tuning* (`SkinGpu` in
`common/ui/Skin.cpp` + the wobble/plume magnitudes in `underglow.hlsl`); Steampunk palette/serif
polish; extend `SkinGpu` to the GDI+ button glow (still a hardcoded strength); refresh the
About/Splash *logo* art to match the clockwork icon; or reskin a further surface (nav / grid /
dialogs — Appendix A of `docs/THEME_ENGINE.md`). The design/architecture below is the record.

**Goal (owner-directed):** a **full-app reskin** with **runtime-selectable skins**
(Dark / Steampunk / Cyberpunk — mockups exist) powered by **Direct3D 11 + HLSL shaders** for
animated GPU effects. Write a **`Win32/docs/THEME_ENGINE.md`** design doc first, and **flag the
shared skin-model boundary to the macOS team** before any engine code lands (they move fast on
`mac/`). → **Design doc written: [`docs/THEME_ENGINE.md`](docs/THEME_ENGINE.md).**

**Architecture:**
- **One shared GPU device — Direct2D-on-D3D11 interop.** D2D 1.1 runs on a D3D11 device, so you get
  crisp GPU 2D (geometry, text, gradients, `ID2D1Effect` blur/glow/shadow) *and* can drop to **HLSL
  pixel shaders** for the "living" bits (flowing neon, heat-haze, reactive glows). The channel grid
  is *already* Direct2D (`Win32/ui/ChannelGridControl.cpp`, `Win32/ui/D2DSupport.h`), so it folds
  into the same device rather than fighting it. Do **not** rewrite everything in raw D3D.
- **Skin = shared model + per-platform renderer** (mirrors the meter model↔renderer seam): the skin
  **model** (theme id, asset/param/animation refs, layout) lives in **`common/`** (shared); the
  **renderer** is platform-specific — **`Win32/`** in D3D11/D2D+HLSL, **`mac/`** in Metal/Core
  Graphics later. Keeps the shared core unforked.
- **Runtime-selectable + persisted** (Settings → Theme), switchable live.

**Phased build** (each phase owner-verified — GUI rendering can't be checked in the dev sandbox):
1. **Foundation spike** — stand up the D3D11+D2D interop device + swapchain on ONE surface (the
   command/transport bar), render the *current* look at parity + prove ONE HLSL effect. De-risks the
   whole engine before committing to reskin everything. Behind a build flag.
2. **Skin abstraction** — grow `Win32/ui/Theme.h` from a flat palette into a `Skin` system (palette
   + assets + shaders + per-widget draw) + a skin registry + the runtime switch + Settings UI; define
   the skin *model* in `common/`.
3. **Reskin surfaces incrementally** — transport + meters first (the mockups), then command-bar
   chrome, then nav + grid, then dialogs.
4. **Author the sets** — Steampunk + Cyberpunk art + shaders. macOS renderer mirrors in Metal.

**Risks / coordination:**
- **D3D11 is Windows-only** and the macOS port is active → keep the skin *model* shared, the
  *renderer* per-platform; flag the boundary to the mac team early (Metal is their side).
- **libVLC owns the video surface** (its own D3D11 vout in a child HWND) → skin *around* video;
  shader-over-video needs care and probably isn't worth it early.
- **Real-time swapchain hygiene** — flip-model present, animate only when visible (don't peg GPU/CPU
  when idle), DPI/resize/occlusion handling.
- **Not a point release** — realistically a 0.2.x epic across several versions.

---

## 🖥️ Native ARM64 build (Windows-on-ARM) — ✅ SHIPPED in v0.2.5

**Owner-directed (backlogged 2026-07-08); implemented 2026-07-09.** The app now has a **native ARM64
build** with **auto-update** — see `Win32/HANDOVER.md` "Immediate next steps → 0.2.5" for the full
wiring. Perf-verified: native cold-start **~4×** the emulated x64 and playback **~4.4×** lighter CPU.

**Delivery — Option B (per-arch installers), chosen over the earlier launcher sketch.** The original
idea was one x64 launcher that detects arch (`IsWow64Process2` → `IMAGE_FILE_MACHINE_ARM64`) and runs
the native set — one download, but a **doubled** installer (both libVLC plugin trees) + a new component
+ relaunch wiring. Owner chose **B**: two lean per-arch installers + **two appcast feeds** (x64 keeps
`appcast.xml`, arm64 reads `appcast-arm64.xml`; the build selects its feed via `_M_ARM64` in
`Updater.cpp`). Keeps x64 users byte-for-byte unchanged; each arch auto-updates natively.

**Dependency status (all resolved):**
- ✅ **libVLC 3.0.23** — NuGet unpacks `build/arm64` (full DLLs + `plugins/`); `LibVlc.cmake` picks it by
  `CMAKE_CXX_COMPILER_ARCHITECTURE_ID`.
- ✅ **SQLite, miniz** — vendored C source, compile for any target.
- ✅ **WinSparkle** — **0.9.3 vendored for both arches** (`third_party/winsparkle/{lib,bin}/{x64,arm64}`);
  CMake selects the slice by target arch. Auto-update linked into the ARM64 exe (dumpbin-confirmed).
- ✅ **Toolchain / CMake / packaging** — `scripts/build-arm64.cmd` (native `vcvarsarm64`);
  `packaging/installer.iss` arch-parameterized; `scripts/build-installer.cmd [arm64]` builds either;
  `scripts/make-appcast.ps1 -Arch arm64` writes the arm64 feed; two-arch flow in `docs/RELEASING.md`.

**Shipped 2026-07-09** (v0.2.5 @ `fbebcc7`, three installers incl. universal, two live appcasts;
universal + About-arch owner-verified on the ARM device). Only remnant: an ARM64 `plugins.dat`
(low value — native scan ~3 s; no ARM64 `vlc-cache-gen` exists, would need building the tiny tool
against the NuGet's arm64 `libvlccore`).

---

## ⏱️ Slow first startup — ✅ FIXED for x64 installs (0.2.6 batch, install-time `vlc-cache-gen`)

libVLC rescanned all 323 plugins each launch (no writable `plugins.dat` under Program Files); ~10 s
cold. **Fix (0.2.6):** vendored `third_party/vlc-tools/x64/vlc-cache-gen.exe` (3.0.23, byte-identical
`libvlccore` to our NuGet — provenance in the README there), shipped + run by `installer.iss`
post-install **on native-x64 machines only** (`IsX64Native` gate — NEVER under ARM emulation, which
silently writes an EMPTY cache ⇒ libVLC loads 0 plugins ⇒ no playback); `[UninstallDelete]` cleans the
generated `plugins.dat`. This is VLC's own installer approach — install-time generation keeps the
cache's per-plugin path/mtime/size records exact, where a CI-pre-generated file would go stale
(zip-extraction mtime/timezone skew). CI verifier: `.github/workflows/plugins-cache-verify.yml`
(native-x64 runner, fails hard on the empty-cache mode; auto-runs when the vendored tool changes).
Remnants: the ARM64 cache (see the ARM64 section; low value) and the optional plugin-set trim
(risky, low value now). Dev builds still scan (only the installer generates) — the owner dev-runs
the native ARM64 build (~3 s scan), so that's moot.

---

## 📺 TV Guide ↔ channel enhancements — ✅ BOTH DONE

- **Favourite a channel from the guide** — SHIPPED in v0.2.5 (right-click a guide row).
- **"Show in TV Guide" from a channel** — in the 0.2.6 batch: grid right-click →
  `epgGuideShowChannel(tvgId, now)` (normalised-tvg-id row match, filter cleared, row top-aligned,
  time axis re-centred on "now"; builds the guide first when needed).

---

## Deferred epics

- **JSON profiles** (deferred since 0.1.5): per-profile settings + playlist sources, channel cache
  rebuilt per profile; `%LOCALAPPDATA%\RabbitEars\profiles\*.json` + an active-profile pointer; keep
  the ~197 MB channel cache OUT of the JSON.

## macOS

- **Validate the x86_64 (Intel) slice on real Intel hardware** — the shipped `v0.1.7-mac` is a
  universal (arm64 + x86_64) notarized DMG. The **arm64 slice is confirmed on-device (2026-07-04,
  runs + looks good)**; the **x86_64 slice has never run on a physical Intel Mac**. When an Intel
  machine is available: launch the app + run `RabbitEarsPlayProbe` (headless play smoke test) + a
  quick GUI/playback pass. Arranging hardware may take a while — parked, not blocking.
- **Faster update propagation — move the Sparkle feed off `raw.githubusercontent.com`** — the
  `SUFeedURL` (in `mac/packaging/Info.plist.in`) points at the raw appcast, which is served with
  `Cache-Control: max-age=300`, so a published or fixed appcast takes up to ~5 min to reach
  clients (a stale cache re-served the broken feed once during the 0.1.8 rollout). Move the feed to
  **GitHub Pages** (or another low-cache host) and update `SUFeedURL`. Gotcha: already-shipped
  clients keep polling the OLD URL baked into their Info.plist, so keep the raw appcast alive (or
  301-redirect it) — the switch only speeds up builds cut after the change.

## Features

*(Shipped and removed from this list: EPG/XMLTV + scheduled recording Phase 2 (0.2.1); multi-view
Split/PIP (0.2.1); concurrent per-pane recording, MP4, PIP resize, view-mode/PIP persistence,
resume-last-channel, named saved layouts, import/export favourites, Show-in-Guide (0.2.6).)*

- **Recording Phase 3** — ✅ DONE in the 0.2.7 batch: **wake-to-record** (a Windows Scheduled Task
  wakes the PC + launches RabbitEars before a recording; `Win32/platform/WakeScheduler`, sleep also
  suppressed *during* a recording) + **EPG-driven series rules** (schema v5 `recording_rules`, the
  pure `common/core/RecordingRules` expander, "Record series" in the TV Guide, Settings ▸ Recording
  Rules…). Remaining Phase-3-adjacent ideas: **season/episode dedup** (use `Programme::episodeNum` /
  `subTitle` so a repeat airing of an already-recorded episode is skipped — today a rule records
  every airing of a matching title), and richer rule editing (lead/trail padding + `Contains` rules
  are in the model + DB but only `Exact` rules are creatable from the UI).
- **Wake-timer preflight** — ✅ DONE (0.2.8-dev, unreleased): `common/core/PowerPolicy` (pure) +
  `Win32/platform/PowerPolicy` (probe) detect that Windows will not ARM the RTC wake timer for the
  current power source (`GUID_ALLOW_RTC_WAKE` is per-source; `AC=Enable, DC=Disable` is a common
  laptop default ⇒ unplugged = every recording silently missed), warn in the schedules manager +
  the Settings toggle, and add **Settings ▸ Run wake task now** to exercise the `--scheduled-wake`
  path without sleeping. See `Win32/HANDOVER.md` (0.2.8-dev block). Possible follow-ups: a "Fix this"
  button that deep-links Power Options (`control.exe powercfg.cpl` / `powercfg /SETDCVALUEINDEX`
  needs elevation — probably just open the page), and re-querying the verdict after New… in the manager.
- **Verify wake-to-record on real hardware** — the dev box is a **Parallels ARM64 VM** (S0 Modern
  Standby only, hibernate off, host suspends the guest), so a genuine wake-from-sleep test is
  impossible there. On a physical PC: queue a recording, close the app, sleep the machine, confirm
  it wakes and records. Parked (owner: non-critical for now); everything *except* the sleep is
  already exercisable via Settings ▸ Run wake task now.
- **Transcoding on record** — format/quality/size presets (CPU-heavy). Today recording is always a
  lossless stream copy (`ts`/`mkv`/`mp4` mux, no re-encode).
- **Background dead-link checker** — so "Hide unavailable" isn't purely passive: probe channels
  off-thread, write `dead_status`, throttle + cache. Pairs with the existing `setDeadStatus` DAO.
- ✅ **RESOLVED in 0.2.21-dev (committed 2026-09-26) — without a thread.** The first open was 1.4 s on the owner's
  guide; `RabbitEarsCli --guidebench` on a copy of the library showed 1.2 s of it was
  `channelsByPlaylist` listing all 410,596 channels to find the 4,795 with a guide id — the "cheaper
  first win" DID exist, on the channel side. `Database::liveGuideChannels()` (4.3 ms) brought the build to
  225 ms; that is not worth an async open. The refresh's STORE, the other stall, is now on a worker
  (`Win32/ui/EpgStore`). HANDOVER "0.2.21-dev" has the numbers. The history below is kept for context.
- **⛔ TV Guide off-thread — DEFERRED, and the backlog's premise below is WRONG.** Two findings from
  the 0.2.14 investigation, both verified against the code and the live DB:
  1. **The "cheaper first win" described below does not exist.** `programmesInWindow` ALREADY bounds
     by the window — `WHERE playlist_id=? AND start_utc<? AND stop_utc>?` (`common/db/Database.cpp`).
     It does not scan the whole playlist partition. Index variants were benchmarked during the
     design pass and every one REGRESSED (262 → 430 → 1045 ms; an unrelated count 52 → 570 ms).
  2. **There is no evidence the problem exists at all.** The owner's library has **0 rows in
     `epg_programmes`** (442 channels, one playlist, no XMLTV ever fetched), so the diag timer
     `"TV guide first-open: DB+build … ms"` has never once fired. Optimising an unmeasured path —
     by adding a second sqlite connection and an async rewrite of `onEpgGuide`, in the same area
     where a review already caught one regression — is how you buy risk with no return.
  **📏 NOW MEASURED (2026-09-24), on the owner's real guide:** the diag line read
  **`TV guide first-open: DB+build 1221 ms, window 26 ms (2410 channels)`** — 46,776 programmes in the
  −6 h..+72 h window of a 192,595-programme guide. 1.2 s on the UI thread behind the loading box: under
  DWM's ~5 s "Not Responding" ghosting, but a noticeable stall on every first open. Not yet profiled
  (query vs per-row materialisation). Note step 2 of the EPG work adds a search path that must not
  repeat this — search should query on demand, not load the window.
  **To revisit:** set a guide URL (Settings ▸ Set Guide URL…), run Settings ▸ Refresh Guide, open the
  TV Guide once, and read that diag line. Only if the number is genuinely bad is the threading work
  justified — and it must then use its OWN sqlite3 connection (never `st->db`, which is FULLMUTEX
  and shared with the scheduler tick + fetch writes) and post rows back via `WM_APP+8` (the next
  free id: +6/+7 went to the dead-link sweep, +10 is ChannelGridControl).
  *(Original entry, retained for context — note its premise is disproven by (1) above.)*
- **TV Guide first-open: build off the UI thread** (0.2.8-dev added a *loading box* only). The first
  `onEpgGuide` build is synchronous on the UI thread, so the window is frozen behind the "Loading TV
  guide…" box while it runs; if a build exceeds ~5 s, DWM ghosts it as "Not Responding". A diag timer
  now logs `TV guide first-open: DB+build … ms, window … ms` — **check that number before doing this.**
  The cost is dominated by `programmesInWindow` + per-row `wstring` materialization (7 allocs/row), and
  the query over-fetches: it scans the whole `playlist_id` partition, not the 78 h window it then
  filters to (`common/db/Database.cpp` `programmesInWindow`) — so a **cheaper first win is bounding the
  query by `stop_utc > winStart AND start_utc < winEnd`** before threading anything. If still slow,
  move the build to a worker — but it **must use its OWN `sqlite3` connection**, NOT `st->db`: that one
  `SQLITE_OPEN_FULLMUTEX` handle would serialize/interleave a worker read with the scheduler tick's and
  a fetch's write transactions (risking `SQLITE_LOCKED`/`BUSY` or an inconsistent snapshot). Post the
  built rows back via a new `WM_APP_*` message (WM_APP+1..+5 and +10 are taken).
- **Series-rule follow-ups:** ✅ **episode dedup** and the ✅ **rule editor** landed on `main`
  (0.2.9-dev, unreleased). *Episode dedup:* `episodeKey()` combines `Programme::episodeNum` + `subTitle`
  (schema **v6** `scheduled_recordings.episode_key`) so a repeat airing of an already-queued/recorded
  episode is skipped — title-scoped, and the caller filters to recordable channels so dedup never claims an
  episode on an EPG-only channel it can't record. *Rule editor:* Settings ▸ Recording Rules… ▸
  **New…/Edit…** (or double-click a row) opens a dialog for title + **Exact/Contains** + channel (or **any
  channel**) + **lead/trail padding** in minutes; backed by `Database::updateRule` + `clearPendingForRule`.
  **Still open:** a **"skip this airing"** affordance that reads better than the manager's Cancel.
  *(The phantom-**Missed**-after-a-lead-time-edit edge case listed here is ✅ **FIXED in 0.2.12** — `975fb3b`
  + `82fdba8` persist the **unpadded** airing start as `scheduled_recordings.prog_start_utc`, **schema v7**,
  giving dedup a padding-proof identity. That was the "seed dedup from the unpadded programme window"
  option suggested here.)*
- ~~**Group-title country fallback** for Xtream feeds~~ — ✅ **SHIPPED in 0.2.12** (`641e57f`; the
  mac team's shared-core change, plus `76617f0` moving country derivation into a SQLite scalar).
- **🔍 "Glass cover" over the meters** (owner idea, 2026-07-25 — make the LED/tube/scope mini-meters +
  the fluid buffer meter look like dials behind a curved glass pane). **Researched against the real
  rendering code; feasible, ~1 day, low-medium risk.** Findings worth keeping:
  - **⚠️ SCOPE FORK — settle this first.** *Per-meter* glass (each meter gets its own pane) is the easy
    version below. **One continuous pane spanning all five meter child HWNDs** (including the gaps
    between them) is a different, much harder project: the only path is a `WS_EX_LAYERED` +
    `UpdateLayeredWindow` popup over the tray (the repo does this twice already — `Splash.cpp:173`,
    `MainWindowDock.cpp:139-144`), which has no partial-update path and must mirror the parent's
    move/size/z-order/show/minimize/fullscreen/DPI. Defer unless the owner specifically wants seamless.
  - **Approach: a shared mask helper writing into each meter's back-buffer.** New graphics-free
    **`common/ui/GlassMask.{h,cpp}`** (mirrors the `Skin.h` discipline so mac can reuse the math):
    `buildGlassMask(W, H, params, add[], mul[])` precomputes two `uint8_t` W×H LUTs, applied as a
    multiply-add over the finished frame. Geometry must be expressed as **fractions of W/H, never
    `dpx()`**. Plug-in points: `MiniMeter::onPaint` (content ends `MiniMeter.cpp:373`, blit `:374`) and
    `BufferMeter::renderLedBits` (cells end `:460`, blit `:525`).
  - **Free prerequisite win:** `MiniMeter` creates *and destroys* a `CreateCompatibleBitmap` DDB **every
    paint** (`MiniMeter.cpp:345-347`, `:375-377`) — **120 GDI object create/destroy pairs per second**
    across the 4 tray meters at 30 fps. Converting it to the cached 32bpp DIB pattern `BufferMeter`
    already uses (`BufferMeter.cpp:463-487`) is required for mask caching and is a win on its own.
  - **❌ NOT the GPU/theme-engine path.** The SkinStrip technique works *because* every destination DC is
    child-clipped — which is exactly what puts it **behind** the children; glass must be **in front**.
    Also: alpha is destroyed in three places (`D2D1_ALPHA_MODE_IGNORE` `SkinStrip.cpp:155`, shaders
    returning `1.0`, `BitBlt SRCCOPY`), there is one global strip texture that fully rebuilds on any size
    change (five meters at five widths ⇒ ~150 `CreateTexture2D`/sec), and it must still work with
    `RABBITEARS_THEME_ENGINE` **OFF**.
  - **Do the 80% version:** a static **specular streak + edge darkening**, two terms, one 0..1 strength.
    **Skip refraction entirely** — at ~26-30px tall with a 3px LED pitch the displacement is *sub-cell*
    and reads as a rendering bug. Skip the animated highlight (it fights BufferMeter's existing drifting
    specular, and there is no shared frame clock: 16ms parent vs 33ms meters).
  - **Global 0..1 toggle, NOT a per-meter knob** — three hard blockers: the **buffer meter has no
    `MeterConfig` at all** (the Data-flow row deliberately omits combo/swatches/sliders,
    `Dialogs.cpp:1804-1834`), there is **no room for a 5th slider** (`kMtrKnobs = 4` and Spectrum uses all
    four; the band already ends at x≈692 in a `dp(720)` dialog), and — **the important one** — a 6th
    `MeterTuning` field **breaks the mac side**: Win32's parser falls back per field, but
    `mac/src/app/MeterModel.cpp:94` is `if (tok.size() != 5) return fallback;`, **exact arity**.
  - **Perf is a non-issue.** The whole tray is ~13,590 px @96dpi (~0.7% of a single 1080p frame); at 30 fps
    that's ~408k px/s with a precomputed LUT — tens of µs/frame. For scale, `drawTubeGlow` already does
    ~384 antialiased ellipse fills per frame on a busy spectrum meter.
- **🔍 Glass cover — further refinement** (owner: "looks better, still needs more work", 2026-07-26).
  Shipped in 0.2.14 as `common/ui/GlassMask.{h,cpp}` — a beveled-plate model (clear centre, all the
  optics in a rim band: lit top/left fillet, shaded bottom/right), replacing a first attempt whose
  full-face gradients just read as blur. Ideas for the next pass, roughly in value order:
  (a) **a bezel/frame** around the panel — in the Phase Linear reference the glass sits inside a
  dark surround, and that frame does a lot of the work of selling "instrument"; the meters are
  currently flush to the strip; (b) a **thin bright top edge + dark bottom edge** on the panel
  itself (a 1px rim), which reads as thickness far more cheaply than any gradient; (c) revisit the
  bevel WIDTH per meter aspect — the tray meters are ~30px tall and very wide, so a rim sized off
  the short axis is proportionally huge on the long one; consider sizing X and Y independently;
  (d) a faint, very tight corner highlight where two bevels meet. **Do NOT reintroduce**: broad
  soft gradients across the face (that was the blur), refraction (sub-cell at this size), or an
  animated highlight (fights BufferMeter's own drifting specular; no shared frame clock).
  → ✅ **DONE in the 0.2.15 "framed pane" pass** — (a),(b),(d) shipped; (c) was discharged the OTHER
  way, see below. The mask is now three bands measured inward from the edge: band 0 = the theme's own
  1px `FrameRect`, left **bit-identical** at every strength on every skin (`add` is achromatic, so
  brightening it washed a brass/blue border toward neutral — that was the "border got fatter and
  hotter" failure); band 1 = an **opaque** hard-stepped bezel (lit top/left, near-black bottom/right,
  one corner pip) painted by driving `mul→0.10` so `v = v*mul/255 + add` lands on an absolute tone —
  no colour type, no renderer change, still graphics-free; band 2 = the dial carrying **only the
  bezel's cast shadow**, with `add` exactly 0 — nothing brightens content anywhere, which is the
  invariant that forecloses the blur failure for good. Geometry comes from a new `chromePx` the
  renderer passes (`meterChromePx()` = the same `dpx(2)` inset `onPaint` already reserves), so the
  frame costs **zero dial pixels at every DPI and every size**, and the dp(86) Settings preview shows
  the byte-identical edge the dp(30) tray meter will get. Touched footprint went **down** (42.4% →
  38.2% on a 112×30) because a 5-row additive ramp became a 1px line. **(c) was rejected on purpose:**
  a real chamfer is constant width, and axis-derived rims are what made a 112×30 meter read as two
  horizontal bands — the fix was removing axis-derived geometry entirely (Chebyshev ring), not
  splitting X from Y. Trim knob if it reads heavy: `kLipTop` (0.431), then `kShadowDeep` (0.30).
- **🔍 Glass cover — wire the buffer meter** — ✅ **DONE in the 0.2.16 groundwork** (`ffb69dc`), to the
  recipe below. The grid geometry was lifted into `BufferMeter.h` as an inline `bufferGrid()` so
  `--selftest` can finally reach it (the objection below was that it could not): it now pins that with
  glass OFF the grid is **bit-identical** to the pre-glass renderer at every size and DPI, and that
  with glass ON it costs exactly one row and one column (38×10 → 37×9 at 115×30), containment inside
  the bezel band verified across a size/DPI sweep. `drawMetrics` and the `ID_MTR_GLASS` preview
  invalidation were handled as prescribed. **Still needs the owner's eye** — whether four framed
  mini-meters beside a now-framed tank actually resolves the "bezel needs work" reservation is a
  visual question the sandbox cannot answer. Original recipe kept below as the record. `BufferMeter.cpp`
  has no glass code and no border at all, so it is now the only meter still literally flush to the strip —
  four framed mini-meters beside one unframed fluid tank may read as half-done. It was deferred because it
  is the only place real dial would be spent: its LED grid is genuinely edge-to-edge (at 115×30 the layout
  is `gap=1, pitch=3, cellPx=2, cols=38, rows=10, ox=1, oy=0`, so the top LED row starts at row 0 and a
  frame would swallow it whole), `--selftest` cannot reach it (`renderLedBits`/`render` are static in an
  anonymous namespace of a GUI TU), and ⚠️ **its `dpx` arguments are REVERSED** vs MiniMeter's
  (`dpx(dpi, v)` at `BufferMeter.cpp:62` vs `dpx(v, dpi)` at `MiniMeter.cpp:41`). Recipe: cache
  `glassAdd/glassMul/glassBuilt/glassChrome` on `MeterState`; reset on the `ensureDib` size path; build
  with `GlassParams{miniMeterGlass(), dpx(st->dpi, 2)}` in `render()` before `renderLedBits`; apply the
  same byte loop between `renderLedBits` and the `BitBlt` (no `GdiFlush` needed — it writes `st->bits`
  directly). **Inset the LED grid by `glassChromePx(W, H, dpx(st->dpi, 2))` and GATE that inset on
  `miniMeterGlass() > 0.0f`** — glass defaults to 0, and a permanent 38×10 → 37×9 grid for a feature
  nobody enabled is a default-path regression. `drawMetrics` draws after the blit with `tr.top = dpx(1)`,
  which would cross the frame — bump to `dpx(3)`. Also add `InvalidateRect(st->bufPreview, …)` to the
  `ID_MTR_GLASS` handler (`Dialogs.cpp`, which only invalidates `preview[0..3]`), or the buffer preview
  shows stale glass while the slider drags — and the buffer meter kills its timer when the tank drains,
  so it will not self-refresh.
- **📻 VU needle look on macOS** — Win32 0.2.14 added `MeterStyle::Vu` (analog needle gauge with
  true ~300ms symmetric ballistics). `mac/src/app/MeterModel.h` carries its own copy of the
  MeterStyle enum WITHOUT `Vu`; its parser falls back on the unknown `"vu"` token, so a shared DB is
  safe, but a mac user switching a meter Win32 set to VU silently gets LED. Mac-team change: add the
  enumerator + a Core Graphics renderer.
- ~~**🐞 PIP resize letterboxes (black bars left/right)**~~ — ✅ **SHIPPED in 0.2.14** (`a4b93aa`):
  option (a) as predicted — the PIP resize snaps to the video's aspect, which needed a new
  worker-sampled `VlcPlayer::videoSize()` (libVLC calls stay off the UI thread), published as one
  atomic. *(Original: resizing the free-form popup left `BLACK_BRUSH` bars down one side.)*
- ~~**🐞 Leaving PIP view moves the PIP stream into the main pane**~~ — ✅ **SHIPPED in 0.2.14**
  (`a4b93aa`): `applyViewMode` was carrying the active pane's stream into pane 0 — right for Split
  (equal tiles), wrong for PIP (a secondary overlay).
- ~~**PIP: right-click context menu**~~ — ✅ **SHIPPED in 0.2.15** (`e02e140`): the floating PIP gets
  its own menu rather than inheriting the main window's view menu.
- ~~**PIP ⇄ main swap**~~ — ✅ **SHIPPED in 0.2.15** (`e02e140`), from that menu. Allowed *while
  recording*: recording runs on a separate headless player (`VlcPlayer::rec_`) that `doStop()` never
  touches. ⚠️ Still **not exercised** in any owner pass.
- **PIP "always on top of other apps" toggle** — ✅ **SHIPPED in 0.2.14** (`9774418`): Settings ▸ View ▸
  "Keep PIP above other apps", default ON. Off ⇒ PIP is topmost only while RabbitEars is the
  foreground app (re-raised on `WM_ACTIVATEAPP`) — it can never be left plain non-topmost, because
  an owned popup then composites UNDER the main window's libVLC D3D surface. Owner-verified.
  *(Original entry: the PIP popup is `WS_EX_TOPMOST` today — it must be, to composite over libVLC's
  D3D vout; a user toggle to drop it out of topmost when the main window isn't focused. Its resize
  grip + position/size persistence shipped in 0.2.6.)*

## Localization (i18n) follow-ups

The engine shipped in 0.2.8 (English + Japanese; JSON source in `common/i18n/`, generator
`tools/i18n/gen_i18n.py`, `common/i18n/README.md`). **Traditional Chinese (繁體中文, `zh-Hant`) added on
`main`** (machine draft, unreleased) — proved the "add a language" path end-to-end: `zh-Hant.json` +
`languages.json`/`keys.json` entries, `Tr.h` (`systemLang` now maps Chinese-Traditional sublangs,
Simplified falls back to English), the Settings ▸ Language item (`ID_LANG_ZH_HANT=2069`), the
`Microsoft JhengHei UI` CJK font in `themeFontFamily()`, and the CLI selftest generalized to check
completeness + placeholder parity across ALL shipped languages. Remaining:
- **Native Japanese review** — the current `ja.json` is a glossary-consistent machine draft. A native
  speaker should pass over it (via `gen_i18n.py --review ja`), the **Terms-of-Use** text especially
  (provisional legal wording). This is the gate before advertising JP support in a release.
- **Native Traditional Chinese review** — `zh-Hant.json` is a machine draft (glossary-consistent,
  Taiwan conventions, adversarially reviewed — one 配對→對應 fix applied; no Simplified chars, country
  names Taiwan-standard). A native Taiwan speaker should still pass over it (via
  `gen_i18n.py --review zh-Hant`), the **Terms-of-Use** especially, before advertising 繁體中文 support.
- **Live language switch** — ✅ DONE (0.2.11-dev, UNRELEASED). Settings ▸ Language now applies the
  choice **live, with no restart**: `setLanguageSelection` calls `i18n::setActiveLang(resolveLang(pref))`
  then a new `applyLanguageChange(st)` (`MainWindowCommands.cpp`) that remakes the CJK-aware chrome
  fonts (`remakeUiFonts`, hoisted OUT of the `#ifdef RABBITEARS_THEME_ENGINE` so it works flag-off),
  re-sends the search cue banner, re-renders the buffer label, rebuilds the nav tree (`refreshNav`),
  recreates the Direct2D grid + guide text formats (`channelGridUpdateDpi` + new
  `epgGuideRefreshLanguage`), refreshes the status line, and `RedrawWindow`s. The old restart
  TaskDialog + `restartApp()` are gone (the `--restart` self-relaunch plumbing in `runApp`/`WinMain`
  is kept, now unused). Built green all three configs (x64 both theme flags + native ARM64) +
  selftest ALL PASS; adversarially reviewed (3 findings refuted, 2 confirmed-cosmetic). **Two minor
  deferrals:** (1) a live switch overwrites the status line's channel-count only when idle — a
  background download/EPG-fetch banner is left intact (guarded on `busy`/`loadingDlg`), but a
  non-busy transient (Paused/Buffering/Unavailable) briefly stays in the old language until the next
  player event (the transport button glyph still indicates play/pause/record state). (2) `refreshNav`
  drops the nav sidebar's selection highlight + collapses expanded Groups/Countries — its established
  behavior at every call site (playlist add/rename/delete), so the switch just returns the sidebar to
  the app's normal no-selection default; a proper fix (restore selection by matching `st->filter`)
  would benefit all `refreshNav` callers and is a separate enhancement.
- **More languages** — drop a `<code>.json` + `languages.json` entry + wire `Tr.h`/menu; the generator
  refuses to build until every key is filled. The lookup already scales (kTables indexed by `Lang`).
- **Localize the 2 COMDLG filter strings** ("Playlists (*.m3u)…") — kept literal because of their
  embedded `\0` separators; needs a small special-cased builder, not the flat catalog.
- **macOS adoption** — the catalog is pure `common/`, so mac can consume `trU8()` (wrap with its `ns()`
  UTF-8 helper) and gain the same completeness selftest; currently Win32-only.
- **Date/time format strings** in the schedule dialog/columns are left numeric (yyyy-MM-dd) — revisit if
  locale-aware date formatting is wanted.

## 🎬 Xtream VOD + Series — the 0.3.0 epic (scoped 2026-07-26 · **both gates CLOSED 2026-07-27**)

> **STATUS: both gates DONE, and MOVIES ARE CODE COMPLETE** (`ffb69dc`, `1a486be`, `538f0b2`,
> `1d59783`, `7751cdc`, `e4e01a7` — all unreleased). The design doc is
> [`docs/XTREAM_VOD.md`](docs/XTREAM_VOD.md), written off MEASURED numbers from the owner's real
> provider — read it before touching this epic.
>
> ⚠️ **The two PLANNED releases merged into one shipped 0.2.16 (owner's call, 2026-07-28).** 0.2.16
> was never tagged and never given an appcast, so no user ever had it — both halves shipped together
> as **v0.2.16**. What merged is the release plan, not the numbering: **0.2.17 is the next version,
> unused and available.** Text below (and the commit messages) that says "0.2.17" predates that call
> and means *the Xtream VOD work*.
>
> **Nothing is left to BUILD for movies** — the parser, client, schema, DAO, the Movies nav root, the
> sync worker, the Settings action and the i18n are all done, selftested and committed. What is left
> is the **owner's on-device pass**, which nothing in the dev sandbox can substitute for.
>
> **Resolved since scoping:** the perf risk called out below was measured with the new
> `RabbitEarsCli --benchdb` and FIXED — every live-TV path is now immune to VOD library size. Open
> question #2 (where VOD lives in the nav) was decided by the owner: **a single "Movies" root**, not
> ~67 sibling categories. Three reconnaissance findings changed the plan; they are inline below.

**Answering "does RabbitEars support VOD?" — no, not at all, and the gap is bigger than it looks.**
Every "Movies" string in the tree is group-title *test data*. Investigated and confirmed:

- **No seek anywhere.** `VlcPlayer` exposes zero position/duration/seek API — no `set_position`,
  `get_length`, `get_time`. The transport is Play · Stop · Fullscreen · Record with no scrub bar,
  because a live stream has nothing to scrub. **This is the single biggest prerequisite.**
- **No content model.** `Channel` has no duration, watched flag, resume position, or live-vs-VOD
  discriminator. An Xtream movie today imports as just another channel in a group called "Movies".
- **No Xtream API client.** What exists is narrow and unrelated: a VLC-style User-Agent so panels
  don't reject the fetch (`Win32/platform/Http.cpp`), credentials tolerated in the query string, and
  the country-from-group-title fallback. All of it treats an Xtream playlist as a **flat M3U of live
  channels**.
- **⚠️ NO JSON PARSER IN THE REPO.** `player_api.php` is JSON-only. House style is hand-rolled
  parsers (M3U, XMLTV) with vendoring reserved for hard things (SQLite, miniz) — so this is probably
  ~300 lines of subset parser plus `--selftest` coverage, not a dependency decision. Decide in the
  design doc.
- **Already reusable, and the biggest head start:** the channel-logo loader (off-thread,
  disk-cached, bomb-safe) is exactly the poster-art problem again. Schema migrations are incremental
  and idempotent on `PRAGMA user_version` (at **v7**), so VOD's v8 is routine.

**Estimate: ~15–22 focused days (3–5 weeks)** plus this project's usual ~25–30% for adversarial
review + both-flag verification. Breakdown: JSON subset parser 1–1.5 · Xtream client 2–3 · schema v8
+ DAO + migration tests 2–3 · player seek/position (the worker-thread atomic pattern `videoSize()`
already uses) 1 · scrub bar + time readout 1–2 · resume/watched 1 · poster grid (a Direct2D sibling
to the 862-line `ChannelGridControl`) 3–5 · series→seasons→episodes browser 2–3 · nav + i18n (~50
strings × 4 langs) 1.5.

**Biggest risk, and it is un-simulatable here:** Xtream panels are wildly non-standard — differing
shapes, missing fields, numbers-as-strings, and some disable `player_api.php` outright. Second risk:
VOD libraries run 10k–50k items, so the poster grid inherits the perf discipline the country filter
already needed (a C++-side filter benchmarked at ~30 ms/call and was pushed into a SQLite scalar).

### ✅ Both gates are closed — what reconnaissance actually found

1. ✅ **Reconnaissance — DONE 2026-07-27** via `RabbitEarsCli --xtream` against the owner's real
   provider. `player_api.php` **works** (`auth=1`, Active). **43,599 movies** (13.46 MB / 5.2 s) and
   **13,152 series** (13.33 MB / 4.7 s); 67 VOD + 39 series categories, flat. `container_extension`
   present and non-empty on **all** 43,599; the constructed play URL probed **HTTP 302 (reachable)**.
   All 8 bodies parsed cleanly. Full numbers in the design doc §1; the report itself is
   credential-redacted and re-runnable against any future provider.
2. ✅ **Design doc — DONE**, [`docs/XTREAM_VOD.md`](docs/XTREAM_VOD.md). The shared-core boundary is
   flagged to the macOS team in its §2, including the two mac-side traps (an older mac build opening
   a v8 DB; `Channel` having gained fields).

**Three findings the estimate above did not anticipate:**

- 🔴 **`max_connections: 1`.** One connection is the entire budget. A sync can never overlap
  playback, and the 0.3.0 poster fetcher gets NO concurrency. This is the dead-link checker's lesson
  (a connection cap kicks the user's actual playback) arriving early enough to design around.
- 🔴 **Movies have NO metadata.** `get_vod_info` returns 204 bytes with `info` as an empty array — no
  duration, plot, cast or year. Series *episodes* carry a full ffprobe block; movies carry nothing.
  So `durationSec` cannot be an import field: it must be cached from `VlcPlayer::lengthMs()` at play
  time, which makes the 0.2.16 seek work a harder prerequisite than assumed. And `get_vod_info` must
  NOT be called per item (43,599 requests, for nothing, against a 1-connection cap).
- 🔴 **Poster art inverts the 0.3.0 plan.** `stream_icon` is empty on ~90% of movies (39,048 of
  43,599) while series `cover` is well populated. A movie poster grid would be nine-tenths blank and
  read as broken. **Movies stay in the existing text grid; posters become a SERIES feature.**

Also confirmed: `episodes` really is a **map keyed by season number**; `direct_source` is empty and
`custom_sid` null on every movie (so the play URL must be constructed, never taken from the payload);
and types are mixed **within a single field** — `rating_5based` and `tmdb` are `string+number`,
`category_id` is `string+null`, `backdrop_path` is `array+null`. A strict parser dies on this
provider, which is exactly why `common/core/Json.h`'s scalar accessors are tolerant. **Never add a
strict mode.**

### Ship it in three, landing at 0.3.0 — not as one branch

A 3–5 week monolith contradicts how this project ships well: small, owner-verified, corrected fast.
The sandbox cannot see the GUI, so long feedback loops are unusually expensive here.

⚠️ The first two bullets **collapsed into one 0.2.16 release** (see the status block above); they are
kept as the plan of record because the shape of the work is unchanged.

- **0.2.16 — ✅ GROUNDWORK LANDED** (`ffb69dc`): player seek + scrub bar + time readout,
  `common/core/Json.{h,cpp}` (the JSON reader moved EARLIER than planned — the recon tool needed the
  shape questions answered first, and the parser is the cheapest thing to test headlessly), schema
  v8, plus the buffer-meter glass. *Pending the owner's on-device pass.*
- **✅ SHIPPED in v0.2.16 (the planned "0.2.17" half)** — the **Xtream client**, movies only, existing
  grid, no posters. `common/core/XtreamClient` (`538f0b2`) + the sync worker, Movies nav root and Settings
  action (`e4e01a7`). **Code complete and pushed; unseen on a device.**
  ⚠️ Success was written as "43,599 movies in the grid, one plays, **resume works**" — the first two
  are built, the third is NOT: resume depends on the three §6 open questions (where `durationSec` is
  cached from `lengthMs()`, the `watched` threshold, prompt-vs-silent resume) and all three are
  owner calls that are still open. **As built it is browse-and-play.** Recommendation: ship it that
  way and let resume land in 0.3.0, where it is listed anyway ("resume everywhere") — resume cannot
  be designed sensibly against a library nobody has used yet.
- **0.3.0** — series → seasons → episodes, **posters for SERIES** (not movies — see the finding
  above), resume everywhere. The minor bump marks the capability's ARRIVAL, not the start of the work.

✅ **The "biggest regression risk" above was measured and FIXED** (`1d59783`, `7751cdc`). New
`RabbitEarsCli --benchdb [movies] [live]` (defaults: the owner's real 43,599 / 442) times the queries
`loadForFilter()` runs, live-only then again with the movies present. It was real —
`listCountries()` 0.12 → **13.01 ms**, `channelsByCountry()` 0.13 → **6.38 ms**, `listGroups()` 0.11 →
**8.21 ms**, all on per-nav-click or per-keystroke paths. All three are now **at or below their
live-only baseline** (0.09 / 0.12 / 0.07 ms) and immune to VOD size, via kind-scoped queries plus a
partial index per side of the discriminator.

The bigger half was **correctness**: a movie has no country, but its category name goes through the
group-title country fallback, so a provider with `NL - FILMS` categories would have filed all 43,599
films under the Netherlands. The owner's real categories dodge it only because `VOD` is three letters
— luck, not design. Pinned by a selftest that inserts exactly that trap row.

Remaining VOD-side costs are inherent and on non-interactive paths: `moviesByGroup()` 2.38 ms,
`listVodGroups()` 9.7 ms (nav refresh), `allMovies()` **77 ms** (materializes 43,599 rows — which is
why the Movies root shows categories only, as shipped), bulk insert ~260 ms.

### ✅ FIXED (schema v9) — every film was stored twice; the m3u/sync dedupe collision did NOT happen

**Fixed and verified against the owner's live 454,195-row database.** `common/core/UrlCanon` gives
`stream_url` one canonical spelling, `bulkInsertChannels` and `retireMissingChannels` both write and
compare through it, and the v9 migration rewrites the stored rows, merging the ones that become
equal. Measured on a copy of the real DB: **454,195 → 410,596 rows**, `user_version` 9, `PRAGMA
integrity_check` ok, **0** rows left non-canonical, **0** duplicate `(playlist_id, stream_url)`
pairs, all 14 favourites intact, `playlists.channel_count` correct on every playlist,
`last_channel_id` still resolving. **6.6 s** for the migration (behind the existing splash, which is
a layered window DWM keeps compositing while `WM_CREATE` blocks); a second open is **0.2 s**,
confirming the early return.

Three things the design review caught that would have shipped broken, kept here because each is a
pattern rather than a one-off:

1. **`Tx::commit()` cannot express "only on success".** `Stmt` swallows a prepare failure and
   `exec()`'s bool is ignored throughout `migrate()`, so a transaction in which EVERY statement
   failed still COMMITs cleanly. Latching v9 off that would have turned on the canonical write path
   over un-migrated rows — and the next refresh inserts a duplicate of the whole library. Every v9
   statement is now checked, and `PRAGMA user_version=9` is written INSIDE the transaction
   (user_version is a header field and fully transactional), so the version cannot disagree with
   the data.
2. **The write path must be gated on the migration having landed.** `Database::schemaVersion_`
   holds what `migrate()` actually left behind, and canonical writes happen only at `>= 9`. A failed
   migration therefore degrades to the old literal behaviour — duplicated movies, survivable, and
   repaired by the next successful open — instead of the destructive one.
3. **Canonicalisation belongs to the COLUMN, not to a call site.** `retireMissingChannels` anti-joins
   a caller-supplied keep-set against the stored column, and `VodSync` builds that set from the RAW
   constructed URL. Canonicalising only the INSERT would mean that for any user whose playlist URL
   carries `:80`, every stored movie missed every keep entry — and the sync would **delete the
   entire catalogue it had just inserted, on every run, for ever.** Both sides now canonicalise
   inside the DAO, pinned by a selftest that passes a `:80` keep-set and asserts 0 retired.

Consumers that compare URLs as literals were fixed too: favourites import (a file exported before
v9 holds the old spelling) and the schedule/rule editor's channel preselect (the schedule stores a
COPY of the URL). `scheduled_recordings.stream_url` itself is deliberately NOT rewritten — it is
used for playback, never for lookup, and both spellings resolve to the same resource.

🍎 **macOS has the same favourites-import URL match** (`mac/src/app/MainWindowController.mm`, the
`byUrl` set) and it is NOT fixed here — editing mac code that cannot be compiled in this sandbox is
a worse trade than the graceful degradation, which is that a pre-v9 favourites file falls back to
tvg-id matching. Two lines, same shape as the Win32 fix.

<details><summary>The original finding, kept for the record</summary>

### 🔴🔴🔴 EVERY FILM IS STORED TWICE — the m3u/sync dedupe collision does NOT happen · found on-device 2026-07-28

**The first real VOD sync ran successfully** (owner's provider, 43,606 movies, 67 categories, Movies
root appeared) — **and it doubled the movie library instead of upgrading it in place.**

`bulkInsertChannels` documents the intended behaviour explicitly: *"An Xtream `m3u_plus` playlist
already carries /movie/USER/PASS/id.ext rows, and the VOD sync constructs the identical URL, so they
collide on idx_channels_dedupe BY DESIGN."* **A real provider has falsified that.** Measured from
the owner's live DB:

```
m3u  (kind=0)   http://line.dndnscloud.ru:80/movie/USER/PASS/1218804.mp4
sync (kind=1)   http://line.dndnscloud.ru/movie/USER/PASS/1218804.mp4
```

Same stream id, same container, **different string** — the provider's m3u emits the explicit default
port `:80`, while `xtreamMovieUrl()` builds the origin from the *playlist* URL, which the owner
entered without a port. The unique index is on the literal `stream_url`, so nothing collides.

Result on the owner's library: playlist rows went **410,147 → 453,753**, i.e. +43,606 rather than
+7. There are now **43,599 `kind=0`** movie rows (m3u, grouped `VOD - …` in the LIVE tree) beside
**43,606 `kind=1`** rows (the Movies root). Every film shows twice in All Channels and in search, and
appears both under Groups and under Movies.

**It does not self-heal, and it gets worse:** `retireMissingChannels` is scoped to `kind=Movie`, so
it will never touch the `kind=0` duplicates; and every ordinary playlist refresh re-imports them.

**A second sync is SAFE** — the keep-set is built from the same constructed URLs, so it matches the
`kind=1` rows exactly and should report `0 removed`. Nothing here is urgent-destructive; it is
duplication, not loss.

**The fix is a canonical `stream_url`.** Three steps, and **steps 2 and 3 MUST ship in the same
commit, migration first** — see the sequencing warning below, it is the whole trap here.

1. ✅ **DONE — `common/core/UrlCanon.{h,cpp}`**, a pure `canonicalStreamUrl()`: strip the scheme's
   DEFAULT port (`:80` http, `:443` https) and nothing else. 29 selftests, and **the negative ones
   are the point** — a non-default port, `:80` on https, `:443` on http, an unknown scheme, a colon
   inside userinfo, an IPv6 literal's colons, and path case all have to survive untouched. A
   canonicaliser that is even slightly too eager does not cause a bad dedupe; it silently REPOINTS
   EVERY STREAM IN THE LIBRARY and the user finds out when nothing plays.
2. Apply it on **both** write paths (`bulkInsertChannels`, for the M3U import AND the VOD rows).
3. The migration: rewrite stored URLs, merging the rows that become equal.

🔴 **SEQUENCING — step 2 ALONE IS DESTRUCTIVE.** 410,147 of the owner's 454,195 rows carry an
explicit `:80`. Canonicalising on write without migrating first means the very next playlist refresh
writes the canonical spelling, misses every stored row on the dedupe index, and inserts **410k
duplicate live channels** — turning a 43k duplication problem into a 450k one. The migration has to
run first, in the same open.

**The migration's shape, MEASURED against the owner's live 454,195-row database (2026-07-28)** — not
estimated:

| | |
|---|---|
| rows whose URL changes | **410,147** |
| canonical keys that collide (must merge) | **43,599** |
| collision shape | **every one is exactly one `(kind=0, kind=1)` pair** |
| `(0,0)` or `(1,1)` collisions | **none** — the m3u has no internal duplicates, nor does the sync |
| collisions involving a favourite | **0** |
| collisions involving a custom LCN | **0** |
| rows after merge | **410,596** (from 454,195) |

So on this database the merge rule is trivially decidable: **keep the `kind=1` row** (it carries the
provider's `added_at` and the right kind), drop the `kind=0` copy. ⚠️ **That is a fact about THIS
library, not a general one.** Another user can perfectly well have favourited a film under its m3u
row, so the migration must still merge `is_favourite` / `lcn` / `resume_sec` / `watched` / `dead_status`
toward the survivor — and that code path will ship having never met a real conflict. Write it as if
it will, and cover it with a hand-built fixture in `--selftest` where the duplicate DOES carry user
state.

Re-measure afterwards: dropping 43,599 rows is also the cheapest perf win available (see below).

</details>

### 🔴🔴 THE BENCHMARK'S DEFAULT SHAPE IS NOT THE OWNER'S LIBRARY — measured on-device 2026-07-28

`--benchdb` defaults to **43,599 movies + 442 live**, straight from the design doc. The owner's real
library is **410,147 rows in one playlist** (seen in the nav during the 0.2.16 verification pass) and
**every one of them is `kind=Live`**, because no VOD sync has ever run — the provider's `m3u_plus`
lists movies AND series episodes flat, as ordinary channels. Re-measured at `--benchdb 1 410147`:

| query | owner's library TODAY |
|---|---|
| `allChannels()` | **1266 ms** |
| `channelsByPlaylist()` | **1403 ms** |
| `searchChannels()` first keystroke | **1256 ms** |
| `listGroups()` / `listCountries()` | **629 / 679 ms** |
| `channelsByGroup()` / `channelsByCountry()` | **632 / 602 ms** |

⚠️ **This is PRE-EXISTING and ships in v0.2.15 today — 0.2.16 does not cause it.** But it retires the
comfortable reading of "every live-TV path is now immune to VOD library size". That claim is true as
written (adding `kind=Movie` rows does not hurt those queries) and **irrelevant at this shape**: the
kind-scoping only engages for rows actually marked `kind=Movie`, and here nothing is. A VOD sync
would reclassify ~43,599 of the 410,147 and buy back roughly 10%; the remaining ~366k are series
episodes and live channels that stay `kind=Live`.

The real problem is **materialization**, not the scan: these queries build a `std::vector<Channel>`
of every matching row and hand it to the grid. At 410k rows that is hundreds of MB of `wstring`
churn per nav click. The fix is almost certainly a `LIMIT` + windowing on the grid, not more indexes
— and it wants its own measured investigation, because the last index-widening attempt here was a
dead end (see the note above). Until then, note that `listVodGroups()` runs on every `refreshNav`,
so the Movies root adds ~600-800 ms to a nav rebuild at this scale once VOD is synced.

### ✅ FIXED — the grid row cap (0.2.17). Measured 13.7x on the real library

`Database::GridFilter` carries a row `limit` plus the two view filters (`hideDead`, `categories`),
and **the filters moved from C++ into SQL**. That ordering is the entire point: a cap applied AFTER
a filter yields *"the matches among the first N"* instead of *"the first N matches"* — with a
20,000-channel playlist whose Sports block sits at position ~15,000, an include-filter of {Sports}
would have returned an EMPTY grid while Groups ▸ Sports showed the same channels perfectly. Pinned
by a selftest that returns 0 rows if the composition is ever inverted again.

Measured on the owner's real 411,149-row library:

| | unlimited | `LIMIT 5001` |
|---|---|---|
| `allChannels()` | **1485 ms** | **108 ms** |
| first search keystroke | 1626 ms | ~134 ms |

`kMaxGridRows = 5000`, chosen because the cost curve is nearly flat below ~20,000 (500 → 99 ms,
5,000 → 116 ms, 20,000 → 162 ms): a generous cap costs almost nothing over a tight one. The UI asks
for `kMaxGridRows + 1` and trims, so "there are more" is known exactly rather than guessed from
`size() == limit`.

**The default is still unlimited (0)**, which is what leaves macOS and every non-grid caller
untouched — favourites export/import, the recording scheduler, both editor dialogs and the dead-link
sweep all need COMPLETE lists, and a truncated one there would silently drop the user's data rather
than just hide rows.

⚠️ **`--benchdb` understates this at 2.4x** because its synthetic fixture is not shaped like a real
library (the owner's has ZERO rows with an LCN and 395,158 distinct `sort_order` values, so the
bounded sorter discards far more aggressively). The table now includes `[grid cap]` rows so the tool
at least measures the path the app actually takes — but **trust the real-library number, not the
fixture.** Same lesson as the section below: the bench defaults are not this library.

**Not fixed, and it is the floor:** ~90-100 ms of every search keystroke is the `LIKE` scan over
411k rows, irreducible without a different index strategy (FTS5 or a trigram index). So search went
1626 → ~134 ms, not to zero, and it is still synchronous on the UI thread. A debounce is the cheap
next step; FTS is the real one.

### ✅ The debounce landed (UNRELEASED, on `main` working tree) — and what it does NOT do

`EN_CHANGE` no longer queries. It arms a 200 ms one-shot `kSearchDebounceTimer` (`0xA4`) plus an
`AppState::searchPending` flag; the tick calls a new `applySearch()` which **re-reads the edit
control** rather than capturing the text, so a late tick can only ever act on what the box says now.
A typing burst collapses to one query of the final term instead of one per keystroke.

⚠️ **This changes the NUMBER of stalls, not the length of one.** A single search still blocks the UI
thread for ~134 ms on the real library. Anyone reading "search is fixed" into this is reading too
much: the floor is still the `LIKE` scan, and **FTS5 remains the real fix**.

Three design points worth not re-litigating:

- **`loadForFilter()` cancels the pending debounce**, so every path that refills the grid — nav
  click, view toggle, finished sweep — automatically beats a keystroke that was never queried. Put
  there rather than at each call site so a future caller cannot forget. It preserves today's
  semantics exactly: a synchronous search was already clobbered by those same paths.
- **`searchPending`, not `KillTimer`, is what makes cancellation authoritative.** MSDN states
  KillTimer "does not remove WM_TIMER messages already posted", so the flag closes the gap without
  depending on purge semantics. (An adversarial reviewer disputed that mechanism, arguing WM_TIMER
  is synthesized on demand and so *is* purged. The guard is a bool and costs nothing, this repo has
  already been bitten by a stale tick once — `maybeShowSupportPrompt`'s `inPrompt` latch — and MSDN
  is the conservative authority. Kept deliberately; don't "simplify" it away.)
- **The empty query is debounced too**, not special-cased: it is the tail of a backspace burst, and
  `loadForFilter` is not free either (~108 ms capped for All Channels), so running it eagerly would
  reintroduce a per-keystroke stall on the exact path being fixed.

**Accepted, recorded rather than discovered later:** `applySearch`'s closing `updateCounts()` now
lands ~200 ms after the keystroke, so it can overwrite a status message written in that window. The
race pre-existed (one shared status slot, and this was always its last writer for a burst's final
keystroke); the debounce only widens it, by less than the freeze it removes.

🔴 **Untested by anything automatic, and it cannot be otherwise.** `applySearch` /
`cancelSearchDebounce` live in a GUI translation unit that `RabbitEarsCli --selftest` does not link,
so the change has **zero automated coverage** — both theme flags compile clean at /W4 and the
selftest is ALL PASS, but neither statement touches this code. It needs the owner at a keyboard:
type a multi-letter term into the search box on the real 411k library and confirm (a) typing feels
smooth rather than stuttering, (b) results appear shortly after you stop, (c) clearing the box
returns to the nav view, and (d) clicking a nav node immediately after typing shows the NODE, not
the search results.

### ~~🔴 The search box is the one per-keystroke path VOD still breaks — OWNER DECISION~~ (superseded by the above)

**Measured 0.63 → 80.00 ms on the first keystroke** (126×), added to `--benchdb` as
`searchChannels() 1ch` in the VOD UI work (`e4e01a7`). **The 7.9 ms previously recorded above was wrong** —
not mismeasured, but measured with the term `"Channel 1"`, which matches **zero** of the benchmark's
movies (they are named `Film Title Number N`) and no VOD category. It timed the table scan and none
of the materialization. A real user's first keystroke is one letter, which matches most of the
library. `--benchdb` now prints both figures so the distinction cannot be lost again.

The mechanics: the search box's `EN_CHANGE` calls `Database::searchChannels()` **synchronously on
the UI thread**, with no debounce, no minimum length and no `LIMIT`, and the query has no `kind`
predicate. So every keystroke scans 44k rows and materializes ~40k `Channel` structs.

This is left undecided on purpose. "Movies stay searchable" is an explicit design-doc position, and
every way of fixing it changes what the user gets:

- **`LIMIT` (say 500)** — kills the materialization outright, which is where the 80 ms is. But a
  silently truncated result set is its own lie: "I searched and it wasn't there." Needs the count
  line to say it truncated.
- **Debounce (~200 ms)** — no semantic change at all, purely fewer queries. But each search still
  costs 80 ms, so it reduces the frequency of the stall, not the stall.
- **Minimum length before movies join the search** — cheap, and matches how people actually search a
  40k catalogue, but it is a second, invisible rule about what "search" means.

`LIMIT` + an honest count line is the likeliest right answer; it is a product call, not a perf one.

### Recorded, not fixed — measured while finishing the VOD work

- **`allChannels()` 0.73 → 80.4 ms and `channelsByPlaylist()` 0.59 → 80.0 ms.** Deliberate, per
  `--benchdb`'s own note: "allChannels() legitimately grows with the row count — it is the 'All'
  view." Both are per-nav-click, not per-keystroke, and the post-sync UI is careful never to land on
  All Channels. Worth revisiting only if the owner finds the All view unusable with VOD loaded.
- **UI-thread DB writes contend with the sync's two big transactions.** The sync holds
  `BEGIN IMMEDIATE` for ~43.6k inserts (~265 ms) and then again for the temp-table stage + the
  anti-join delete. WAL keeps readers clear, but a UI-thread write landing in those windows blocks —
  and past `busy_timeout=5000` it returns `SQLITE_BUSY`, which every writer here discards, i.e. a
  **silently lost write**. Measured hold times are far under 5 s so this is a freeze, not a loss, at
  the current library size. Chunking the insert would cap it. The dead-link sweep never exposed this
  because its writes are single-row.

## Tester tasks (need a real stream — the dev sandbox cannot do these)

- **📊 Does `bufferedBytes` actually report on IPTV? — 10 minutes, decides a feature**
  (owner idea, 2026-07-26). The data-flow tank's level is currently a STATE indicator, not a buffer
  gauge: it starts empty, fills through `Opening`(15) → `Buffering`(real %) → `Playing`(100), then
  **pins at 100 and is never updated again** for the rest of the stream. Only `flow` and `trouble`
  are fed periodically (`MainWindow.cpp`, the `PlayerEvent::Stats` case). Making the level *breathe*
  with how much data is actually buffered ahead would be a strictly better meter, and the signal is
  already sampled — `FlowStats::bufferedBytes` ("read minus demux"), delivered on that same event
  and currently unused.
  **The doubt, and why this is a test rather than a task:** the comment at `MainWindow.cpp` (the
  Stats case) warns that libVLC's input-byte counter **stays 0 for HLS/adaptive**, which is most
  IPTV. `bufferedBytes` derives from `readBytesPerSec`, so it may be flat zero on exactly the
  streams RabbitEars plays — in which case feeding it to the level would leave the tank sitting
  empty while a channel plays perfectly, which is far worse than today.
  **How to run it — no code change needed, this is already logged:** Settings ▸ System… → log level
  **Trace** → OK (takes effect immediately). Play a channel ~60s; if possible interrupt the network
  briefly so the trace contains a stall. Settings ▸ System… → **Open log folder**. The 250ms flow
  snapshot (`VlcPlayer.cpp`, gated on `diag::enabled(Trace)`) prints
  `pane N flow: demux … read … fps … buffered … B  lost … corrupt … disc …`.
  **What decides it:** `read` non-zero and `buffered` *moving* ⇒ the signal is real, build it.
  `read 0.00 Mb/s` + `buffered 0 B` ⇒ dead end, close this item. Set the level back to **Info**
  afterwards — Trace is deliberately the loudest thing in the app (~4 lines/sec per playing pane).
  **If it lives**, note `buffered` is a CUMULATIVE difference, not an instantaneous fullness, so
  turning it into a level needs a reference for "full" — the configured network-caching depth
  (already a user setting, on the transport slider) is the obvious candidate.

## Polish / cleanup

- **🔍 Glass bezel — pass 4 — ✅ CLOSED, resolved by 0.2.16** (owner on the shipped 0.2.16 build,
  2026-07-28: *"the bezel and tank look fine"*, clearing the 0.2.15 reservation *"needs work — but ok
  for this release"*).
  **The item's own leading hypothesis was right, and it is worth recording why.** The shortlist of
  suspects ended with *(d) whether four framed mini-meters beside the **unframed** buffer tank reads
  as half-done — that is the likeliest single answer*. 0.2.16's groundwork (`ffb69dc`) wired the
  glass into the buffer meter for unrelated reasons, and the reservation went away on its own. So the
  bezel was never wrong: **the SET of framed things was incomplete**, and the eye was reading the odd
  one out, not a defect in the frame.
  The generalisable lesson: *"needs work"* on a visual element does not localise the fault to that
  element. Three of the four suspects here (luminance banding, the light skin's contrast swing, the
  corner pip) proposed changing the bezel itself, and every one of them would have made it worse
  while the real cause sat outside the component.
  **Nothing to do.** The framed-pane model (`5f447b7`) stands as shipped — band 0 the theme's own
  border bit-identical, band 1 an opaque hard-stepped bezel in the chrome gutter, band 2 the dial
  carrying only a cast shadow with `add` exactly 0. If it is ever reopened, the one rule that
  survives from two failed attempts is: **do not go back to gradients on the face** — that was the
  blur, twice. Knobs live in `common/ui/GlassMask.cpp` behind 27 selftest assertions that pin the
  band-0-untouched invariant.

- **Meters dialog: the "Bg" swatch means something different on a VU, and nothing says so**
  (flagged while landing the VU lamp, 0.2.15). On every cell look `palette.bg` is the panel
  background; on the **Vu** look it is the **LAMP** behind the dial (hue only — brightness is the
  model's business, and `CLR_INVALID`/any too-dark colour = the stock warm bulb). That is documented
  in `MiniMeter.h` and `drawVu`, but the dialog still just says **Bg**, so the one control that turns
  the meter electric blue is undiscoverable. Fix = per-style swatch labels (`kRoles[]` in
  `Dialogs.cpp` is currently a flat 7-entry array built once), which also means a new i18n key and
  re-labelling on `CBN_SELCHANGE` — the same machinery `meterSyncKnobs` already does for the
  sliders, so it is a natural follow-on rather than new plumbing. NB the roles that are simply
  UNUSED by a look are a different problem: `off/low/mid/high` do nothing on a VU and could be
  hidden the way the dead knobs now are.

- **About box: the arch label should read "x86-64", not "x64"** (owner, 2026-07-26). `AboutArchX64`
  in `common/i18n/en.json` renders the running-architecture suffix in the About box's version line
  (`runningArchLabel()`, `Win32/ui/Dialogs.cpp`). "x86-64" is the correct name for the ISA; "x64" is
  Microsoft's shorthand. ⚠️ **Change ONLY the display string.** `x64` is also the arch *token* baked
  into installer filenames (`RabbitEars-<ver>-setup.exe` vs `-arm64-setup.exe`), the appcast
  enclosures, and `scripts\build.cmd` / `build-installer.cmd` — renaming any of those breaks
  auto-update for every existing x64 install. The three sibling ids (`AboutArchArm64`,
  `AboutArchX86`, `AboutArchUnknown`) are worth a consistency glance at the same time; note
  `AboutArchX86` means genuine 32-bit x86, so it must NOT also become "x86-64". One-line change ×
  4 languages (the token is identical in all of them), then `gen_i18n.py`.

- **About box: give the tip buttons their own labelled section** (owner-requested, 2026-07-25). Today
  **Buy me a coffee** and **Ko-fi** sit in the bottom button row next to *Check for Updates* and *OK*,
  with **no explanation** — a user has no idea what they are for, and "Ko-fi" in particular means nothing
  to someone who hasn't met the brand. Group them into a visually distinct block (a separator/hairline
  above, or a small framed area) with **one short line of copy** — something like *"RabbitEars is free and
  open source. If it's useful to you, you can support development:"* — and the two buttons beneath it.
  Notes for whoever does this: (a) the copy must be a **new i18n key**, not a literal — see
  `common/i18n/README.md`, and remember `gen_i18n.py` must be re-run; (b) the box is `dp(620)×dp(470)` and
  the bottom row is already **four** buttons wide (see the measured-geometry comment in `showAbout`), so
  this most likely means **moving the two tip buttons OUT of that row** into the new section rather than
  adding more width — which also frees the row for the planned "Licenses…" button; (c) the same wording
  problem does *not* apply to the support prompt, which already explains itself. `Win32/ui/Dialogs.cpp`
  `showAbout` / `AboutProc` (the artwork + text are owner-drawn in `WM_PAINT`, so a section header can be
  drawn there rather than added as a control).
- **Shared `runModalLoop` helper** — About / prompt / Categories / Terms / info / Meters each run a
  hand-rolled modal `GetMessage` loop. 0.1.7 fixed the **About** loop to re-post `WM_QUIT` (so a quit
  mid-dialog exits cleanly); the others still swallow it (benign — the 4s `WM_DESTROY` watchdog covers
  them, and none can trigger updates). Extract one correct helper and use it everywhere.
- **Clamp the remaining themed dialogs to the work area** — About / prompt / Categories / Terms / info
  centre on the parent (`Win32/ui/Dialogs.cpp`) and can clip off-screen near a screen edge. Reuse
  `clampToWorkArea()` after each dialog's centred x/y (the Meters dialog already does, since 0.1.6).
- **DPI-change relayout** (`WM_DPICHANGED`): recreate fonts, relayout, push DPI to grid/meter
  (`channelGridUpdateDpi`, `bufferMeterSetDpi`).
- **Category filter follow-ups** — remember the *last* view when toggling it, or a per-view (not
  global) category filter.

## Release / infra

- **About-box "Licenses…" viewer** (follow-up to the 0.2.9 licensing cleanup) — the cleanup fixed the
  repo `LICENSE` (now real **GPL-3.0**, was mislabeled LGPL-2.1), relocated libVLC's LGPL-2.1 text to
  `licenses/`, added `THIRD-PARTY-NOTICES.txt`, corrected the "keeps RabbitEars proprietary" comment
  in `cmake/LibVlc.cmake`, and wired `installer.iss` to ship the notices + `licenses\*` beside
  `LICENSE.txt`. **Remaining:** an in-app viewer — add a third **"Licenses…"** button to `showAbout`
  (`Win32/ui/Dialogs.cpp`, next to Check-for-Updates/OK) opening a scrollable, read-only themed panel
  listing each bundled component (libVLC LGPL-2.1 + its GPL plugins, SQLite public-domain,
  miniz/WinSparkle/Sparkle MIT) with copyright + source links, sourced from the i18n catalog so it
  localizes. Low-risk, self-contained. **NB (0.2.12):** that button row now holds **three** buttons —
  Check-for-Updates `dp(140)` · Buy-me-a-coffee `dp(160)` · OK `dp(90)` — in a `dp(530)` client, so a
  fourth needs the About box widened or the row re-laid-out (don't just wedge it in). Also (small): vendor the WinSparkle/Sparkle upstream `LICENSE`
  files into `third_party/` for picture-perfect MIT notices, and have the **mac** DMG ship the same
  `THIRD-PARTY-NOTICES.txt` + `licenses/` (mac-team packaging).
- **Authenticode** code-signing of the exe + installer (silences SmartScreen; separate from the EdDSA
  update signature). **Recipe + where it slots into the release flow is documented in
  `docs/RELEASING.md` ("Not yet covered")** — blocked only on the owner buying/provisioning a
  code-signing cert. ⚠️ **Azure Artifact Signing (formerly Trusted Signing, ~$10/mo) is NOT available to
  individual developers in Japan** — Microsoft lists individuals in the **USA and Canada only** (orgs:
  US/CA/EU/UK). So the realistic options are **[SignPath Foundation](https://signpath.org/terms.html)**
  (free OV-level signing for OSS, and recommended by Microsoft's own code-signing doc — RabbitEars'
  GPL-3.0 + libVLC looks eligible; caveat: the cert subject reads "SignPath Foundation", not the owner's
  name) or a ~$200/yr OV cert (Sectigo/DigiCert; HSM/token required since 2023). **Do NOT pay for EV
  expecting instant SmartScreen trust — that bypass was removed in 2024.**
- **Microsoft Store listing** (researched 2026-07-25, not started). **Registration is now FREE** — the $19
  individual / $99 company fees were waived (Sept 2025 / May 2026); sign up **only** via
  `https://storedeveloper.microsoft.com` (entering through Partner Center can still show the legacy paid
  flow). Verification is government ID + selfie. **Recommended path: the EXE/MSI submission (Store Policy
  10.2.9)** — the Store downloads and runs *your* Inno installer from a versioned HTTPS URL (GitHub
  Releases), which **keeps WinSparkle**: Policy 10.2.5's "update only through the Store" explicitly
  exempts 10.2.9, and Microsoft documents updates on this path as the app's own responsibility. It also
  keeps the GPL/LGPL story clean (the user gets the byte-identical binary you published source for).
  **Do NOT use MSIX** — free Microsoft signing, but you lose WinSparkle, seal libVLC behind an
  unmodifiable package (weakening LGPL-2.1 §6's relink guarantee), and ship a re-signed binary.
  **Blocker: 10.2.9 requires Authenticode** (self-signed rejected) — see the entry above; that is the only
  hard prerequisite. Other gotchas: the policy says the installer **and every PE inside it** must be
  signed (that's the whole libVLC `plugins\` tree — though the certification page softens it to "highly
  recommended"; ask support); a **privacy policy URL is mandatory** for Win32 products (10.5.1) and we
  have none; certification will fail as "not testable" unless the **cert notes carry a public free-to-air
  M3U URL + steps through the T&C gate**; screenshots must not show real broadcast streams or
  broadcaster logos (11.2); set **"Applicable license terms" to GPL-3.0-or-later** (the default Store
  terms forbid redistribution and are GPL-incompatible — your own terms override); and check the name
  against **RabbitEars.info** (an established US OTA-TV database) before reserving it. Publishing solves
  SmartScreen *for Store installs only*. GPL apps are accepted (VLC itself ships there) and several
  M3U/IPTV players are already listed.
- **Portable-zip** artifact on releases (alongside the auto-updating installer).
- **ARM64 `plugins.dat`** — no ARM64 `vlc-cache-gen` exists upstream; would mean building the tiny
  tool against the NuGet's arm64 `libvlccore`. LOW value (native ARM64 scan is already ~3 s). The x64
  side is solved (install-time cache-gen, 0.2.6).
