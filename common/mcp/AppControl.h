// SPDX-License-Identifier: GPL-3.0-or-later
//
// AppControl — what the agent tools (mcp/McpTools) need from a running RabbitEars, and nothing
// more. Each GUI implements it over its OWN existing actions (mac: MainWindowController's
// -playChannel:intoPane:, -toggleRecord:, …), so an agent's play or record goes down exactly the
// path a click does — including the one-connection rule that stands the VOD sync and the dead-link
// sweep down before anything claims the provider's line. Nothing here touches libVLC directly.
//
// THREADING: every method is called on the app's UI thread (the host marshals there first).
//
// Pane indexes are the app's own: 0 is the main pane; Split has 4, PiP has 2 (1 is the inset).
// The tools resolve "no pane given" to the ACTIVE pane (the one with audio, meters and the record
// button) and check the index against status().panes, so an implementation always gets a valid one.
#pragma once

#include <string>
#include <vector>

#include "models/Channel.h"

namespace rabbitears {

class Database;

namespace mcp {

enum class PaneState { Idle, Opening, Playing, Paused, Ended, Error };
enum class ViewLayout { Single, Split, Pip };

struct PaneInfo {
    int          index = 0;
    bool         active = false;
    long long    channelId = 0;     // 0 = no channel (idle, or a catch-up programme)
    std::wstring title;             // the channel's name, or the programme's for catch-up
    bool         catchup = false;
    PaneState    state = PaneState::Idle;
    bool         recording = false;
    std::wstring recordingFile;     // the file being written, when recording
};

struct AppStatus {
    ViewLayout            layout = ViewLayout::Single;
    bool                  fullscreen = false;
    int                   volume = 0;   // 0..100 (the app mutes by going to 0)
    bool                  muted = false;
    std::vector<PaneInfo> panes;
};

class AppControl {
public:
    virtual ~AppControl() = default;

    // The app's database connection; null when it could not be opened.
    virtual Database* database() = 0;
    // Wall-clock "now" (unix seconds). Virtual so the self-test can pin it.
    virtual long long now();

    virtual AppStatus status() = 0;

    // Actions. Each returns an empty string on success, or a sentence for the agent explaining
    // why it did not happen.
    virtual std::string playChannel(const Channel& c, int pane) = 0;
    virtual std::string stopPane(int pane) = 0;
    virtual void setVolume(int volume) = 0;   // 0..100, already clamped
    virtual void setMuted(bool muted) = 0;
    // Empty when setLayout(layout) can go ahead; otherwise a sentence for the agent saying why it
    // can't — Windows: the switch would stop a recording (Windows rebuilds every pane but pane 0), which the app
    // otherwise asks the USER to confirm, and an agent call never opens a dialog. Asked before every
    // setLayout. Default: it always can.
    virtual std::string layoutBlocked(ViewLayout layout) {
        (void)layout;
        return {};
    }
    virtual void setLayout(ViewLayout layout) = 0;
    virtual void setFullscreen(bool on) = 0;
    virtual std::string setRecording(int pane, bool on) = 0;

    // The container new recordings use ("ts" | "mp4") — the user's Recording ▸ Format choice.
    virtual std::wstring recordingFormat() = 0;
    // Whether a scheduled recording runs even with RabbitEars closed or the computer asleep — Windows'
    // wake-to-record (a task that wakes the PC from sleep and opens RabbitEars shortly before it), when
    // the user has it on. It picks the note the scheduling tools give the agent. Default: no — the app
    // must be open and the computer awake.
    virtual bool canWakeToRecord() { return false; }

    // Notifications after a tool wrote to the database, so the UI and scheduler catch up.
    virtual void favouritesChanged() = 0;  // re-read the channel list (★ column, Favourites filter)
    virtual void schedulesChanged() = 0;   // run the recording scheduler now
    virtual int  rulesChanged() = 0;       // expand series rules now; returns recordings queued
};

}  // namespace mcp
}  // namespace rabbitears
