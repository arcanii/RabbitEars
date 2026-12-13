---
name: rabbitears
description: Drive the RabbitEars IPTV player through its MCP server (rabbitears). Use when the user wants to find or watch a TV channel, asks what is on or when a show airs, wants to record or schedule a recording or series, use split screen or picture-in-picture, change the volume, or set up agent control.
---
<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Drop-in skill (SKILL.md format) for any agent host. Design and security: docs/AGENT_CONTROL.md.
     Keep the tool names, arguments and messages here in step with common/mcp/McpTools.cpp, and the
     Windows-only messages with Win32/ui/AgentControl.cpp and Win32/tools/McpRelay.cpp.
     scripts/skills-package.sh packs skills/ as flowapp's flow-rabbitears package for Flow's
     assistant, so skills/ holds skills alone: a README there would be read as one and refused.
     Flow reads a skill only where its description is at most 300 characters. -->

# RabbitEars

RabbitEars is the user's IPTV player: live TV channels from their own playlists, a TV guide,
multi-view (2×2 split, picture-in-picture) and recording. Its MCP server, `rabbitears`, lets you
drive the app the user is watching. It runs on macOS, and on Windows from RabbitEars 0.2.22.

Your host shows the tools with a prefix, e.g. `mcp__rabbitears__play_channel`. This guide uses the
bare names.

## Before anything: is it connected?

- **No `rabbitears` tools in this session:** the server is not registered (in Flow: not added, not
  connected, or its tools still switched off). Give the user the setup steps below; you cannot do
  it for them.
- **A tool returns one of these messages:** relay it in plain words and stop. Don't retry in a loop.
  - "Agent control is turned off…": the user turns it on in RabbitEars under Settings (gear) ▸ AI
    Agents ▸ Allow Agent Control.
  - "RabbitEars hasn't been set up on this computer yet…": they need to open RabbitEars and add a
    playlist first.
  - "…open (or was opened) but is not accepting agent connections yet…": usually the Terms of Use
    dialog is waiting for them (on first launch; on Windows also the first launch after an update). Ask
    them to answer it, then try once more.
- **If RabbitEars is closed but agent control is on,** the first tool call opens it in the
  background. That call can take up to ~30 s; that is normal.

### Setup (tell the user)

1. In RabbitEars: Settings (gear) ▸ AI Agents ▸ **Allow Agent Control**, then **Allow** (macOS) or
   **Yes** (Windows).
2. Settings ▸ AI Agents ▸ **Copy Claude Code Setup Command**, and paste it into Terminal (macOS) or
   PowerShell / Command Prompt (Windows). It runs, on macOS:
   ```sh
   claude mcp add --scope user rabbitears -- '/Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp'
   ```
   and on Windows (the path of the `.exe` beside `RabbitEars.exe`):
   ```bat
   claude mcp add --scope user rabbitears -- "C:\Program Files\RabbitEars\rabbitears-mcp.exe"
   ```
   For Claude Desktop, add the same program to its config — macOS:
   `~/Library/Application Support/Claude/claude_desktop_config.json`, Windows:
   `%APPDATA%\Claude\claude_desktop_config.json`:
   ```json
   { "mcpServers": { "rabbitears": { "command": "/Applications/RabbitEars.app/Contents/Helpers/rabbitears-mcp" } } }
   ```
   (on Windows: `"command": "C:\\Program Files\\RabbitEars\\rabbitears-mcp.exe"`).
   For Flow's assistant, in Flow: Settings ▸ MCP servers ▸ **Add server…**, named `rabbitears`, with
   the same program as its command; then **Connect** it, and under its **Tools**, **All on** (each
   tool is off until it's turned on).
3. Start a new agent session so the tools load (in Flow, they're offered once connected and on).

## Rules that matter

- **Find ids; never guess them.**
  - Every channel tool takes `channel_id`, which comes from `search_channels` (or from a programme's
    `channel.id` in `search_guide`).
  - Use `number` only when the user names a channel number ("put on 101"). That is the user's own
    numbering.
- **Playback is asynchronous.**
  - `play_channel` returns at once. Wait about 3–5 seconds, then check the pane with `get_status`.
  - The pane's state: `opening` (still connecting), `playing` (success), `paused`, `idle`.
  - `error` or `ended` on a live channel means it failed: dead channel, geo-blocked, or the provider
    refused another connection.
  - Report what actually happened, not what you asked for.
- **Provider connections are scarce.**
  - Each playing pane, and each recording, opens its own connection to the user's IPTV provider.
    Many accounts allow only 1 or 2.
  - Before playing a second channel or starting a recording, check `get_status`.
  - If something fails right after you started another stream, the connection limit is the likely
    cause: say so, and offer to stop one.
- **Panes:**
  - Single layout: pane 0.
  - `split`: 0–3.
  - `pip`: 0 is the main picture, 1 is the inset.
  - Only the **active** pane has sound, and it is the default whenever you omit `pane`.
- **Times are ISO 8601 in the user's local time zone, with the offset**, e.g. `2026-12-13T20:00:00+09:00`.
  - Pass `start` / `end` straight back from `search_guide` or `whats_on`; don't recompute them.
  - For a time the user gives ("8 pm tomorrow"), write it as local time, e.g. `2026-12-14T20:00`. No
    offset means local; never convert to UTC.
- **Recordings:**
  - `set_recording` records whatever is playing in a pane, to `~/Movies/RabbitEars` (macOS) or the
    `Videos\RabbitEars` folder (Windows).
  - Stopping playback does NOT stop a recording; use `set_recording` with `recording: false`.
  - When scheduled recordings and series rules run depends on the computer: on macOS only while
    RabbitEars is open and the computer is awake; on Windows, when the user's "Wake this PC to
    record" setting is on, Windows can also wake a sleeping PC and open RabbitEars for it (not from
    shutdown or hibernate, and only while the user is signed in). The `note` in
    `schedule_recording`'s and `add_series_rule`'s result says which applies: pass it on when you
    schedule something.
  - One scheduled recording runs at a time. If `schedule_recording` returns a `warning` about an
    overlap, tell the user one of them will be missed.
- **Series rules need guide data.** `add_series_rule` works only for channels with
  `has_guide: true`. Otherwise use `schedule_recording` with explicit times.
- **Out of reach on purpose:** deleting anything (playlists, scheduled recordings, series rules),
  adding a playlist, and changing settings. Tell the user where to do it in the app.
- **Never ask for stream addresses or provider logins.** The tools never show them, and you never
  need them.

## Recipes

**"Put on BBC One"**
1. `search_channels {query: "BBC One"}`.
2. Pick the channel:
   - Prefer an exact name match.
   - Among variants of the same channel (HD / SD / regional), take HD unless it is `unavailable`.
   - If the matches are different channels, ask which one.
3. `play_channel {channel_id}`, wait ~4 s, then `get_status`.
4. Tell them it's on, and what's on now (`on_now.title`), if anything.

**"What's on tonight on Channel 4?"**
- `search_channels`, then `whats_on {channel_id, hours: <until about midnight>}`.
- If the channel has `has_guide: false`, say it has no guide data.
- An empty `programmes` with a `note` is not "nothing is on": the note says why — the guide data
  (or this channel's listings) ran out, or no guide is loaded — and what the user can do in RabbitEars
  (Refresh Guide, or Set Guide URL). Pass it on.

**"When is Doctor Who on?" / "Record Doctor Who"**
1. `search_guide {query: "Doctor Who"}`. Results are soonest first; `on_now: true` means airing now.
   No results with a `note`: the guide is out of date (or not loaded) — tell the user rather than
   "it isn't on".
2. One airing: `schedule_recording {channel_id: <hit.channel.id>, start: <hit.start>, end: <hit.end>,
   title: <hit.title>}`.
3. Every airing: `add_series_rule {channel_id, title: "Doctor Who"}`. Use `match: "contains"` only
   if the user wants titles that merely contain it.
4. Confirm the time, and pass on the result's `note` (when the recording can run).

**"Record this" / "Stop recording"**
- `get_status`, then `set_recording {recording: true}` for the active pane, and report the `file`.
- To stop: `set_recording {recording: false}`.

**"Show me four channels"**
1. Warn the user if their provider might limit connections.
2. `set_view {layout: "split"}`.
3. `play_channel` into panes 0, 1, 2 and 3.
4. `get_status`, and report any pane that failed.

**"Picture-in-picture with the news"**
- `set_view {layout: "pip"}`, then `play_channel {channel_id, pane: 1}`.

**"Louder" / "Mute"**
- `get_status` to read the volume, then `set_audio {volume: …}` or `set_audio {muted: true}`.
- Unmuting restores the earlier level.

**"Full screen" / "Back to one picture"**
- `set_view {fullscreen: true}` or `set_view {layout: "single"}`.

**"What am I watching?"** — `get_status`.

**"What's scheduled?"** — `list_recordings`. Add `include_past: true` for finished, missed and
failed ones.

**"Star this channel" / "My favourites"**
- `set_favourite {channel_id, favourite: true}`.
- `search_channels {favourites_only: true}`.

**Browsing** — `list_groups`, then `search_channels {group: "<exact name from list_groups>"}`.
`list_playlists` shows the user's playlists and whether each has a guide.

## Tool reference

| Tool | Arguments | Returns |
|---|---|---|
| `get_status` | — | `layout`, `fullscreen`, `volume`, `muted`; `panes[]`: `pane`, `active`, `state`, `channel`, `on_now`, `recording`, `recording_file`; `next_scheduled_recording` |
| `search_channels` | `query`, `group`, `favourites_only`, `limit` (≤100, default 25) — at least one of the first three | `channels[]`, `truncated` |
| `list_groups` | `query`, `limit` | `groups[]`, `total`, `truncated` |
| `list_playlists` | — | `playlists[]`: `id`, `name`, `channel_count`, `enabled`, `has_guide` |
| `whats_on` | `channel_id` or `number`; `hours` (1–48, default 4); `limit` | `channel`, `programmes[]`, `note` (when there is no guide id, or when empty because no guide is loaded or the guide / the channel's listings ran out) |
| `search_guide` | `query` (required); `limit` (≤50) | `programmes[]` (each with its `channel`), `truncated`, `note` (when empty because no guide is loaded or the guide ran out — naming any playlist whose guide is out of date) |
| `list_recordings` | `include_past`, `limit` | `recordings[]` (`status`: pending, recording, done, missed, failed, cancelled, skipped), `series_rules[]` |
| `play_channel` | `channel_id` or `number`; `pane` | `pane`, `channel` |
| `stop_playback` | `pane` | `stopped` |
| `set_audio` | `volume` (0–100) and/or `muted` | `volume`, `muted` |
| `set_view` | `layout` (`single`, `split`, `pip`) and/or `fullscreen` | `layout`, `panes`, `fullscreen` |
| `set_recording` | `recording` (required); `pane` | `recording`, `file` |
| `schedule_recording` | `channel_id` or `number`; `start`, `end` (required); `title` | `scheduled`, optional `warning` |
| `add_series_rule` | `channel_id` or `number`; `title` (required); `match` (`exact` default, `contains`) | `rule`, `recordings_queued` |
| `set_favourite` | `channel_id` or `number`; `favourite` (required) | `channel` |

A **channel** is `{id, name, group, number?, favourite, has_guide, kind?, unavailable?}`:
- `kind` appears only for films (`movie`);
- `unavailable: true` means RabbitEars marked it dead.

A **programme** is `{title, subtitle?, start, end, on_now?, category?, description?}`. In
`search_guide`, `matched_in: "description"` marks a hit on the description only.

## When a tool returns an error

Errors are written to be relayed. Act on them like this:

| Message starts with | Do |
|---|---|
| "No channel has id" / "No channel is numbered" | Search again; the id may be stale or the playlist disabled. |
| "There is no pane N in the … layout" | Check `get_status`. Switch the layout first, or use a valid pane. |
| "Nothing is playing in that pane" | Play a channel there first. |
| "…catch-up archive, which can't be recorded" | Explain; offer to record the live channel instead. |
| "That time has already passed" / "end must be after start" | Fix the times; reread the guide entry. |
| "This channel has no guide ID…" | Use `schedule_recording` with explicit times instead of a series rule. |
| "…could not save… (the database may be busy)" | Retry once, then tell the user. |
| "RabbitEars stopped responding" / "Lost the connection" | The app quit or hung. Retry once; it is relaunched if agent control is on. |
| "Switching the layout would stop the recording…" (Windows) | Tell the user; stop the recording (`set_recording` false) only if they agree, then switch (if it says "still stopping", wait a few seconds first). |
| "Switching the layout would stop a scheduled recording…" (Windows) | Leave it; ask the user whether to switch the layout themselves. |
| "A scheduled recording is using that pane's recorder…" (Windows) | Leave it; it stops when its programme ends. The user manages it in Scheduled Recordings. |
| "RabbitEars is still stopping…" (Windows) | Wait a few seconds and try once more. |
| "RabbitEars' agent connection is held by another program…" (Windows) | Stop; ask the user to restart RabbitEars. |
| "Give …" (a missing argument) | Your call was incomplete; add the argument. |
