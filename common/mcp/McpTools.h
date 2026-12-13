// SPDX-License-Identifier: GPL-3.0-or-later
//
// McpTools — the agent's verbs: the tool table an MCP client lists, and the code that runs each
// one against an AppControl (the running app) and its Database.
//
// WHAT AN AGENT CAN AND CANNOT DO (docs/AGENT_CONTROL.md has the reasoning):
//   • Read: what is playing, channel search, groups, playlists, the guide, the recording queue.
//   • Act: play / stop, volume and mute, layout and full screen, record now, schedule a recording,
//     add a series rule, star a channel.
//   • Never: delete anything (playlists, schedules, rules), add a playlist (that would make the app
//     fetch an address the agent chose), or change settings.
//
// 🔒 NO OUTPUT EVER CARRIES A STREAM, PLAYLIST, LOGO OR GUIDE URL. An Xtream provider puts the
// account's username and password in all of them (platform/UrlRedact.h), and a tool result goes
// into an AI conversation the user may share. Channels are named by id. The self-test pins this
// with a credential-shaped URL that must not appear in any tool's output.
#pragma once

#include <string>
#include <vector>

#include "mcp/McpServer.h"

namespace rabbitears {

class JsonValue;

namespace mcp {

class AppControl;

// Every tool, in the order tools/list presents them.
const std::vector<ToolSpec>& toolSpecs();

// Run tool `name` against `app`. Returns a CallToolResult (toolResult / toolError) as JSON text.
// A failure the agent can act on — a bad argument, an unknown channel, no database — comes back as
// a toolError, never an exception.
std::string callTool(AppControl& app, const std::string& name, const JsonValue& args);

// Server name + the usage notes an agent reads at initialize.
ServerInfo serverInfo(const std::string& version);

// ---- time, as the tools speak it (exposed for the self-test) -------------------------------------
// ISO 8601 in the user's LOCAL zone, with its offset: "2026-12-13T20:00:00-05:00". Local because the
// agent is talking to the user about their evening; the offset keeps it unambiguous.
std::string formatLocalTime(long long utc);
// Reads "YYYY-MM-DDTHH:MM[:SS[.fff]]" (a space may stand for the T) with an optional "Z" or ±HH:MM /
// ±HHMM / ±HH offset — no offset means the user's local time — or a bare unix-seconds number.
// False on anything else, including an out-of-range field.
bool parseTime(const std::string& text, long long* utc);

}  // namespace mcp
}  // namespace rabbitears
