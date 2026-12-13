// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/AgentControl.h"

#include <windows.h>
#include <commctrl.h>  // TBM_* (the volume slider)

#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <string>

#include "core/Strings.h"
#include "mcp/AppControl.h"
#include "mcp/McpServer.h"
#include "mcp/McpTools.h"
#include "platform/Encoding.h"
#include "platform/Log.h"
#include "platform/McpPipe.h"
#include "platform/Profile.h"  // isSideProfile — a profile never wakes the PC (syncWakeFromSchedules)
#include "ui/MainWindowInternal.h"
#include "ui/Tr.h"
#include "version.h"  // RE_VERSION_FULL_W

namespace rabbitears::mw {

namespace {

using mcp::PaneState;
using mcp::ViewLayout;

ViewMode toMode(ViewLayout l) {
    return l == ViewLayout::Split ? ViewMode::Split : l == ViewLayout::Pip ? ViewMode::Pip : ViewMode::Single;
}

// The running app as the agent tools (common/mcp/McpTools) see it. Every action calls what the matching
// click calls; nothing here talks to libVLC directly, and nothing opens a dialog.
class WinAgentControl final : public mcp::AppControl {
public:
    explicit WinAgentControl(AppState* st) : st_(st) {}

    Database* database() override { return st_->db.isOpen() ? &st_->db : nullptr; }

    mcp::AppStatus status() override {
        mcp::AppStatus s;
        s.layout = st_->viewMode == ViewMode::Split ? ViewLayout::Split
                 : st_->viewMode == ViewMode::Pip   ? ViewLayout::Pip
                                                    : ViewLayout::Single;
        s.fullscreen = st_->fullscreen;
        s.volume = volume();
        s.muted = s.volume == 0;  // Windows has no mute button: the agent's mute is volume 0 (setMuted)
        for (int i = 0; i < static_cast<int>(st_->panes.size()); ++i) {
            VideoPane& p = *st_->panes[static_cast<size_t>(i)];
            mcp::PaneInfo pi;
            pi.index = i;
            pi.active = i == st_->active;
            const bool loaded = paneHasStream(p);
            pi.catchup = p.catchup;
            pi.channelId = p.catchup ? 0 : p.nowPlayingId;  // a catch-up programme is not a channel
            if (loaded) pi.title = p.nowPlayingName;
            if (!loaded) pi.state = PaneState::Idle;
            else if (p.lastEvent == PaneEvent::Requested) pi.state = PaneState::Opening;  // isPlaying may be the old stream's
            else if (p.lastEvent == PaneEvent::Error) pi.state = PaneState::Error;
            else if (p.lastEvent == PaneEvent::Ended) pi.state = PaneState::Ended;
            else if (p.lastEvent == PaneEvent::Paused) pi.state = PaneState::Paused;
            else if (p.player.isPlaying()) pi.state = PaneState::Playing;
            else pi.state = PaneState::Opening;  // asked to play, not playing yet
            pi.recording = recording(i, &pi.recordingFile);
            s.panes.push_back(std::move(pi));
        }
        return s;
    }

    std::string playChannel(const Channel& c, int pane) override {
        if (!validPane(pane)) return kNoSuchPane;
        // Asked to play: show the window if it is minimized — without taking the focus from the user.
        if (IsIconic(st_->hwnd)) ShowWindow(st_->hwnd, SW_SHOWNOACTIVATE);
        playChannelInPane(st_, c, pane);
        return {};
    }

    std::string stopPane(int pane) override {
        if (!validPane(pane)) return kNoSuchPane;
        stopPanePlayback(st_, pane);  // the Stop button's body (its recording, as with the button, goes on)
        return {};
    }

    void setVolume(int v) override {
        // What a drag of the slider does (WM_HSCROLL): the slider, then the active pane's player.
        SendMessageW(st_->volBar, TBM_SETPOS, TRUE, v);
        st_->ap().player.setVolume(v);
    }

    void setMuted(bool muted) override {
        // VlcPlayer::setMuted is per-pane audio ROUTING (only the active pane is audible) — not a mute.
        // As on mac: mute is volume 0, and unmute restores the level from before it.
        const int now = volume();
        if (muted == (now == 0)) return;
        if (muted) {
            preMute_ = now;
            setVolume(0);
        } else {
            setVolume(preMute_ > 0 ? preMute_ : 100);
        }
    }

    std::string layoutBlocked(ViewLayout layout) override {
        if (toMode(layout) == st_->viewMode) return {};
        // applyViewMode tears down every pane but pane 0, and when one of them is recording it asks the
        // USER first. An agent never answers that question for them.
        int busy = 0, stopping = 0, scheduled = 0;
        for (size_t i = 1; i < st_->panes.size(); ++i) {
            if (st_->activeScheduleId != 0 && st_->schedulePane == static_cast<int>(i)) {
                ++scheduled;  // the scheduler's pane, its recorder started or not yet
            } else if (recording(static_cast<int>(i), nullptr)) {
                ++busy;
            } else if (st_->panes[i]->player.isRecording()) {
                ++stopping;  // a stop was asked for (status already says so) but the recorder is still running
            }
        }
        if (scheduled > 0)  // set_recording cannot stop the scheduler's recording; only the user should
            return "Switching the layout would stop a scheduled recording in another pane. It stops by itself when "
                   "its programme ends; until then, ask the user whether to switch the layout themselves.";
        if (busy > 0)
            return std::string("Switching the layout would stop the recording in ") +
                   (busy == 1 ? "another pane" : std::to_string(busy) + " other panes") +
                   ". Stop it first with set_recording, or ask the user to switch the layout themselves.";
        if (stopping > 0) return "RabbitEars is still stopping a recording in another pane. Try again in a moment.";
        return {};
    }

    void setLayout(ViewLayout layout) override {
        if (!layoutBlocked(layout).empty()) return;
        // askUser false: should a recorder start between the check above and applyViewMode's own, the switch is
        // refused (the layout stays as it was, which the reply reports) rather than a dialog opening mid-call.
        if (toMode(layout) != st_->viewMode) applyViewMode(st_, toMode(layout), /*askUser=*/false);
    }

    void setFullscreen(bool on) override {
        if (on == st_->fullscreen) return;
        if (on) {
            // toggleFullscreen keeps the window's placement to return to: never a minimized one.
            if (IsIconic(st_->hwnd)) ShowWindow(st_->hwnd, SW_SHOWNOACTIVATE);
            if (st_->videoOnly) toggleVideoOnly(st_);  // the two modes are exclusive (the view menu's rule)
        }
        toggleFullscreen(st_);
    }

    std::string setRecording(int pane, bool on) override {
        if (!validPane(pane)) return kNoSuchPane;
        VideoPane& p = *st_->panes[static_cast<size_t>(pane)];
        if (recording(pane, nullptr) == on) return {};
        // The Record button's refusal: the scheduler owns this pane's recorder.
        if (st_->activeScheduleId != 0 && st_->schedulePane == pane)
            return "A scheduled recording is using that pane's recorder. It stops by itself when its programme "
                   "ends; the user can manage it in Scheduled Recordings.";
        if (on && p.catchup) return "That pane is playing a programme from the catch-up archive, which can't be recorded.";
        if (on && !paneHasStream(p)) return "Nothing is playing in that pane. Play a channel first.";
        if (on && p.player.isRecording())  // a stop asked for a moment ago has not reached the recorder yet
            return "RabbitEars is still stopping the last recording in that pane. Try again in a moment.";
        if (!on && !p.player.isRecording()) {
            // A start this agent asked for has not reached the recorder yet: queue the stop behind it, and
            // do what the Record button's stop does around it (its glyph, the status line, keep-awake).
            const std::wstring file = pane < kMaxLatches ? latch_[pane].file : std::wstring();
            p.player.stopRecording();
            if (pane == st_->active) SetWindowTextW(st_->btnRec, kGlyphRecord);
            if (!file.empty()) setStatus(st_, trf(i18n::StringId::StatusRecordingSaved, {file}));
            syncKeepAwake(st_);
            if (pane < kMaxLatches) latch_[pane] = {&p.player, false, L"", GetTickCount64() + kLatchMs};
            return {};
        }
        const std::wstring file = toggleRecordInPane(st_, pane);  // the Record button's body, for this pane
        if (on && file.empty()) return "RabbitEars couldn't start the recording.";
        if (pane < kMaxLatches) latch_[pane] = {&p.player, on, file, GetTickCount64() + kLatchMs};
        return {};
    }

    std::wstring recordingFormat() override { return st_->recFormat.empty() ? std::wstring(L"ts") : st_->recFormat; }

    // Wake-to-record (platform/WakeScheduler): the user's setting, and never from a side profile.
    bool canWakeToRecord() override { return st_->wakeToRecord && !isSideProfile(); }

    // Re-run what the grid shows (a search, or the nav view) so the ★ column and the Favourites view
    // read the new star.
    void favouritesChanged() override { applySearch(st_); }

    // What the TV Guide's "Schedule recording" does after its save (scheduleFromGuide), minus the dialog.
    void schedulesChanged() override {
        onSchedulerTick(st_);
        syncWakeFromSchedules(st_);
    }

    // What "Record series" does after its save (recordSeriesFromGuide), minus the dialog.
    int rulesChanged() override {
        const int queued = expandRecordingRules(st_, /*force=*/true);
        syncWakeFromSchedules(st_);
        onSchedulerTick(st_);
        return queued;
    }

private:
    static constexpr const char* kNoSuchPane = "There is no such pane in the current layout.";
    // VlcPlayer starts and stops a recorder on its worker thread, so isRecording() catches up a moment
    // after the call. Until it does — or this long passes — status reports what the agent asked for, as the
    // Record button shows its new glyph at once.
    static constexpr ULONGLONG kLatchMs = 5000;
    struct Latch {
        const VlcPlayer* player = nullptr;  // the pane's player when asked (a pane can be replaced)
        bool             want = false;
        std::wstring     file;
        ULONGLONG        until = 0;
    };

    bool validPane(int pane) const { return pane >= 0 && pane < static_cast<int>(st_->panes.size()); }
    int volume() const { return static_cast<int>(SendMessageW(st_->volBar, TBM_GETPOS, 0, 0)); }

    // Is pane `i` recording — or, within the latch, about to be?
    bool recording(int i, std::wstring* file) {
        const VlcPlayer& player = st_->panes[static_cast<size_t>(i)]->player;
        bool rec = player.isRecording();
        std::wstring f = rec ? player.recordingFile() : std::wstring();
        if (i < kMaxLatches) {
            Latch& l = latch_[i];
            if (l.player == &player && GetTickCount64() < l.until) {
                if (rec == l.want) {
                    l.until = 0;  // the recorder agrees: the latch is done
                } else {
                    rec = l.want;
                    f = l.want ? l.file : std::wstring();
                }
            }
        }
        if (file) *file = rec ? f : std::wstring();
        return rec;
    }

    static constexpr int kMaxLatches = 4;  // Split's four panes: the most any layout has
    AppState* st_;
    int       preMute_ = 0;
    Latch     latch_[kMaxLatches];
};

}  // namespace

// The pipe, the protocol and the AppControl — made the first time agent control is turned on and kept
// for the app's lifetime (the pipe itself is started and stopped).
struct AgentHost {
    explicit AgentHost(AppState* st)
        : app(st),
          server(mcp::toolSpecs(),
                 [this](const std::string& name, const JsonValue& args) { return mcp::callTool(app, name, args); },
                 mcp::serverInfo(utf8FromWide(RE_VERSION_FULL_W))) {}
    WinAgentControl  app;
    mcp::Server      server;
    mcppipe::Server  pipe;
};

namespace {

bool startAgentControl(AppState* st) {
    if (!st->db.isOpen()) return false;
    if (agentControlOn(st)) return true;
    if (!st->agent) st->agent = std::make_shared<AgentHost>(st);
    const HWND hwnd = st->hwnd;
    std::string err;
    // The I/O threads only ever post a message that carries nothing; the lines wait in the pipe's queue.
    if (!st->agent->pipe.start(mcppipe::defaultPipeName(),
                               [hwnd] { return PostMessageW(hwnd, WM_APP_MCP, 0, 0) != FALSE; }, &err)) {
        diag::warn(L"agent control: could not start: " + wideFromUtf8(err));
        setStatus(st, trf(i18n::StringId::StatusAgentControlFailed, {wideFromUtf8(err)}));
        return false;
    }
    diag::info(L"agent control: listening");
    return true;
}

}  // namespace

bool agentControlOn(const AppState* st) { return st->agent && st->agent->pipe.running(); }

bool agentControlWanted(AppState* st) {
    if (!st->db.isOpen()) return false;
    const auto v = st->db.getSetting(L"agent_control");
    return v && *v == L"1";
}

void startAgentControlIfEnabled(AppState* st) {
    if (!st->db.isOpen()) return;
    if (const auto v = st->db.getSetting(L"agent_control"); v && *v == L"1") startAgentControl(st);
}

void stopAgentControl(AppState* st) {
    if (!st->agent) return;
    const bool was = agentControlOn(st);
    st->agent->pipe.stop();  // also after the pipe stopped itself (it lost its name): join what is left
    if (was) diag::info(L"agent control: stopped");
}

void onAgentMessage(AppState* st) {
    if (!st->agent) return;
    AgentHost* host = st->agent.get();
    // mcp::Server answers a failing tool with an error; only something like bad_alloc gets here. Never let it
    // out of the window procedure — the pipe announces any line still waiting, and the next message runs it.
    try {
        host->pipe.drain([host](const std::string& line) { return host->server.handle(line); });
    } catch (const std::exception& e) {
        diag::error(L"agent control: a call failed: " + wideFromUtf8(e.what()));
    } catch (...) {
        diag::error(L"agent control: a call failed");
    }
}

void onToggleAgentControl(AppState* st) {
    if (!st->db.isOpen()) return;  // (the menu item is greyed then)
    if (agentControlWanted(st) || agentControlOn(st)) {
        // The setting first: a relay that finds the pipe gone then reads "off", never "on" (and launches us).
        st->db.setSetting(L"agent_control", L"0");
        stopAgentControl(st);
        setStatus(st, tr(i18n::StringId::StatusAgentControlOff));
        return;
    }
    // What an agent can and cannot do, before it can do anything. No is the default.
    const std::wstring text = tr(i18n::StringId::AgentControlConfirmTitle) + L"\r\n\r\n" +
                              tr(i18n::StringId::AgentControlConfirmBodyWin);
    if (MessageBoxW(st->hwnd, text.c_str(), tr(i18n::StringId::AppName).c_str(),
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
        return;
    if (startAgentControl(st)) {
        st->db.setSetting(L"agent_control", L"1");
        setStatus(st, tr(i18n::StringId::StatusAgentControlOn));
    }
}

void onCopyAgentSetup(AppState* st) {
    // The relay sits beside RabbitEars.exe (the installer puts it there; so does the build).
    wchar_t self[4 * MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    const std::wstring relay = (std::filesystem::path(std::wstring(self, n)).parent_path() / L"rabbitears-mcp.exe").wstring();
    // User scope: every project. The name before -e: `-e` takes several values, so after it a bare word
    // would be read as one more. Double quotes work in PowerShell, Command Prompt and Git Bash alike.
    std::wstring cmd = L"claude mcp add --scope user rabbitears";
    if (isSideProfile()) {
        // A development profile: the relay must look in the same folder. Absolute (the agent's client runs
        // the relay from a folder of its own), and with no trailing separator — `\"` would end the quotes.
        std::error_code ec;
        std::wstring dir = std::filesystem::absolute(profileEnv().dir, ec).wstring();
        if (ec) dir = profileEnv().dir;
        while (dir.size() > 3 && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
        if (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir += L'.';  // a drive root: C:\.
        cmd += L" -e \"RABBITEARS_DATA_DIR=" + dir + L"\"";
    }
    cmd += L" -- \"" + relay + L"\"";

    // The memory first: the user's clipboard is emptied only once there is something to put on it.
    const size_t bytes = (cmd.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool copied = false;
    if (mem) {
        if (void* p = GlobalLock(mem)) {
            memcpy(p, cmd.c_str(), bytes);
            GlobalUnlock(mem);
            if (OpenClipboard(st->hwnd)) {
                EmptyClipboard();
                copied = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
                CloseClipboard();
            }
        }
        if (!copied) GlobalFree(mem);  // the clipboard owns it only once SetClipboardData succeeds
    }
    if (copied) setStatus(st, tr(i18n::StringId::StatusAgentSetupCopiedWin));
    else diag::warn(L"agent control: could not put the setup command on the clipboard");
}

}  // namespace rabbitears::mw
