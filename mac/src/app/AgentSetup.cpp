// SPDX-License-Identifier: GPL-3.0-or-later
#include "AgentSetup.h"

namespace rabbitears::mac {

namespace {

constexpr const char* kRelayInBundle = "/Contents/Helpers/rabbitears-mcp";

std::string shellQuote(const std::string& s) {
    std::string q = "'";
    for (const char c : s) {
        if (c == '\'') q += "'\\''";
        else q += c;
    }
    return q + "'";
}

}  // namespace

std::string agentRelayPathForSetup(const std::string& runningBundle, bool onReadOnlyVolume, const std::string& home,
                                   const std::function<bool(const std::string&)>& isExecutable) {
    const bool translocated = runningBundle.find("/AppTranslocation/") != std::string::npos;
    if (!runningBundle.empty() && !onReadOnlyVolume && !translocated) return runningBundle + kRelayInBundle;
    // The running copy will not last: fall back to an installed one, system-wide first.
    std::string candidates[] = {"/Applications/RabbitEars.app", home.empty() ? "" : home + "/Applications/RabbitEars.app"};
    for (const std::string& app : candidates) {
        if (app.empty() || app == runningBundle) continue;
        const std::string relay = app + kRelayInBundle;
        if (isExecutable(relay)) return relay;
    }
    return {};
}

std::string agentSetupCommand(const std::string& relayPath, const std::string& dataDir) {
    std::string cmd = "claude mcp add --scope user";
    if (!dataDir.empty()) cmd += " -e RABBITEARS_DATA_DIR=" + shellQuote(dataDir);
    cmd += " rabbitears -- " + shellQuote(relayPath);
    return cmd;
}

}  // namespace rabbitears::mac
