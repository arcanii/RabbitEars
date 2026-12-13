// SPDX-License-Identifier: GPL-3.0-or-later
//
// AgentSetup — the "Copy Claude Code Setup Command" line (Settings ▸ AI Agents), decided in plain
// C++ so the self-test can pin it. See docs/AGENT_CONTROL.md.
//
// WHY THE PATH NEEDS DECIDING: the command registers an ABSOLUTE path to the rabbitears-mcp relay,
// and the agent's client runs that path in every later session. The running app's own location is
// only safe to register when it lasts. Two common ways it does not:
//   • run straight from the downloaded disk image — /Volumes/RabbitEars/…, gone once ejected;
//   • run from Downloads (or anywhere) without moving it — macOS App Translocation runs a
//     quarantined app from a randomized, read-only /private/var/folders/…/AppTranslocation/… copy
//     that changes on every launch.
// Both are read-only volumes. In that case point at an installed copy in /Applications or
// ~/Applications if there is one; otherwise copy nothing and ask the user to move the app first —
// a command that stops working tomorrow is worse than none.
#pragma once

#include <functional>
#include <string>

namespace rabbitears::mac {

// The relay path the setup command should register, or "" when there is no lasting copy to point
// at. `runningBundle` is the running RabbitEars.app; `onReadOnlyVolume` whether it sits on one (a
// mounted disk image or a translocation mount); `home` the user's home folder; `isExecutable`
// tests a candidate path (injected so the self-test needs no real install).
std::string agentRelayPathForSetup(const std::string& runningBundle, bool onReadOnlyVolume, const std::string& home,
                                   const std::function<bool(const std::string&)>& isExecutable);

// The full Terminal line: `claude mcp add --scope user [-e RABBITEARS_DATA_DIR='…'] rabbitears -- '<relay>'`.
// Every value is single-quoted for the shell (an embedded ' becomes '\''), so spaces survive.
// `dataDir` empty = no -e (the normal, non-profile case).
std::string agentSetupCommand(const std::string& relayPath, const std::string& dataDir);

}  // namespace rabbitears::mac
