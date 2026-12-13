// SPDX-License-Identifier: GPL-3.0-or-later
//
// McpServer — the Model Context Protocol (MCP) message layer: JSON-RPC 2.0 in, JSON-RPC 2.0 out,
// one message per call. It is what lets an AI agent (Claude Code, Claude Desktop, any MCP client)
// drive RabbitEars. See docs/AGENT_CONTROL.md for the whole picture.
//
// TRANSPORT-FREE ON PURPOSE. handle() takes one message and returns one reply. The two hosts
// that run it supply the bytes:
//   • the app (mac/src/app/McpListener) — a Unix socket, behind the "Allow Agent Control" setting;
//   • the relay (mac/src/tools/McpRelay) — the stdio process an MCP client launches. It answers
//     initialize / tools/list / ping itself, from the SAME tool table, and forwards only tools/call
//     to the app — so an agent session can start (and list tools) without launching a TV app.
// Both build this from one tree, so the relay's tool list cannot drift from what the app executes.
//
// What it speaks: initialize (version negotiation), notifications/initialized, ping, tools/list,
// tools/call. Nothing else is advertised, so a client has no reason to ask for resources/prompts;
// if it does, it gets Method not found. A message that is not a request (a notification, or a
// response — we never send requests) gets no reply. Batches (JSON arrays) were dropped from MCP in
// 2025-06-18 and are refused.
//
// LENIENT about ordering: tools/call works before initialize. The relay relies on that — it opens
// a fresh socket to the app per connection and forwards a call straight away.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace rabbitears {

class JsonValue;

namespace mcp {

struct ToolSpec {
    const char* name;
    const char* title;
    const char* description;
    const char* inputSchema;  // a JSON Schema object, as JSON text (emitted verbatim)
    bool        readOnly;     // changes nothing
    bool        destructive;  // may undo or overwrite the user's own data
    bool        idempotent;   // repeating it with the same arguments changes nothing more
    bool        openWorld;    // talks to the outside world (the IPTV provider)
};

// A CallToolResult: one text block carrying `payloadJson` (a JSON value, as text).
std::string toolResult(const std::string& payloadJson);
// A CallToolResult with isError set — a failure the AGENT should see and react to (bad channel id,
// nothing playing), as opposed to a protocol error.
std::string toolError(const std::string& message);

// Runs one tool. Returns a CallToolResult object as JSON text (toolResult / toolError). Only
// called for names that are in the server's tool table.
using ToolExecutor = std::function<std::string(const std::string& name, const JsonValue& arguments)>;

struct ServerInfo {
    std::string name;
    std::string version;
    std::string instructions;  // shown to the agent at initialize: how to use the tools
};

// The protocol revisions this server understands, newest first.
const std::vector<std::string>& supportedProtocolVersions();

class Server {
public:
    Server(std::vector<ToolSpec> tools, ToolExecutor exec, ServerInfo info);

    // One JSON-RPC message in, without its newline. Returns the reply (no newline), or an empty
    // string when the message needs none.
    std::string handle(const std::string& message);

    // The revision agreed at initialize; empty until then.
    const std::string& protocolVersion() const { return protocolVersion_; }

    const std::vector<ToolSpec>& tools() const { return tools_; }

private:
    std::string initialize(const JsonValue& params);
    std::string listTools() const;
    const ToolSpec* findTool(const std::string& name) const;

    std::vector<ToolSpec> tools_;
    ToolExecutor          exec_;
    ServerInfo            info_;
    std::string           protocolVersion_;
};

}  // namespace mcp
}  // namespace rabbitears
