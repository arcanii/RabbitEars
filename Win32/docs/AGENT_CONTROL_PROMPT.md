<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Prompt: AI agent control (MCP) for RabbitEars on Windows

Paste everything below the line into a Claude Code session on the Windows workstation, in an
up-to-date checkout of `main`.

---

Bring RabbitEars' **AI agent control** to Windows. It shipped on macOS in PR #58: an MCP client
(Claude Code, Claude Desktop, …) launches a small relay, `rabbitears-mcp`, which talks to the running
app. The agent can then search channels and the guide, play, switch layouts, record and schedule
recordings. The protocol and all 15 tools are shared code in `common/mcp`. Windows needs only its
own transport, an `AppControl` over `AppState`, a relay `.exe`, and the Settings toggle. Nothing in
`common/mcp` should need to change; if you find it must, say why.

## Read first, in this order

1. `docs/AGENT_CONTROL.md` — design, security model, tool list, and the "Windows" section this
   prompt expands.
2. `common/mcp/AppControl.h` — the interface you implement. Read every comment.
3. `common/mcp/McpServer.h`, `common/mcp/McpTools.h` — what you call. `McpTools.cpp`'s
   `writeChannel()` is the only way a channel reaches a result; keep it that way.
4. The mac implementation, as the reference for each piece:
   - `mac/src/app/McpListener.{h,cpp}` — socket listener → your named-pipe server;
   - `mac/src/app/MainWindowController.mm`, from `// ==== Agent control (MCP)` to the end, plus the
     `MacAgentControl` class near the top → your `AppControl` over `AppState`;
   - `mac/src/tools/McpRelay.cpp` → your `rabbitears-mcp.exe`;
   - the `== Agent control (MCP) ==` block in `mac/src/tools/selftest.cpp` → your CLI self-test twin.
5. `Win32/ui/MainWindowInternal.h` (AppState, VideoPane, message and command ids) and the Win32
   functions named below.

## What to build

### 1. Named-pipe server in the app (the peer of McpListener)

- **Pipe name**, computed by ONE shared function (e.g. new `Win32/platform/McpPipe.{h,cpp}`) linked
  by both the app and the relay:
  `\\.\pipe\RabbitEars-mcp-<current user SID>-<8-hex hash of the data dir>`.
  The data dir is `Database::defaultDbPath()`'s folder, so a `RABBITEARS_DATA_DIR` profile gets its
  own pipe.
- **Security.** Pipe names are machine-wide, unlike mac's socket inside a 0700 `~/Library`:
  - create the first instance with `FILE_FLAG_FIRST_PIPE_INSTANCE`, so a squatter makes the app fail
    loudly rather than share the name;
  - always pass `PIPE_REJECT_REMOTE_CLIENTS`;
  - use a DACL granting only the current user, e.g. SDDL `D:P(A;;GA;;;<user SID>)` through
    `ConvertStringSecurityDescriptorToSecurityDescriptorW`;
  - check each client with `GetNamedPipeClientProcessId` and that process token's user SID.
- **Framing** is the same as mac: one JSON-RPC message per `\n`; a trailing `\r` is dropped. Blank
  lines are ignored; a line over 1 MiB drops the connection.
- **Several clients at once** (two agent sessions): keep a fresh pipe instance waiting
  (`PIPE_UNLIMITED_INSTANCES`; only the FIRST uses `FILE_FLAG_FIRST_PIPE_INSTANCE`). Overlapped I/O on
  a worker thread, or one thread per connection — your call.
- **Threading — the part to get right:**
  - every tool runs on the UI thread, which owns `st->db`, the panes and the HWNDs;
  - follow the house rule in `MainWindowInternal.h` that a posted message carries NOTHING (so no
    allocation can be stranded at teardown): put `(connection, line)` in a mutex-protected queue in
    AppState, then `PostMessageW(st->hwnd, WM_APP_MCP, 0, 0)`;
  - `WM_APP + 13` is the next free id: re-check before taking it, and note it in the id comments
    there;
  - the handler drains the queue, runs `mcp::Server::handle(line)`, and hands each reply back to its
    connection for the I/O thread to write;
  - replies leave in request order per connection.
- **Lifecycle:**
  - start in the post-Terms-of-Use startup path if the setting `agent_control` is `"1"`;
  - `WM_DESTROY` stops it: set a stop flag, `CancelIoEx` / close the handles, join the threads;
  - while stopped, nothing exists: no thread, no pipe. This is the "inert when off" rule in
    `common/core/FeatureFlags.h`.
  - Never block the UI thread on pipe I/O.

### 2. `AppControl` over `AppState` (the peer of MacAgentControl)

Every method forwards to what a click does — never around it, so the one-connection gate (VOD sync
and the dead-link sweep stand down before playback) applies to agents too. Mapping:

- `database()` → `&st->db` (nullptr when it is not open).
- `status()`:
  - layout comes from the `ViewMode`; volume from the slider; `fullscreen` is `st->fullscreen`;
  - per `VideoPane`, use `paneHasStream`, `nowPlaying` / `nowPlayingId` / `catchup`,
    `player.isPlaying()`, `isEngaged()`, `isRecording()` and `recordingFile()`;
  - an idle pane has no stream; "opening" is engaged but not yet playing;
  - an **error** state has no getter on Win32: find where `WM_APP_VLC` (the `case WM_APP_VLC` in
    `MainWindow.cpp`) handles `EncounteredError` / end, and keep a small per-pane flag if none exists.
- `playChannel(c, pane)` → `playChannelInPane(st, c, pane)`; read `playChannel` /
  `playChannelInPane` in `MainWindowData.cpp` first.
- `stopPane(pane)`:
  - for the active pane, factor the body of `case ID_BTN_STOP` (`MainWindow.cpp`) into a function
    and call it — do not copy it;
  - for another pane, the same minus the active pane's chrome (seek bar, meters, status).
- `setVolume` → drive the volume slider exactly as a user drag does.
- `setMuted`:
  - Windows has **no user mute button**. `VlcPlayer::setMuted` is per-pane audio routing (only the
    active pane is audible) — do NOT use it;
  - do what mac does: mute means volume 0, and unmute restores the level remembered before it.
- `setLayout` → `applyViewMode(st, …)`, only if the layout differs from the current one.
- `setFullscreen` → `toggleFullscreen(st)` when the state differs.
- `setRecording(pane, on)`:
  - `onToggleRecord(st)` works on the ACTIVE pane only, so split its body into a per-pane function,
    as mac split `toggleRecord:` into `toggleRecordInPane:`, without moving the audio focus;
  - keep its refusal when the scheduler owns that pane (`activeScheduleId` / `schedulePane`) and
    return that as the error string;
  - also refuse a catch-up pane and an idle pane;
  - use **the mac wording word for word** ("Nothing is playing in that pane. Play a channel
    first.", "That pane is playing a programme from the catch-up archive, which can't be
    recorded."). `skills/rabbitears/SKILL.md` — the guide agents are given — keys its error table on these
    sentences.
- `recordingFormat()` → `st->recFormat`.
- `favouritesChanged()` → whatever the grid uses to re-read after the star cell is clicked
  (`loadForFilter` / `refreshNav`; check which).
- `schedulesChanged()` → `onSchedulerTick(st)` and **`syncWakeFromSchedules(st)`**, so an
  agent-scheduled recording also registers the wake task. Read `scheduleFromGuide` and
  `recordSeriesFromGuide` (`MainWindowCommands.cpp`) and mirror their steps after the save, minus
  every dialog.
- `rulesChanged()` → `expandRecordingRules(st, true)` + the same scheduler and wake sync; returns the
  number queued.

Agent calls must never open a dialog or a message box. Status-line text, as the reused functions
already set it, is fine and welcome: it shows the user what the agent did.

### 3. `rabbitears-mcp.exe` (the peer of McpRelay.cpp)

- **Target:**
  - a console executable linking `RabbitEarsCore` + `RabbitEarsPlatformWin` (for
    `Database::defaultDbPath`), plus your pipe-name function;
  - define a no-op `diag::write`, as the mac relay does;
  - built always (not behind `RABBITEARS_BUILD_GUI`) and copied next to `RabbitEars.exe`;
  - add it to `packaging/installer.iss` `[Files]`, and to signing in `scripts/build-installer.cmd`
    if that script signs binaries;
  - make sure WinSparkle updates carry it.
- **stdio:**
  - `_setmode(_fileno(stdin), _O_BINARY)` and the same for stdout, or CRLF translation corrupts the
    framing;
  - stdout is the protocol channel only; diagnostics go to stderr.
- **Behaviour**, identical to mac:
  - answer `initialize` / `ping` / `tools/list` locally with `mcp::Server` + `mcp::toolSpecs()`;
  - forward `tools/call` over the pipe;
  - if the pipe is absent, read `agent_control` from the database READ-ONLY with raw sqlite (never
    create it): missing database → "not set up yet"; `"0"` or absent → "turned off, here is the menu
    path"; on → launch the app and wait up to 30 s;
  - same message wording as mac's, with the Windows menu path.
- **Launch:**
  - `CreateProcessW` on `RabbitEars.exe` in the relay's own directory (`GetModuleFileNameW`), with no
    inherited handles and `DETACHED_PROCESS`;
  - the environment (and so `RABBITEARS_DATA_DIR`) is inherited for free;
  - a second launch bounces off the single-instance mutex, which is harmless.
- **Anti-squatting:** after connecting, check `GetNamedPipeServerProcessId` → that process token's
  user SID equals ours; otherwise refuse to talk.

### 4. Settings UI and strings

- In the command-bar Settings menu (built in `MainWindowCommands.cpp` around the
  `ID_SYSTEM_SETTINGS` item):
  - an **AI Agents ▸** submenu with **Allow Agent Control** (checked) and **Copy Claude Code Setup
    Command**;
  - take free command ids per the range rules in `MainWindowInternal.h`.
- **Turning it on** asks first, the way Win32 already confirms a choice: `MessageBoxW` with
  `MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2` (see the existing calls in `MainWindowCommands.cpp`;
  there is no themed yes/no dialog). Persist `agent_control` = `"1"`/`"0"`. Turning it off is
  immediate.
- **Copy command** → `CF_UNICODETEXT` on the clipboard:
  `claude mcp add --scope user rabbitears -- "<install dir>\rabbitears-mcp.exe"`, plus
  `-e RABBITEARS_DATA_DIR=…` when that variable is set.
- **Strings:**
  - existing keys (`MenuAgentControl*`, `StatusAgent*`, `AgentControlConfirm*`) are in
    `common/i18n`;
  - `AgentControlConfirmBody` says "on this Mac" and `StatusAgentSetupCopied` says "Terminal". Add
    Windows variants (e.g. `…Win`) to `keys.json`, `en.json`, `ja.json` and `zh-Hant.json` (zh-HK
    inherits), then run `python tools/i18n/gen_i18n.py`. Never hand-edit `Strings.{h,cpp}`;
  - the shared tools' `schedule_recording` / `add_series_rule` notes say recordings run "only while
    RabbitEars is open and the computer is awake". Windows has wake-to-record, so propose how to make
    that note platform-aware (e.g. a `bool canWakeToRecord()` on `AppControl`, default false) and ask
    before changing `common/`.

## Verify by running, not by reasoning

1. **Build.** `scripts\build.cmd -DRABBITEARS_BUILD_GUI=ON`; also `scripts\build-arm64.cmd` if this
   machine can.
   - **`common/mcp` has never been compiled by MSVC.** Fix every /W4 warning it raises there.
     Candidates: `localtime_s`, `[[noreturn]]` flow analysis, the `ToolSpec` aggregate initialisers.
   - GitHub Actions is disabled on the repo, and the gui-build CI was already red (it needs fxc), so
     this local build is the only MSVC gate.
2. **Self-test.** Port the mac `== Agent control (MCP) ==` block into `RabbitEarsCli --selftest`:
   - the JsonWriter, protocol and tools sections are pure common code — copy them verbatim, keeping
     the `FakeApp` and the 🔒 credential-leak assertion exactly;
   - the time test sets `TZ`: on MSVC use `_putenv_s("TZ", "EST5EDT")` + `_tzset()` (the CRT does not
     take IANA names) and keep the same expected `-05:00` / `-04:00` strings;
   - replace the McpListener section with a pipe-server test: two requests in one write → two
     replies in order, the notification gets no reply, a second server refuses the name while the
     first lives, stop cleans up;
   - `build\Win32\RabbitEarsCli.exe --selftest` must print ALL PASS.
3. **End to end against the real app**, as mac did:
   - a scratch `RABBITEARS_DATA_DIR` profile seeded with `tos_accepted` = the build's
     `RE_VERSION_FULL_W` and `agent_control` = `1`;
   - a playlist whose channels point at a silent ffmpeg test pattern, served by
     `python -m http.server --bind 127.0.0.1`, plus one dead URL and credential-shaped URLs
     (`/USERX/SECRETPW/`);
   - drive `rabbitears-mcp.exe` from a small script: launch-on-first-call, `get_status`, play → state
     `playing`, split, play into panes 1 and 2, record in a pane, guide search → `schedule_recording`,
     `add_series_rule`, favourites, volume and mute, stop, an unknown channel;
   - assert no `SECRETPW`, `USERX`, `127.0.0.1` or `http` appears anywhere in the replies;
   - check the scheduled recording registered the wake task;
   - test kill-and-relaunch;
   - delete the test recording the run leaves in the Videos folder (`recordingsDir()`) and the
     scratch profile.
4. **Click through the Settings UI by hand at least once**: the confirmation, the toggle, the copy
   command. The mac port never exercised its menu at runtime; don't repeat that gap.

## Done means

- The app, relay, CLI self-test and installer build.
- ALL PASS from the self-test, and the end-to-end run above passes.
- `docs/AGENT_CONTROL.md` says "macOS and Windows". Its Windows section becomes a description, and
  it gains a Claude Desktop config path for Windows (`%APPDATA%\Claude\claude_desktop_config.json`).
- The README's "macOS extras" bullet moves to the both-platforms list.
- `skills/rabbitears/SKILL.md` drops "Windows support is in progress" and gains the Windows setup (menu
  path, the `claude mcp add` line with the `.exe` path, the Claude Desktop config path), plus the
  recordings folder (Videos). Windows can wake to record, so adjust the "open and awake" caveat if
  you made that note platform-aware.
- All of it is on a branch with a PR to `main`. Report what you verified and what you could not.
