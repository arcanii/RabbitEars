<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Agent control (MCP)

RabbitEars can be driven by an AI agent — Claude Code, Claude Desktop, or any other
[Model Context Protocol](https://modelcontextprotocol.io) client. The agent can find channels,
read the TV guide, play, switch layouts, record and schedule recordings, through the same code
paths a click takes.

**For agents:** [`AGENT_SKILL.md`](AGENT_SKILL.md) is a drop-in skill (SKILL.md format) on how to
use the tools well — recipes, the connection-limit and timing rules, and what to do with each error.

**Status:** macOS. The protocol and tool layer (`common/mcp`) is shared; Windows needs only its
own transport (a named pipe) and an `AppControl` over `AppState` — see [Windows](#windows) below.

## For users

1. In RabbitEars: **Settings ⚙ ▸ AI Agents ▸ Allow Agent Control**. A sheet explains what an
   agent can and cannot do; choose **Allow**. It stays on across launches until you turn it off.
2. **Settings ⚙ ▸ AI Agents ▸ Copy Claude Code Setup Command**, then paste it into Terminal.
   RabbitEars must be installed (in Applications) for this: run from the disk image or from
   Downloads, macOS runs it from a temporary location, so the command points at an installed copy
   instead, or — if there is none — copies nothing and asks you to move the app first. It looks like:
   ```sh
   claude mcp add --scope user rabbitears -- '/Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp'
   ```
3. Ask your agent things like *"what's on BBC One tonight?"*, *"put the news on in split view"*,
   *"record every episode of Doctor Who"*.

**Claude Desktop** — add this to `~/Library/Application Support/Claude/claude_desktop_config.json`:
```json
{
  "mcpServers": {
    "rabbitears": { "command": "/Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp" }
  }
}
```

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
| `set_recording` | Record now in a pane (to `~/Movies/RabbitEars`). |
| `schedule_recording` | A channel between two times (ISO 8601, local time unless an offset is given). |
| `add_series_rule` | Every airing of a title on a channel. |
| `set_favourite` | Star / unstar. |

**Deliberately not available:** deleting anything (playlists, schedules, rules), adding a
playlist (the app would fetch an address the agent chose), and changing settings.

## Security model

- **Off by default.** Until the user turns it on, no socket exists (the "inert when off" rule of
  `core/FeatureFlags.h`). Turning it on asks first.
- **Local, same user only.** The app listens on a Unix socket, `mcp.sock`, beside its database
  (`~/Library/Application Support/RabbitEars/`, inside the user's 0700 `~/Library`). The socket is
  mode 0600, and every peer's uid is checked with `getpeereid()`. There is no TCP port: no web
  page, no other machine and no other user account can reach it.
- **No credentials leave the app.** Xtream providers put the account's username and password in
  every stream, playlist, logo and guide URL (`platform/UrlRedact.h`). No tool output carries any
  URL: channels are identified by id, and `writeChannel()` in `common/mcp/McpTools.cpp` is the one
  allow-listed way a channel reaches a result. The self-test seeds credential-shaped URLs
  everywhere and fails if any of it appears in any tool's output.
- **Same gates as a click.** Play and record go through `-playChannel:intoPane:` and the Record
  button's own code, so the one-connection rule (VOD sync and the dead-link sweep stand down) holds
  for an agent exactly as for the user.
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

- **Why a relay instead of a server inside the app:** every MCP client speaks stdio; a socket gives
  per-user access with no token or port; and answering `tools/list` without the app means an agent
  session starting up (in every project, once registered at user scope) never launches a TV app.
- **Why the protocol layer is transport-free:** the relay and the app both run `mcp::Server` from the
  same build, so the relay's tool list cannot drift from what the app executes; and Windows reuses
  it whole.
- **Protocol:** `initialize` (negotiates 2025-11-25, 2025-06-18, 2025-03-26 or 2024-11-05),
  `notifications/initialized`, `ping`, `tools/list`, `tools/call`. Only `tools` is advertised.
  Batches are refused (removed from MCP in 2025-06-18). `tools/call` is accepted before
  `initialize` — the relay forwards calls on a fresh socket without a handshake.
- **Threading:** every tool runs on the main thread (AppKit, and the app's `Database` connection).
  Reads are milliseconds; `search_guide` reloads its channel set first (~90 ms on a 410k-channel library).

## Testing

`RabbitEarsSelfTest` (`ctest`) covers, headlessly: the JSON writer; ISO 8601 parsing/formatting
under a fixed zone; the protocol (negotiation, notifications, unknown tool/method, parse errors,
batches); every tool against a real temporary database and a fake `AppControl`, including the
credential leak check; and `McpListener` over a real socket (framing, owner-only mode, refusing to
steal a live socket, cleanup).

By hand, against a running app with agent control on:
```sh
printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"get_status","arguments":{}}}' \
  | /Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp
```
`RABBITEARS_DATA_DIR` works as everywhere else: the relay looks for the socket (and the setting) in
that profile, and passes it on when it launches the app.

## Windows

What is left is platform glue; nothing in `common/mcp` changes:

1. A transport: a named pipe (`\\.\pipe\RabbitEars-mcp-<user SID>`) with a DACL for the current
   user only, read on a worker thread, each line posted to the UI thread (`WM_APP + 13` is the next
   free id) and the reply written back.
2. An `AppControl` over `AppState` — `playChannelInPane`, `onToggleRecord`, `applyViewMode`,
   `toggleFullscreen`, `expandRecordingRules`, … (`Win32/ui/MainWindowInternal.h`).
3. A `rabbitears-mcp.exe` relay (the same logic as `McpRelay.cpp`, launching via `ShellExecute`),
   installed next to `RabbitEars.exe`.
4. The Settings toggle (the strings are already in the shared catalog), and a twin of the
   self-test block in `RabbitEarsCli --selftest`.
