<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Agent control (MCP)

RabbitEars can be driven by an AI agent — Claude Code, Claude Desktop, or any other
[Model Context Protocol](https://modelcontextprotocol.io) client. The agent can find channels,
read the TV guide, play, switch layouts, record and schedule recordings, through the same code
paths a click takes.

**For agents:** [`skills/rabbitears/SKILL.md`](../skills/rabbitears/SKILL.md) is a drop-in skill
(SKILL.md format) on how to use the tools well — recipes, the connection-limit and timing rules, and
what to do with each error. For Claude Code, copy it to `~/.claude/skills/rabbitears/SKILL.md`. For
Flow's assistant it's the `flow-rabbitears` package, which `flowapp install flow-rabbitears` puts in
place and Flow lists under Settings ▸ Skills, off until it's turned on;
[`scripts/skills-package.sh`](../scripts/skills-package.sh) makes it.

**Status:** macOS, and Windows from 0.2.22. The protocol and tool layer (`common/mcp`) is shared; each platform
has its own transport (a Unix socket on macOS, a named pipe on Windows) and an `AppControl` over its
own app — see [Windows](#windows) below.

## For users

1. In RabbitEars: **Settings ⚙ ▸ AI Agents ▸ Allow Agent Control**. It explains what an agent can
   and cannot do first — choose **Allow** (macOS) or **Yes** (Windows). It stays on across launches
   until you turn it off.
2. **Settings ⚙ ▸ AI Agents ▸ Copy Claude Code Setup Command**, then paste it into Terminal (macOS)
   or PowerShell / Command Prompt (Windows). On macOS RabbitEars must be installed (in Applications)
   for this: run from the disk image or from Downloads, macOS runs it from a temporary location, so
   the command points at an installed copy instead, or — if there is none — copies nothing and asks
   you to move the app first. It looks like:
   ```sh
   claude mcp add --scope user rabbitears -- '/Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp'
   ```
   ```bat
   claude mcp add --scope user rabbitears -- "C:\Program Files\RabbitEars\rabbitears-mcp.exe"
   ```
3. Ask your agent things like *"what's on BBC One tonight?"*, *"put the news on in split view"*,
   *"record every episode of Doctor Who"*.

**Claude Desktop** — add the relay to its config: on macOS
`~/Library/Application Support/Claude/claude_desktop_config.json`, on Windows
`%APPDATA%\Claude\claude_desktop_config.json` (a Microsoft Store install of Claude Desktop may keep it
elsewhere):
```json
{
  "mcpServers": {
    "rabbitears": { "command": "/Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp" }
  }
}
```
On Windows the command is the `.exe` beside `RabbitEars.exe`, with JSON's doubled backslashes:
`"C:\\Program Files\\RabbitEars\\rabbitears-mcp.exe"`.

**Flow** (the terminal's assistant, 0.1.43 or newer) — Settings ▸ MCP servers ▸ **Add server…**,
named `rabbitears`, with the relay as its command (the same program as above); then **Connect** it
and turn its tools on (**All on**: each is off until turned on). The same `mcpServers` entry as
Claude Desktop's also works in Flow's `mcp-servers.json`, beside its `config.toml`.

If RabbitEars is not running when the agent needs it, it is opened in the background. If agent
control is off, nothing is launched — the agent is told how you turn it on.

## What an agent can do

| Tool | Does |
|---|---|
| `get_status` | Layout, volume, full screen; per pane: channel, state (idle / opening / playing / paused / ended / error), programme on now, recording. Next scheduled recording. |
| `search_channels` | By name, group and/or favourites. Returns channel ids for the other tools. |
| `list_groups`, `list_playlists` | Browse. |
| `whats_on` | One channel's schedule from now (up to 48 h). |
| `search_guide` | Upcoming/airing programmes by title or description, with the channel each is on. |
| `list_recordings` | The recording queue and series rules (optionally past ones too). |
| `play_channel`, `stop_playback` | Any pane; default the active one. |
| `set_audio` | Volume and mute. |
| `set_view` | Single / split (2×2) / picture-in-picture, and full screen. |
| `set_recording` | Record now in a pane (to `~/Movies/RabbitEars` on macOS, `Videos\RabbitEars` on Windows). |
| `schedule_recording` | A channel between two times (ISO 8601, local time unless an offset is given). |
| `add_series_rule` | Every airing of a title on a channel. |
| `set_favourite` | Star / unstar. |

**Deliberately not available:** deleting anything (playlists, schedules, rules), adding a
playlist (the app would fetch an address the agent chose), and changing settings.

## Security model

- **Off by default.** Until the user turns it on, no socket or pipe exists (the "inert when off"
  rule of `core/FeatureFlags.h`). Turning it on asks first.
- **Local, same user only.** There is no TCP port: no web page, no other machine and no other user
  account can reach it.
  - **macOS:** a Unix socket, `mcp.sock`, beside the database (`~/Library/Application
    Support/RabbitEars/`, inside the user's 0700 `~/Library`). The socket is mode 0600, and every
    peer's uid is checked with `getpeereid()`.
  - **Windows:** a named pipe, `\\.\pipe\RabbitEars-mcp-<user SID>-<hash of the data folder>`. Pipe
    names are machine-wide, so every lock is explicit: its DACL grants the current user and nobody
    else; it has no integrity label, so it is Medium and a Low-integrity process cannot open it for
    writing; the first instance is created with `FILE_FLAG_FIRST_PIPE_INSTANCE`, so if any process
    already holds the name the app refuses to start agent control instead of sharing it; after that
    an instance is always waiting (the next is made before a connected one is handed off, and one a
    client left at once is reused), so the name lapses only if Windows cannot make an instance at all
    — and should another account take it then, the app stops serving rather than share it;
    `PIPE_REJECT_REMOTE_CLIENTS` keeps it off the network; and each client's process must run as
    the same user. The relay checks the app the same way (`GetNamedPipeServerProcessId`) and also
    that it runs at Medium integrity or above (or at the relay's own level, if lower), so a squatter —
    another account's, or a sandboxed Low-integrity process of the user's — can neither listen nor
    answer, while a relay run from an elevated terminal still reaches the app the user started.
- **No credentials leave the app.** Xtream providers put the account's username and password in
  every stream, playlist, logo and guide URL (`platform/UrlRedact.h`). No tool output carries any
  URL: channels are identified by id, and `writeChannel()` in `common/mcp/McpTools.cpp` is the one
  allow-listed way a channel reaches a result. A playlist's NAME can hold a login too — Windows before
  0.2.22 named a playlist added by URL after the URL's last segment, query included
  (`get.php?username=…&password=…`) — so `list_playlists` cuts a name its URL contains at the query;
  gives the host instead when what is left is a script (`get.php`) or an extension-less path segment
  that may be a login or token (`…/USER/PASS`); removes the URL's `user:pass@`; and masks every login
  the playlist's URL and guide links carry wherever it stands in the name (`agentPlaylistName`). So an
  agent may see a provider's host as a playlist's name — never a login. New Windows playlists are named
  the same way, never after the query (`Win32/ui/PlaylistName.h`). The self-test seeds credential-shaped
  URLs everywhere (and names) and fails if any of it appears in any tool's output.
- **Same gates as a click.** Play and record go through the click's own code — macOS:
  `-playChannel:intoPane:` and the Record button's; Windows: `playChannelInPane` and the Record
  button's body (`toggleRecordInPane`; one exception: a stop asked for before the recorder has started
  is queued behind the start, with the button's glyph, status line and keep-awake updated as its stop
  does) — so the one-connection rule holds for an agent exactly as for the user: the VOD sync stands
  down (on macOS the dead-link sweep too; the Windows sweep does not stand down for any playback, a
  click's included — Win32/BACKLOG.md).
- **No dialogs, no answers on the user's behalf.** Where a click would ask the user first (Windows:
  switching the layout while another pane records — or while its recorder is still closing after a
  stop), the agent's call is refused with a reason instead (`AppControl::layoutBlocked`), and the
  Windows layout switch itself is told never to ask (`applyViewMode(…, askUser = false)`).
- **Logged.** Each call writes `agent: <tool>` to the log — the tool name only, since arguments can
  be the user's searches.

## How it fits together

```
MCP client (Claude Code / Claude Desktop / …)
   │  stdio: one JSON-RPC message per line
   ▼
rabbitears-mcp          mac/src/tools/McpRelay.cpp  (RabbitEars.app/Contents/Helpers)
   │  answers initialize / ping / tools/list itself (same common/mcp tool table as the app)
   │  forwards tools/call; launches the app if needed; reads "agent_control" read-only if not
   ▼  Unix socket <data dir>/mcp.sock, same framing
McpListener             mac/src/app/McpListener.{h,cpp}  — GCD, private serial queue
   │  each line posted to the main queue
   ▼
mcp::Server             common/mcp/McpServer   — JSON-RPC 2.0 / MCP, transport-free
mcp::callTool           common/mcp/McpTools    — the tools, against Database + AppControl
MacAgentControl         mac/src/app/MainWindowController.mm  — AppControl over the controller's own methods
```

On Windows the same chain is `rabbitears-mcp.exe` (`Win32/tools/McpRelay.cpp`, beside `RabbitEars.exe`)
→ the named pipe → `mcppipe::Server` (`Win32/platform/McpPipe`: an accept thread, one I/O thread per
connection) → the UI thread (`WM_APP_MCP`, which carries nothing; the lines wait in the pipe's queue)
→ `mcp::Server` / `mcp::callTool` → `WinAgentControl` (`Win32/ui/AgentControl.cpp`).

- **Why a relay instead of a server inside the app:** every MCP client speaks stdio; a socket or a
  pipe gives per-user access with no token or port; and answering `tools/list` without the app means an agent
  session starting up (in every project, once registered at user scope) never launches a TV app.
- **Why the protocol layer is transport-free:** the relay and the app both run `mcp::Server` from the
  same build, so the relay's tool list cannot drift from what the app executes; and Windows reuses
  it whole.
- **Protocol:** `initialize` (negotiates 2025-11-25, 2025-06-18, 2025-03-26 or 2024-11-05),
  `notifications/initialized`, `ping`, `tools/list`, `tools/call`. Only `tools` is advertised.
  Batches are refused (removed from MCP in 2025-06-18). `tools/call` is accepted before
  `initialize` — the relay forwards calls on a fresh connection without a handshake.
- **Threading:** every tool runs on the UI thread (AppKit's main thread / the Win32 window's thread,
  and the app's `Database` connection). Reads are milliseconds; `search_guide` reloads its channel set
  first (~90 ms on a 410k-channel library, measured on macOS).

## Testing

`RabbitEarsSelfTest` (`ctest`) covers, headlessly: the JSON writer; ISO 8601 parsing/formatting
under a fixed zone; the protocol (negotiation, notifications, unknown tool/method, parse errors,
batches); every tool against a real temporary database and a fake `AppControl`, including the
credential leak check; and `McpListener` over a real socket (framing, owner-only mode, refusing to
steal a live socket, cleanup).

On Windows `RabbitEarsCli --selftest` runs the same JSON, time (under `TZ=EST5EDT`), protocol and tool
checks, plus the Windows wording, the two `AppControl` hooks (`layoutBlocked`, `canWakeToRecord`), and
the named pipe over a real pipe: the name per user and data folder, the DACL (one ACE, the current
user), the same-user comparison (yes to the user's SID, no to SYSTEM's), the integrity check (against
a real Low-integrity child process), two requests in one write answered in order, 20 replies that
back up behind a full pipe still leaving in order, a wake-up that failed retried with the next line, a
drain that a throw ends (with lines left, or on the last one) not stranding the next line, a second
server refused the live name, a line over 1 MiB dropping the connection, `stop()` returning at once with
an idle client and a stalled writer connected, and `stop()` removing the pipe; and the playlist names
(`list_playlists`'s rules above; new names never taking the query). Not covered by a test: a client of
another account (or the relay meeting a foreign server) actually turned away, an elevated relay, the
network rejection, the reuse (and replacement) of an instance a client left at once, the server
stopping itself when its name is taken, and the relay's job-object breakaway against a real MCP client.
`scripts/agent-control-e2e.py` drives the real app through `rabbitears-mcp.exe` in a scratch
`RABBITEARS_DATA_DIR` profile (launch on the first call, playing / error states in split panes,
recording, the refused layout switch, "still stopping" while a stopped recorder closes, guide search →
schedule, series rule, favourites, volume and mute, relaunch after the app closes, no call over 10 s)
and checks that no reply carries a credential, the local address or `http`. The Settings ▸ AI Agents
menu has no test: it is checked by hand.

By hand, against a running app with agent control on:
```sh
printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_status","arguments":{}}}' \
  | /Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp
```
On Windows, in Command Prompt:
```bat
echo {"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_status","arguments":{}}} | "C:\Program Files\RabbitEars\rabbitears-mcp.exe"
```
`RABBITEARS_DATA_DIR` works as everywhere else: the relay looks for the socket or pipe (and the
setting) in that profile, and passes it on when it launches the app.

## Windows

The protocol and tools are `common/mcp`'s. What Windows added there is additive, with macOS's behaviour
as the default: two `AppControl` hooks (`layoutBlocked`, which `set_view` now asks before it changes
anything, and `canWakeToRecord`, which picks the scheduling note), Windows wording under
`#if defined(_WIN32)` (the tool descriptions and the server instructions), and the playlist-name masking
above:

1. **Transport** — `Win32/platform/McpPipe`: the named pipe above. An accept thread keeps a fresh
   instance waiting (`PIPE_UNLIMITED_INSTANCES`, so two agent sessions can connect); each connection
   has its own overlapped-I/O thread, so `stop()` never waits on a client. A complete line goes into
   the pipe's queue and the UI thread is sent `WM_APP_MCP` (carrying nothing, the house rule for
   posted messages); it runs every waiting line through `mcp::Server` and hands each reply back to
   its connection's thread. Replies leave in request order per connection. Framing as on macOS.
2. **`AppControl`** — `Win32/ui/AgentControl.cpp`'s `WinAgentControl` over `AppState`: play =
   `playChannelInPane` (a minimized window is restored without taking the focus); stop = the Stop
   button's body (`stopPanePlayback`); record = the Record button's body for that pane
   (`toggleRecordInPane`, the scheduler's ownership of a pane refused as by the button); layout =
   `applyViewMode`; full screen = `toggleFullscreen`; volume = what a drag of the slider does. Windows
   has no mute button, so mute is volume 0 and unmute restores the earlier level, as on macOS. Error
   and end, which `VlcPlayer` keeps no getter for, are noted per pane from `WM_APP_VLC` (and "asked to
   play" until the new stream says Playing, so a pane never reports the previous stream's state). A
   recorder starts and stops on its pane's worker thread, so for up to 5 s after a call `get_status`
   reports the state the agent asked for until the recorder agrees, as the Record button shows its new
   glyph at once — a start that then fails on the worker still reads as recording until the 5 s run
   out. The two hooks: `layoutBlocked` refuses a layout switch that would stop a recording (the app
   asks the user then) or while a stopped recorder is still closing, and `canWakeToRecord` (the user's
   "Wake this PC to record" on, and not a `RABBITEARS_DATA_DIR` profile) makes the scheduling tools'
   note say Windows wakes the PC — whether the wake task was registered is not checked.
3. **Relay** — `rabbitears-mcp.exe`, built always and installed beside `RabbitEars.exe`. stdin and
   stdout are switched to binary (CRLF translation would corrupt the framing). It launches the app
   only when its single-instance mutex says it is not running (a second copy would bounce off it and
   bring the running window forward), with `CreateProcessW` and `SW_SHOWNOACTIVATE` — the main window
   opens without taking the focus, though a due Terms of Use (first launch, and the first after an
   update) or the one-time support prompt still appears — out of the MCP client's job object when the
   job allows it (`CREATE_BREAKAWAY_FROM_JOB` — a client that kills its job on exit would otherwise take
   the app with it); it inherits the environment, `RABBITEARS_DATA_DIR` included (made absolute first).
4. **Settings ▸ AI Agents** — Allow Agent Control (a Yes/No question, No the default; setting
   `agent_control`; the check mark follows the setting, so it can be turned off even when the pipe
   failed to start) and Copy Claude Code Setup Command (the `claude mcp add` line, with
   `-e "RABBITEARS_DATA_DIR=<absolute folder>"` after the server name in a profile).
