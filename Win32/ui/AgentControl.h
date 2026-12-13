// SPDX-License-Identifier: GPL-3.0-or-later
//
// AgentControl — the app's half of agent control (MCP) on Windows: docs/AGENT_CONTROL.md. An AI agent's
// MCP client launches rabbitears-mcp.exe (Win32/tools/McpRelay.cpp), which connects to the named pipe
// this module serves (platform/McpPipe); each JSON-RPC line runs, on the UI thread, through the shared
// protocol and tools (common/mcp) against an AppControl over AppState — whose every method calls what the
// matching click calls (playChannelInPane, the Stop button's body, the Record button's body,
// applyViewMode, toggleFullscreen, the scheduler), so an agent passes the same gates a user does.
//
// OFF by default ("inert when off", core/FeatureFlags.h): until the user turns on Settings ▸ AI Agents ▸
// Allow Agent Control (setting agent_control = "1"), no pipe and no thread exist. Turning it on asks first;
// turning it off is immediate. An agent call never opens a dialog or a message box — the status line says
// what it did, as the reused functions already set it.
#pragma once

namespace rabbitears::mw {

struct AppState;

// Startup, after the Terms of Use: listen if the user left agent control on.
void startAgentControlIfEnabled(AppState* st);
// Is the pipe being served?
bool agentControlOn(const AppState* st);
// Did the user turn it on (setting agent_control = "1")? The menu's check mark: on even when the pipe failed
// to start (the status line said why), so that it can still be turned off.
bool agentControlWanted(AppState* st);
// Settings ▸ AI Agents ▸ Allow Agent Control — on (after a Yes/No confirmation) or off.
void onToggleAgentControl(AppState* st);
// Settings ▸ AI Agents ▸ Copy Claude Code Setup Command — the `claude mcp add` line, to the clipboard.
void onCopyAgentSetup(AppState* st);
// WM_APP_MCP: run every waiting line (each tool call) on this, the UI, thread.
void onAgentMessage(AppState* st);
// WM_DESTROY (and turning it off): close the pipe and join its threads. Safe when it is not running.
void stopAgentControl(AppState* st);

}  // namespace rabbitears::mw
