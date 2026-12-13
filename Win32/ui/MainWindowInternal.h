// SPDX-License-Identifier: GPL-3.0-or-later
// Shared internals for the RabbitEars main window (split across MainWindow*.cpp).
// Holds AppState + the local view/EPG/pane structs, the command/message/timer IDs,
// and the transport glyphs. Everything lives in namespace rabbitears::mw — a NAMED
// namespace (it was anonymous while MainWindow.cpp was one file) so the definitions
// can be split across translation units. Cross-file function prototypes get added
// here as functions move out of MainWindow.cpp.
#pragma once

#include <windows.h>
#include <commctrl.h>  // HTREEITEM (navInsert)

#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio/SpectrumTap.h"   // SpectrumTap (AppState)
#include "core/M3uParser.h"      // M3uDocument (PlaylistResult)
#include "core/RecordingScheduler.h"  // PendingStatusWrites (AppState)
#include "core/Strings.h"        // i18n::StringId (CmdBtn labels)
#include "core/XmltvParser.h"    // Programme (EpgFetch)
#include "db/Database.h"         // Database, Channel
#include "ui/DockLayout.h"       // DockLayout, Panel, DockSide, kPanelCount
#include "ui/MeterTray.h"        // kMeterHeightStd (AppState), the strip's geometry
#include "ui/MeterLabels.h"      // kMeterLabelSlots (AppState) — the labels under the meters
#include "ui/VideoGrid.h"        // ViewMode
#include "ui/VlcEngine.h"        // VlcEngine
#include "ui/VlcPlayer.h"        // VlcPlayer

namespace rabbitears {
namespace mw {

// ---- window classes / messages / timers -----------------------------------
constexpr wchar_t kMainClass[] = L"RabbitEarsMain";
constexpr wchar_t kVideoClass[] = L"ReVideoSurface";
constexpr wchar_t kVoutHostClass[] = L"ReVoutHost";    // per-pane vout-host child (libVLC renders here)
constexpr wchar_t kGripClass[] = L"ReDockGrip";        // drag-to-redock grip child window
constexpr wchar_t kOverlayClass[] = L"ReDropOverlay";  // drop-zone highlight popup
constexpr UINT WM_APP_VLC = WM_APP + 1;
constexpr UINT WM_APP_PLAYLIST_DONE = WM_APP + 2;
constexpr UINT WM_APP_EPG_DONE = WM_APP + 3;  // EPG fetch/parse worker -> UI thread
constexpr UINT WM_APP_EPG_PROGRESS = WM_APP + 4;  // EPG worker progress text (heap wstring*) -> loading box
// A VlcPlayer worker (off the UI thread) that ran out of free vout hosts asks the UI thread to
// create one via SendMessageTimeout(WM_APP_MAKE_VOUT_HOST, wParam=pane HWND, lParam=pane index);
// the handler returns the new host HWND. Window create/size lives on the UI thread (Win32 affinity).
constexpr UINT WM_APP_MAKE_VOUT_HOST = WM_APP + 5;
// Dead-link sweep (beta) worker -> UI thread. +6/+7 were the next free ids (WM_APP+10 is taken by
// ChannelGridControl). PROGRESS carries (done, total); DONE carries (deadFound, rowsWritten).
constexpr UINT WM_APP_DEADLINK_PROGRESS = WM_APP + 6;
constexpr UINT WM_APP_DEADLINK_DONE = WM_APP + 7;
// Xtream VOD sync worker -> UI thread. +8/+9 were the next free ids (WM_APP+10 is ChannelGrid-
// Control's logo-decode notification). PROGRESS carries (kVodPhase*, count); DONE carries nothing
// — the counts are read back with vodSyncReport(), so no allocation can be stranded by a message
// posted to a window that is already tearing down.
constexpr UINT WM_APP_VOD_PROGRESS = WM_APP + 8;
constexpr UINT WM_APP_VOD_DONE = WM_APP + 9;
// Refresh Guide's store worker (ui/EpgStore) -> UI thread: the guide is stored. Carries nothing — the
// result is read back with takeEpgStoreResult(). +11: the next id after ChannelGridControl's +10.
constexpr UINT WM_APP_EPG_STORED = WM_APP + 11;
// Xtream VOD sync worker -> UI thread: a playlist's catch-up flags were just written (before the films,
// which can take minutes more) — re-read them now. Carries nothing.
constexpr UINT WM_APP_VOD_ARCHIVE = WM_APP + 12;
// Agent control (ui/AgentControl): lines from the rabbitears-mcp relay, read by platform/McpPipe's I/O
// threads, are waiting to run on the UI thread. Carries nothing — the lines wait in the pipe's own queue.
// +13: the next id after WM_APP_VOD_ARCHIVE.
constexpr UINT WM_APP_MCP = WM_APP + 13;
constexpr UINT_PTR kSchedulerTimer = 0xA2;    // recording-scheduler tick (~30s; not theme-gated)
constexpr UINT_PTR kSupportPromptTimer = 0xA3;  // ONE-SHOT: the "support RabbitEars" tip prompt
constexpr UINT_PTR kSearchDebounceTimer = 0xA4;  // ONE-SHOT: coalesce a typing burst in the search box
// Long enough that an ordinary typing burst produces ONE query, short enough that it never reads
// as lag after the user stops. Even WITH the kMaxGridRows cap, search runs synchronously on the UI
// thread and cost ~134 ms on the first keystroke of the owner's real 411,149-row library, with a
// measured floor of ~90-100 ms per keystroke thereafter (the LIKE scan; see BACKLOG). So a
// five-letter word was five separate stalls totalling roughly half a second of frozen chrome, and
// is now one. ⚠ This reduces the NUMBER of stalls, not the length of one — that floor needs a
// different index strategy (FTS5 / trigram), not a timer.
constexpr UINT kSearchDebounceMs = 200;

// ---- command ids ----------------------------------------------------------
constexpr int ID_ADD_URL = 2001;
constexpr int ID_OPEN_FILE = 2002;
constexpr int ID_ABOUT = 2003;
constexpr int ID_SETTINGS = 2004;   // command-bar Settings menu
constexpr int ID_FMT_TS = 2005;     // recording format: MPEG-TS
constexpr int ID_FMT_MKV = 2006;    // recording format: Matroska
constexpr int ID_HIDE_DEAD = 2007;  // hide unavailable (dead/geo-blocked) channels
constexpr int ID_CATEGORIES = 2008;  // Categories… include-filter dialog
constexpr int ID_BTN_PLAY = 2010;
constexpr int ID_BTN_STOP = 2011;
constexpr int ID_VOL = 2012;
constexpr int ID_BTN_FULL = 2013;
constexpr int ID_BUFFER = 2014;
constexpr int ID_BUF = 2015;  // buffer-size slider
constexpr int ID_BTN_REC = 2016;
// 2017 is a genuine gap in the transport block (2010..2016 used, 2020 starts the next
// block) — NOT inside any of the computed ranges noted at the bottom of this id list.
constexpr int ID_SEEK = 2017;  // VOD scrub bar (hidden unless the media is seekable)
constexpr int ID_SEARCH = 2020;
constexpr int ID_GRID = 2021;
constexpr int ID_NAV = 2022;
constexpr int ID_METER_SPECTRUM = 2030;  // mini-meter control ids
constexpr int ID_METER_SIGNAL = 2031;
constexpr int ID_METER_BITRATE = 2032;
constexpr int ID_METER_FRAMES = 2033;
// Settings → Meters submenu (photoreal stage A) — 2034..2037, a genuine gap below ID_METERS_SETUP.
constexpr int ID_METER_SIZE_STD = 2034;     // the standard 30-dp tray (checked while the height is 30)
constexpr int ID_METER_SIZE_LARGE = 2035;   // 50 dp
constexpr int ID_METER_SIZE_XLARGE = 2036;  // 72 dp
constexpr int ID_METER_BRIDGE = 2037;       // check: the pop-out meter bridge window (ui/MeterBridge)
constexpr int ID_METER_LABELS = 2038;       // check: each meter's name under it (ui/MeterLabels); in the same gap
constexpr int ID_METER_TANK_DOTS = 2039;    // check: the data-flow tank's dots grow with the meter (BufferMeter.h)
// Settings → AI Agents (agent control, ui/AgentControl) — 2040/2041, from the genuine 2040..2043 gap
// (2034..2039 are the Meters items above; 2044 is ID_METERS_SETUP). 2042/2043 stay free.
constexpr int ID_AGENT_CONTROL = 2040;     // check: Allow Agent Control (setting agent_control)
constexpr int ID_AGENT_COPY_SETUP = 2041;  // Copy Claude Code Setup Command (to the clipboard)
constexpr int ID_METERS_SETUP = 2044;  // Settings → Meters… (opens the full setup dialog)
constexpr int ID_VIDEO_ONLY = 2046;    // Settings → Video only (hide all chrome; dbl-click/Esc restores)
constexpr int ID_EPG_REFRESH = 2047;   // Settings → Refresh Guide (fetch XMLTV for enabled playlists)
constexpr int ID_EPG_GUIDE = 2048;     // Settings → TV Guide (open the timeline guide window)
constexpr int ID_SCHEDULES = 2070;     // Settings → Scheduled Recordings… (recording scheduler manager)
constexpr int ID_VIEW_SINGLE = 2071;   // Settings → View: one pane (classic single-player)
constexpr int ID_VIEW_SPLIT = 2072;    // Settings → View: 2×2 split (multiple simultaneous views)
constexpr int ID_VIEW_PIP = 2073;      // Settings → View: picture-in-picture
constexpr int ID_PIP_ALWAYS_ON_TOP = 2024;  // Settings → View: keep PIP above other apps (2020..2029 gap)
// 0.2.6 batch — allocated from the free 2074..2099 block (NEVER at/above 2100: that's the
// open-ended ID_THEME_SKIN_BASE range, which grows with builtinSkins()).
constexpr int ID_FMT_MP4 = 2074;         // recording format: MP4 (direct mp4 mux; see onToggleRecord)
constexpr int ID_RESUME_LAST = 2075;     // Settings → Resume last channel on launch (toggle)
constexpr int ID_FAV_EXPORT = 2076;      // Settings → Export favourites… (M3U)
constexpr int ID_FAV_IMPORT = 2077;      // Settings → Import favourites… (match by URL, then tvg-id)
constexpr int ID_LAYOUT_SAVE = 2078;     // Settings → Layout → Save layout as…
constexpr int ID_LAYOUT_APPLY_BASE = 2079;   // + saved-layout index (10 ids: 2079..2088)
constexpr int ID_LAYOUT_DELETE_BASE = 2089;  // + saved-layout index (10 ids: 2089..2098)
constexpr int kMaxSavedLayouts = 10;         // both ranges above hold exactly this many
#ifdef RABBITEARS_THEME_ENGINE
constexpr int ID_THEME_SYSTEM = 2045;     // Settings → Theme: "Follow System"
constexpr int ID_THEME_SKIN_BASE = 2100;  // + builtinSkins() index (registry-driven; above ID_DOCK_BASE)
#endif
constexpr int ID_LAYOUT_RESET = 2050;  // Settings → Layout
constexpr int ID_DOCK_BASE = 2051;     // + panel*4 + side  (12 ids: 2051..2062)
// 0.2.7 (Recording Phase 3) — from the free 2063..2069 gap (2074..2098 went to the 0.2.6 batch).
constexpr int ID_WAKE_RECORD = 2063;   // Settings → Wake this PC to record (Task Scheduler)
constexpr int ID_RULES = 2064;         // Settings → Recording Rules… (series rules manager)
constexpr int ID_WAKE_RUN_NOW = 2065;  // Settings → Run wake task now (fires --scheduled-wake)
constexpr int ID_LANG_SYSTEM = 2066;   // Settings → Language → System default (ui_language="system")
constexpr int ID_LANG_EN = 2067;       // Settings → Language → English ("en")
constexpr int ID_LANG_JA = 2068;       // Settings → Language → 日本語 ("ja")
constexpr int ID_LANG_ZH_HANT = 2069;  // Settings → Language → 繁體中文 ("zh-Hant") — last free slot below the 0.2.6 block
// 2049 is a genuine single-id gap (between ID_EPG_GUIDE 2048 and ID_LAYOUT_RESET 2050). NOTE: do NOT
// reuse 2052..2062 — those are the COMPUTED ID_DOCK_BASE range (2051 + panel*4 + side), which a
// literal-id grep does NOT surface; 2062 there collided with "move channels to bottom", so selecting
// this item fired a dock command instead of switching language.
constexpr int ID_LANG_ZH_HK = 2049;    // Settings → Language → 繁體中文（香港） ("zh-HK")
// NB pick ids from a genuine gap: the COMPUTED ranges (ID_DOCK_BASE 2051..2062,
// ID_LAYOUT_APPLY_BASE 2079..2088, ID_LAYOUT_DELETE_BASE 2089..2098, ID_THEME_SKIN_BASE 2100+)
// have no literal "= 20xx" to grep for. 2023 is inside the free 2020..2029 block.
constexpr int ID_DEADLINK_SWEEP = 2025;   // Settings → Channels → Check for dead links
constexpr int ID_DEADLINK_CLEAR = 2026;   // Settings → Channels → Clear dead-link results (its undo)
constexpr int ID_SYSTEM_SETTINGS = 2023;  // Settings → System… (logging level + beta features)
// 2027 is a genuine gap: the 2020..2029 block runs 2020,2021,2022,2023,2024,2025,2026 and stops,
// and it is nowhere near ID_DOCK_BASE (2051..2062) or either ID_LAYOUT_*_BASE range.
constexpr int ID_VOD_SYNC = 2027;  // Settings → Channels → Sync movies from provider (Xtream VOD)
// 2028/2029 close out the 2020..2029 block (2020..2027 used above); clear of every computed
// range (ID_DOCK_BASE 2051+, ID_LAYOUT_*_BASE 2079+, ID_THEME_SKIN_BASE 2100+).
constexpr int ID_SEEK_BACK = 2028;  // scrub bar: skip back kSeekStepMs
constexpr int ID_SEEK_FWD = 2029;   // scrub bar: skip forward kSeekStepMs
#ifdef RABBITEARS_THEME_ENGINE
constexpr UINT_PTR kSkinAnimTimer = 0xA1;  // ~60fps repaint of the GPU transport-strip underglow
#endif

// ---- transport glyphs (Segoe MDL2) ----------------------------------------
// Segoe MDL2 Assets transport glyphs — rendered with the MDL2 glyph font on the
// square transport buttons. Play/Pause and Record/Stop-rec swap with state.
constexpr wchar_t kGlyphPlay[] = L"";
constexpr wchar_t kGlyphPause[] = L"";
constexpr wchar_t kGlyphStop[] = L"";
constexpr wchar_t kGlyphRecord[] = L"";
constexpr wchar_t kGlyphFull[] = L"";
// Skip back / skip forward for the VOD (and live-rewind) scrub bar. Segoe MDL2 "Previous"
// (E100) and "Next" (E101) — the standard transport skip pair, beside Play/Pause/Stop above.
constexpr wchar_t kGlyphSkipBack[] = L"";
constexpr wchar_t kGlyphSkipFwd[] = L"";
// How far one press moves. 10 s rather than 30: the same buttons serve VOD (hours long) and a
// live HLS rewind window, which on the owner's provider measured only 36-60 s — a 30 s jump
// there would cross half the window at a time. Coarse seeking is what the scrub bar is for.
constexpr long long kSeekStepMs = 10000;

// ---- buffer-slider bounds + local view/EPG/pane types ---------------------
// Buffer (network-caching) slider bounds in ms, snapped to kBufStepMs. This is the
// receive->show latency the user trades for smoothness on flaky streams.
constexpr int kBufMinMs = 500, kBufMaxMs = 8000, kBufStepMs = 250;

// Scrub-bar resolution. The trackbar is a fixed 0..kSeekTicks and the media length is
// mapped onto it, so a length that arrives late (or is revised mid-stream, which adaptive
// streams do) never re-ranges the control under the user's thumb. 1000 ticks is ~7 s of
// granularity on a 2-hour film — finer than the thumb can be placed at any sane width.
constexpr int kSeekTicks = 1000;

// Movies / MovieGroup are the VOD half of the tree, deliberately a SEPARATE namespace from
// Group: `Database::listGroups()` is live-only and `moviesByGroup()` is kind-scoped, so a VOD
// category that happens to share a live group's name cannot pull 43,599 films into a live view.
//
// `Movies` is the root itself and — like `Guide` — loads NO grid channels. That is a decision,
// not an omission: `allMovies()` on the owner's real library is 43,599 rows (77 ms measured,
// Win32/docs/XTREAM_VOD.md), and a 44k-row grid is not something anyone browses. The root's
// content IS its category list; picking one lands on `MovieGroup`, which is 2.4 ms.
// Most rows the channel grid will hold. The cap exists because loadForFilter and the search
// box both materialise their result set on the UI thread: on a real 411,149-row library that
// was 1,522 ms for All Channels and 1,626 ms PER KEYSTROKE for search. The cost curve is
// almost flat below ~20,000 (LIMIT 500 = 99 ms, 5,000 = 116 ms, 20,000 = 162 ms) because a
// LIMIT lets SQLite use a bounded sorter and stop materialising rows, so the cap is set
// generously rather than tightly — 5,000 costs 17 ms more than 500 and is 13x faster than
// unlimited. A user cannot meaningfully scroll past it; they narrow with search or a group.
constexpr int kMaxGridRows = 5000;

enum class ViewKind { All, Favourites, Group, Country, Playlist, Guide, Movies, MovieGroup };
struct ViewFilter {
    ViewKind     kind = ViewKind::All;
    std::wstring group;    // group_title when kind == Group; VOD category when kind == MovieGroup
    long long    playlistId = 0;
    std::wstring country;  // ISO code when kind == Country
};

// Segoe MDL2 Assets "Setting" gear glyph — the command-bar Settings button is an icon now (mac
// parity). Symbol role, so it is exempt from the Japanese font swap and never becomes tofu.
constexpr wchar_t kGlyphSettings[] = L"";

struct CmdBtn {
    int            id;
    i18n::StringId label;  // localized text label (ignored when `glyph` is set)
    const wchar_t* glyph;  // non-null => draw this MDL2 glyph (square button) instead of the label
    bool           accent;
};
constexpr CmdBtn kCmdBtns[] = {
    {ID_ADD_URL, i18n::StringId::CmdAddPlaylist, nullptr, true},
    {ID_SETTINGS, i18n::StringId::Count, kGlyphSettings, false},  // gear icon; label unused
};
struct PlaylistResult {
    bool         ok = false;
    std::wstring error;
    std::wstring name;
    std::wstring source;
    bool         isUrl = true;
    M3uDocument  doc;
    int          parsed = 0;    // channels the parser produced
    int          imported = 0;  // rows inserted/updated in the DB
    int          groups = 0;    // distinct non-empty group titles in this import
};

// EPG (Refresh Guide) — one enabled playlist that carries an XMLTV URL, the fetch
// worker's per-playlist outcome, and the batch posted back to the UI thread. Fetch +
// parse run on one worker; the DB write runs on another with its own connection
// (ui/EpgStore), which fills in the store's half of these before the UI thread sees them again.
struct EpgTarget {
    long long    id = 0;
    std::wstring name;
    std::wstring url;
};
struct EpgFetch {
    long long              playlistId = 0;
    std::wstring           name;
    std::wstring           error;       // empty on success
    std::vector<Programme> programmes;  // parsed rows (empty on failure; freed once stored)
    // Where the worker's time went; finishEpgRefresh logs it (beside the store's own time) for a
    // successful fetch, and the download time for a failed one.
    long long              downloadMs = 0, gunzipMs = 0, parseMs = 0;
    size_t                 downloadBytes = 0, xmlBytes = 0;
    // The store's: how many programmes it was handed (before it freed them), whether its store for
    // this playlist finished (a failed one also sets `error`), the rows it stored, and how long that
    // transaction took.
    size_t                 parsed = 0;
    bool                   storeDone = false;
    int                    stored = 0;
    long long              storeMs = 0;
    // A guide link naming several guides (core/GuideSources.h; the download, gunzip and parse times
    // and byte counts above are sums over its guides): why each guide that failed while others loaded did not ("guide 2 of 3: …" — shown
    // in the results and logged), and a log line per guide that loaded (what the merge kept of it).
    std::vector<std::wstring> sourceErrors;
    std::vector<std::wstring> sourceLog;
};
struct EpgResult {
    std::vector<EpgFetch> fetches;
    // The store's (ui/EpgStore): the distinct guide channels across the parsed fetches; why it could
    // store nothing at all (its connection would not open — empty otherwise); whether an exception
    // stopped it part-way; and the search index's rebuild (not run: nothing stored, no index, or a
    // cancel).
    size_t       channels = 0;
    std::wstring storeError;
    bool         aborted = false;
    enum class Index { NotRun, Rebuilt, Failed } index = Index::NotRun;
    long long    indexMs = 0;
    std::wstring indexError;
};

// The last playback event a pane's player posted that VlcPlayer keeps no getter for — agent control's
// get_status reads it (ui/AgentControl). Set from WM_APP_VLC for EVERY pane, before the active-pane filter;
// set to Requested when the pane is played into (playChannelInPane; Opening keeps it, Playing clears it) and
// cleared when it is stopped (stopPanePlayback).
enum class PaneEvent : unsigned char { None, Requested, Paused, Ended, Error };  // Requested: asked to play, not yet Playing

// One video pane: its own surface window + libVLC player (sharing AppState::engine) + the
// channel currently in it. Split view / PIP hold several; Single holds one. Heap-allocated
// because VlcPlayer owns a worker thread (so it isn't movable), and addressed by index —
// the index lives in the video window's GWLP_USERDATA so VideoProc knows which pane it is.
struct VideoPane {
    HWND         hwnd = nullptr;   // kVideoClass window: a WS_CHILD tile, or a floating popup for PIP
    VlcPlayer    player;           // borrows AppState::engine's shared libVLC instance
    Channel      nowPlaying{};     // last channel played into this pane (for re-buffering)
    long long    nowPlayingId = 0;  // 0 for a catch-up programme (no row of its own — see playCatchup)
    std::wstring nowPlayingName;
    // Catch-up: this pane plays an archive (playCatchup), and whether it ever reached Playing — an
    // archive that ends or fails before then had nothing recorded for that time, which is what the
    // status line should say (not "stream ended", and never "dead": nowPlayingId is 0).
    bool         catchup = false;
    bool         catchupPlayed = false;
    PaneEvent    lastEvent = PaneEvent::None;  // see PaneEvent
    bool         floating = false;  // PIP: a top-level owned popup that composites OVER the big
                                    // pane's libVLC surface (a child sibling gets occluded by it).
    // Pool of kVoutHostClass child windows (all filling the pane, all hidden except the live one)
    // that libVLC renders into — never the pane HWND directly. See VlcPlayer's vout-host pool: a
    // new stream attaches to a proven-free host so the old vout can drain without a Direct3D popout.
    // Created/sized/shown/hidden on the UI thread only; the player selects which one is live.
    std::vector<HWND> voutHosts;
};

// Whether a pane has a stream loaded: a channel (its id), or a catch-up programme (id 0, see above).
inline bool paneHasStream(const VideoPane& p) { return p.nowPlayingId != 0 || p.catchup; }

struct AgentHost;  // ui/AgentControl.cpp — agent control's pipe, protocol and AppControl

struct AppState {
    Database   db;
    // Catch-up: channel id -> days of archive (Database::channelArchiveDays), re-read by
    // refreshArchiveMarkers (startup, a provider sync, playlists added or deleted); the grid's markers
    // and playCatchup read it.
    std::unordered_map<long long, int> archiveDays;
    VlcEngine  engine;  // owns the shared libVLC instance; must outlive the panes (below)
    // The video panes. panes[0] is created in WM_CREATE and always exists; Split/PIP add
    // more. `active` is the focused pane — it gets channel selection, audio, the transport
    // strip, and the meters; the others play muted. ap() is the active pane.
    std::vector<std::unique_ptr<VideoPane>> panes;
    int        active = 0;
    ViewMode   viewMode = ViewMode::Single;
    VideoPane& ap() { return *panes[active]; }
    // Panes torn down by a mode switch, stopping ASYNCHRONOUSLY in the background so the UI
    // thread never blocks on a stuck stream's libVLC stop(). Reaped (join + DestroyWindow) once
    // each player's async stop finishes; force-drained at WM_DESTROY. See reapDyingPanes().
    std::vector<std::unique_ptr<VideoPane>> dyingPanes;
    HWND       hwnd = nullptr;
    HWND       nav = nullptr;
    HWND       splitter = nullptr;
    HWND       grid = nullptr;
    HWND       search = nullptr;
    HWND       btnPlay = nullptr;
    HWND       btnStop = nullptr;
    HWND       btnRec = nullptr;
    HWND       btnSeekBack = nullptr;  // shown only with the scrub bar
    HWND       btnSeekFwd = nullptr;
    HWND       btnFull = nullptr;
    HWND       volIcon = nullptr;   // speaker glyph left of the volume slider
    HWND       volBar = nullptr;
    HWND       bufLabel = nullptr;  // "Buffer 1.5 s"
    HWND       bufBar = nullptr;    // network-caching slider (receive->show delay)
    // Scrub bar + "12:34 / 1:45:07" readout. BOTH stay hidden unless the ACTIVE pane's
    // media reports seekable with a real length — i.e. never on a live channel, so the
    // strip is unchanged for every existing user. See VlcPlayer::isSeekable().
    HWND       seekBar = nullptr;
    HWND       timeLabel = nullptr;
    bool       seekShown = false;      // last computed visibility (layout() reads it)
    bool       seekDragging = false;   // thumb held: the USER owns the position, not libVLC
    // After a seek is issued, libVLC keeps reporting the OLD time for a beat. Without
    // this latch the thumb snaps back to where it was and then jumps forward again.
    // Display the target until the player agrees (or the deadline passes).
    long long  seekLatchMs = -1;       // -1 = not latched
    unsigned long long seekLatchUntil = 0;  // GetTickCount64() deadline
    long long  seekTick = -1;          // last tick pushed to the control (-1 = none); skips
                                       // ~96% of the 4 Hz updates, which never move the thumb
    HWND       tip = nullptr;       // shared tooltip (volume slider, buffer slider, meter)
    HWND       status = nullptr;
    HWND       bufferMeter = nullptr;
#ifdef RABBITEARS_THEME_ENGINE
    bool       skinStripOn = false;  // GPU transport-strip underglow available (theme-engine spike)
#endif
    HWND       meterSpectrum = nullptr;  // modular LED mini-meters (Settings → Meters)
    HWND       meterSignal = nullptr;
    HWND       meterBitrate = nullptr;
    HWND       meterFrames = nullptr;
    HFONT      uiFont = nullptr;
    HFONT      titleFont = nullptr;
    HFONT      glyphFont = nullptr;  // Segoe MDL2 Assets, for the speaker glyph
    UINT       dpi = 96;
    int        sidebarW = 240;  // nav width in px (draggable via the splitter)
    int        cmdHover = -1;  // hovered toolbar button index
    int        capHover = -1;  // hovered caption button (0 min,1 max,2 close)
    bool       fullscreen = false;
    bool       videoOnly = false;     // hide all chrome in-window (Settings→Video only; dbl-click/Esc exits)
    bool       videoDragging = false; // dragging the window by the video (video-only has no title bar)
    POINT      videoDragStart{};      // cursor (screen) at drag start
    POINT      videoDragOrigin{};     // window top-left at drag start
    bool       videoDragMoved = false;  // crossed the drag threshold? (ignore sub-threshold jitter)
    bool       draggingPip = false;    // the drag above is moving the floating PIP, not the main window
    bool       pipMoved = false;       // user dragged the PIP — honour pipPos instead of the default corner
    POINT      pipPos{};               // PIP top-left in main-client coords (used when pipMoved)
    bool       resizingPip = false;    // dragging the PIP's bottom-right resize corner (not moving it)
    POINT      pipResizeStart{};       // cursor (screen) at resize start
    SIZE       pipResizeOrigin{};      // PIP size at resize start
    int        pipW = 0, pipH = 0;     // user-chosen PIP size in px (0 = the default dp(220)×dp(124));
                                       // persisted as "pip_size", fed into layout()'s VideoGridOpts
    bool       resumeLast = true;      // auto-play the last channel on launch (setting "resume_last")
    WINDOWPLACEMENT prevPlacement{};  // saved to restore from fullscreen
    LONG       prevStyle = 0;         // window style saved on entering fullscreen
    bool       busy = false;
    HWND       loadingDlg = nullptr;    // modeless "please wait" box during an EPG fetch (null = idle)
    long long  activeScheduleId = 0;   // id of the schedule currently owning a recorder (0 = none)
    // A copy of that schedule's row, taken when it started — its identity pins a terminal decision
    // made about it later (see setTerminalScheduleStatus). Only meaningful while its id equals
    // activeScheduleId; never cleared, so always check the id before trusting it.
    ScheduledRecording activeScheduleRow;
    int        schedulePane = -1;      // pane index the active schedule records on (recording is
                                       // per-pane; the user may switch panes mid-record) — -1 = none
    bool       schedulerReconciled = false;  // one-time startup reset of stale "Recording" rows
    // Rows the startup reconcile found stale (Recording, left by a previous session) whose reset to
    // Pending has NOT landed yet. Retried every tick until it does. Only these ids are ever reset:
    // a blanket "reset every Recording row" retry could demote the row this session is genuinely
    // recording, and planScheduler would then restart it and truncate the file.
    std::vector<long long> staleRecordingIds;
    // TERMINAL statuses (Done/Missed/Failed/Cancelled/Skipped) the app has decided but whose DB
    // write was LOST. Replayed at the top of every scheduler tick, and overlaid on the listed rows
    // until they land — planScheduler reads the status column, so an un-landed decision otherwise
    // leaves a stale Recording row that blocks every other schedule for the rest of its window, or a
    // stale Pending row that goes on to record an airing the user cancelled. Each entry is pinned to
    // its row's IDENTITY, not just its id, because SQLite reuses a deleted top rowid — see
    // PendingStatusWrite in core/RecordingScheduler.h. Nothing here survives a restart.
    PendingStatusWrites unsyncedScheduleStatus;
    bool       wakeToRecord = true;   // register a Windows task to wake this PC for a recording
                                      // (setting "wake_to_record"; see platform/WakeScheduler)
    long long  wakeTaskFor = -1;      // the schedule start the wake task currently targets
                                      // (0 = no task, -1 = never synced). Keyed on the UNCLAMPED
                                      // start so the ~30s tick doesn't re-register COM every pass.
    long long  rulesExpandedAt = 0;   // last EPG->schedule rule expansion (unix s); throttles the tick
    std::wstring recFormat = L"ts";  // recording container: "ts" | "mkv" | "mp4"
    std::wstring uiLanguage = L"system";  // "system"|"en"|"ja"|"zh-Hant"|"zh-HK" (setting "ui_language");
                                          // resolveLang()'d into i18n::setActiveLang at startup and
                                          // re-applied LIVE on a Settings ▸ Language change (no restart)
    bool       hideDead = false;     // hide unavailable (dead/geo-blocked) channels
    // PIP z-order policy (setting "pip_always_on_top"). true (default) == the historical behaviour:
    // the PIP popup floats over EVERY app. false == it floats only while RabbitEars is the
    // foreground app and drops behind other windows when you switch away. It can never simply stop
    // being topmost: an owned, non-topmost popup is composited UNDER the main window's libVLC D3D
    // surface and becomes invisible (see addPane), so the z-order is re-raised on WM_ACTIVATEAPP.
    bool       pipAlwaysOnTop = true;
    bool       categoryActive = false;    // is the Categories include-filter on?
    std::set<std::wstring> categories;    // included group titles when active
    bool       showSpectrum = true;       // Settings → Meters visibility (persisted)
    bool       showSignal = true;
    bool       showBitrate = false;
    bool       showFrames = false;
    ViewFilter filter;
    std::vector<ViewFilter> navFilters;  // indexed by tree item lParam
    // The 🎬 Movies root, or null when the library has no movies. Kept so a finished VOD sync can
    // select it — landing the user on the thing that just arrived — instead of falling back to All
    // Channels, which materializes every row (measured 0.65 -> 76.99 ms once VOD is loaded).
    // Rebuilt by refreshNav on every call, so it never outlives its HTREEITEM.
    HTREEITEM navMovies = nullptr;
    // True when the last grid fill hit kMaxGridRows and the library holds more. Read by setStatus,
    // which appends a sticky notice — the flows that truncate are the same ones that overwrite the
    // status line immediately afterwards, so a one-shot message would never be seen.
    bool gridTruncated = false;
    // Armed by EN_CHANGE, consumed by the kSearchDebounceTimer tick, cleared by
    // cancelSearchDebounce. This flag — not the KillTimer — is what makes cancellation
    // AUTHORITATIVE. MSDN states plainly that KillTimer "does not remove WM_TIMER messages
    // already posted to the message queue", so a KillTimer alone is not a guarantee that a tick
    // cannot still be dispatched; if one is, a nav click that just refilled the grid would have
    // it replaced by the stale search a moment later. The flag closes that off without depending
    // on the exact purge semantics. This repo has already been bitten by the same class of stale
    // tick once — see the inPrompt re-entry latch in maybeShowSupportPrompt (MainWindow.cpp).
    bool searchPending = false;
    SpectrumTap spectrumTap;             // read-only WASAPI process-loopback → spectrum meter
    DockLayout  dock;                    // user-arrangeable region layout (persisted)
    std::vector<DockLayout::Gutter> gutters;  // splitter gutters from the last layout()
    bool        draggingGutter = false;
    DockLayout::Gutter dragGutter{};
    ULONGLONG   gutterFlushTick = 0;  // last paced sync-repaint flush during a gutter drag
    // Meter size (photoreal stage A, ui/MeterTray.h): the meter height (setting meter_height, dp) and
    // what layout() made of it — the strip's and the meters' height in px (inline at the standard
    // height, else a row of their own; capped so the video keeps half its panel and the tank fits) and
    // the strip's top-edge band, where a drag sets the height (a double-click resets it). stripEdge is
    // empty while the strip is hidden (fullscreen, video only).
    int         meterHeightDp = kMeterHeightStd;
    int         stripPx = 0;  // 0 until the first layout()
    RECT        stripEdge{};
    // Meter labels (setting meter_labels; ui/MeterLabels.h): each meter's name printed under it in the own
    // row — where layout() put each label (slot order: MeterKind, then the tank; empty = none shown). The
    // strip's paints print them.
    bool        meterLabels = false;
    RECT        meterLabelRc[kMeterLabelSlots]{};
    bool        draggingStrip = false;
    bool        stripDragMoved = false;  // past the 3-dp threshold: only then is the height changed
    int         stripDragStartDp = 0;  // the height when the drag began (a cancelled drag restores it)
    int         stripDragY = 0;        // the cursor's y when the drag began
    int         stripDragStripPx = 0;  // the strip's height then (px) — the drag moves its top edge
    // Drag-to-redock: a small grip per region, a translucent drop-zone overlay, and
    // the in-flight drag target.
    HWND        gripNav = nullptr, gripVideo = nullptr, gripGrid = nullptr;
    HWND        dockOverlay = nullptr;      // layered highlight, created lazily
    RECT        panelRects[kPanelCount]{};  // last-laid-out rects, for drop hit-testing
    RECT        paneBounds[4]{};             // last-laid-out video-pane rects (active-border paint)
    bool        panelDragActive = false;
    Panel       panelDragFrom = Panel::Nav;
    Panel       panelDropTo = Panel::Nav;
    DockSide    panelDropSide = DockSide::Left;
    bool        panelDropValid = false;
    // Agent control (ui/AgentControl): made the first time it is turned on, kept for the app's lifetime.
    // Declared LAST, so it is destroyed first. (shared_ptr: AgentHost is complete only in its own file.)
    std::shared_ptr<AgentHost> agent;
};

struct BtnRect {
    RECT rc;
    int  id;
};

// ---- cross-file function prototypes (defined across MainWindow*.cpp) ------
int dp(int v, UINT dpi);
AppState* stateOf(HWND h);
void setStatus(AppState* st, const std::wstring& s);
int cmdBarH(UINT dpi);
int navWidth(UINT dpi);
// The transport strip's height as layout() last made it (it follows the meter height, MeterTray.h).
int stripHeight(const AppState* st);
// Settings ▸ Meters sizes and the strip-edge drag's end: clamp, persist (meter_height), relayout.
void setMeterHeight(AppState* st, int heightDp);
// Settings ▸ Meters ▸ Meter labels: persist (meter_labels), relayout the strip and the bridge.
void setMeterLabels(AppState* st, bool on);
// Settings ▸ Meters ▸ the data-flow dots growing with the meter: set, persist (buffer_scaled_dots), repaint the
// tanks (the strip's and the bridge's).
void setTankScaledDots(AppState* st, bool on);
// The strip's labels (st->meterLabelRc) into `dc` — ctx is the AppState. The shape of paintSkinStrip's
// overlay, so an animated skin strip prints them in every frame; the plain strip calls it after its fill.
void paintStripLabels(HDC dc, void* ctx);
// End a strip-edge drag without keeping it (fullscreen / video only toggled mid-drag): the height it
// began with, not saved. No-op when no drag is on.
void cancelStripDrag(AppState* st);
int capW(UINT dpi);
int measureText(HWND hwnd, HFONT font, const std::wstring& s);
void applyDarkChrome(HWND hwnd);
RECT captionRect(HWND hwnd, AppState* st, int i);
std::vector<BtnRect> cmdButtonRects(HWND hwnd, AppState* st);
void drawCaptionGlyph(HDC dc, const RECT& r, int which, COLORREF color);
void drawCmdBar(HWND hwnd, AppState* st, HDC target);
void positionFloatingPip(AppState* st);
void layout(HWND hwnd, AppState* st);
const DockLayout::Gutter* gutterAt(AppState* st, POINT pt);
void paintGutters(AppState* st, HDC hdc);
void persistDock(AppState* st);
void applyDockChange(HWND hwnd, AppState* st);
void dockToEdge(AppState* st, Panel p, DockSide side);
LRESULT CALLBACK DropOverlayProc(HWND h, UINT m, WPARAM w, LPARAM l);
HWND ensureDropOverlay(HWND parent, AppState* st);
void beginPanelDrag(HWND parent, AppState* st, Panel p);
void updateDockTarget(HWND hwnd, AppState* st, POINT pt);
void endPanelDrag(HWND hwnd, AppState* st, bool commit);
LRESULT CALLBACK DockGripProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK VSplitterProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
void updateCounts(AppState* st);
// Build the DAO filter from the current view settings. `capped` asks for kMaxGridRows + 1 rows
// so the caller can tell "there are more" from "there are exactly this many".
Database::GridFilter gridFilter(AppState* st, bool capped);
// Trim the +1 probe row; returns true when it was present, i.e. the view IS truncated.
bool trimToGridCap(std::vector<Channel>& ch);
// Run the search box's CURRENT text against the library and fill the grid — or restore the nav
// view when it is empty. Reads the control rather than taking the text as a parameter, so a tick
// that arrives late can only ever act on what the box says now.
void applySearch(AppState* st);
// Disarm a pending debounce. Called by loadForFilter, so every path that refills the grid
// automatically wins over a search the user has already stopped caring about.
void cancelSearchDebounce(AppState* st);
void loadForFilter(AppState* st);
HTREEITEM navInsert(HWND nav, HTREEITEM parent, const std::wstring& text, LPARAM param, bool bold);
std::wstring countryLabel(const std::wstring& code);
void refreshNav(AppState* st);
// Re-read the catch-up flags: st->archiveDays, the grid's ↺ markers, and — when they changed — the picks
// of a TV Guide that is already built (epgGuideUpdateArchive).
void refreshArchiveMarkers(AppState* st);
// Play a programme from a live channel's archive (catch-up): `archiveChannel` is the channel whose
// archive holds it (GuideRow::archiveChannel), the times are the programme's. Explains in a dialog
// when it cannot (no archive that far back, not an Xtream line, …) and returns false; true = asked to play.
bool playCatchup(AppState* st, long long archiveChannel, const std::wstring& title, long long startUtc,
                 long long stopUtc);
// Play `c` into pane `idx` again — a split/PIP move, a re-buffer — keeping it a catch-up programme when it
// was one (playChannelInPane alone would turn it into a channel with id 0).
void playPaneStream(AppState* st, const Channel& c, bool catchup, int idx);
void playChannelInPane(AppState* st, const Channel& c, int idx);
void playChannel(AppState* st, const Channel& c);
std::wstring bufLabelText(int ms);
void setBufferMs(AppState* st, int ms, bool replay);
// "1:45:07" over an hour, "12:34" under. Purely numeric, so it needs no i18n key.
std::wstring formatHms(long long ms);
// Pull the active pane's position into the scrub bar + readout, and show/hide the pair
// when seekability changes. Cheap and idempotent — called ~4 Hz off PlayerEvent::Stats
// and on every transport state change. Returns true if visibility CHANGED, which is the
// caller's cue to re-run layout().
bool updateSeekUi(AppState* st);
// Force the scrub bar off and clear its state. Needed on the paths where NO player event
// will ever arrive to do it — an explicit Stop detaches the libVLC callbacks first. Returns
// true when the strip must re-flow.
bool resetSeekUi(AppState* st);
// Drop a half-finished drag/seek without touching visibility. Call on every stream or
// active-pane change: a pane switch between two seekable streams does not flip visibility,
// so the visibility path cannot be relied on to clear it.
void clearSeekGesture(AppState* st);
std::wstring nameFromSource(const std::wstring& src, bool isUrl);
void startPlaylistWorker(AppState* st, const std::wstring& source, bool isUrl, const std::wstring& name);
void onAddUrl(AppState* st);
void onOpenFile(AppState* st);
void onPlaylistDone(AppState* st, PlaylistResult* res);
void onEpgRefresh(AppState* st);
void onEpgDone(AppState* st, EpgResult* res);
void onEpgStored(AppState* st);
void onEpgGuide(AppState* st);
void promptSetGuideUrl(HWND hwnd, AppState* st, long long pid);
void toggleFullscreen(AppState* st);
void toggleVideoOnly(AppState* st);
VideoPane* addPane(HWND hwnd, AppState* st, int index, bool floating = false);
HWND makeVoutHost(AppState* st, int paneIdx);  // UI thread: create + register one pane vout host
void setActivePane(AppState* st, int idx);
// False when nothing changed: a background pane records and the user said No — or, with askUser false (an
// agent's call), it records at all: an agent never answers that question for the user.
bool applyViewMode(AppState* st, ViewMode mode, bool askUser = true);
void reapDyingPanes(AppState* st, bool force);  // reap async-torn-down panes (force at exit)
std::wstring recordingsDir();
std::wstring recordingPath(const std::wstring& channelName, const std::wstring& ext);
void onToggleRecord(AppState* st);
// The Record button's body for pane `idx`, without moving the audio focus: start recording what it plays,
// or stop its recording — refusing (on the status line) when the scheduler owns that pane's recorder, it
// plays a catch-up programme, or it has nothing to record. Returns the file being written when it STARTED a
// recording, else empty.
std::wstring toggleRecordInPane(AppState* st, int idx);
// The Stop button's body for pane `idx`: its player, and — for the active pane — the transport strip,
// meters, scrub bar and status line too. A recording in the pane goes on, as with the button.
void stopPanePlayback(AppState* st, int idx);
void onSchedulerTick(AppState* st);
// Write every lost terminal schedule status once more (see AppState::unsyncedScheduleStatus).
// Returns true when a write was attempted and LOST — the writer lock is evidently held, so a caller
// about to write again should not stall on it a second time. Called at the top of each tick, by a
// rule edit or rule delete before it touches the rule's rows (so it acts on landed tombstones), and
// at WM_DESTROY after the DB-writing workers are joined.
// ⚠ The exit call is BEST-EFFORT: the 4 s exit watchdog is armed before those joins and does not
// bound them, so it can ExitProcess first. The decision is then lost with the process, and on the
// next launch the row reads as it did BEFORE the decision — Pending, or Recording for a decision
// about a running recording (a stop, a view-switch close, a cancel of the active one, RecorderFailed),
// which the startup reconcile then resets to Pending. Either way an airing still inside its window is
// recorded again. The overlay's protection of the wake task is IN-SESSION only: the task registered
// at WM_DESTROY (which runs before this flush) skips an un-landed cancel, but any later launch reads
// the DB alone and can arm a wake for it.
bool flushUnsyncedScheduleStatus(AppState* st);
// Stop ever scheduling the "support RabbitEars" prompt — call after the user has opened the tip
// page (the About box's "Buy me a coffee" button reports this via showAbout's out-param).
void markSupportTipOpened(AppState* st);
void scheduleFromGuide(AppState* st, const std::wstring& channelId, const std::wstring& channelName, const std::wstring& title, long long startUtc, long long stopUtc);
void onManageSchedules(AppState* st);
// Recording Phase 3 (0.2.7)
void syncKeepAwake(AppState* st);           // suppress sleep while any pane records
void syncWakeFromSchedules(AppState* st);   // (re)register / clear the Windows wake task
// Materialize rule matches into schedules; returns #added. Throttled to kRuleExpandIntervalSeconds
// unless `force` (a guide refresh / a new or re-enabled rule) — the EPG query is heavy.
int  expandRecordingRules(AppState* st, bool force = false);
void recordSeriesFromGuide(AppState* st, const std::wstring& channelId, const std::wstring& channelName, const std::wstring& title);
void onManageRules(AppState* st);
std::wstring joinCategories(const std::set<std::wstring>& s);
std::set<std::wstring> splitCategories(const std::wstring& s);
void onCategories(AppState* st);
void syncSpectrumTap(AppState* st);
void resetStatMeters(AppState* st);
void onMeters(AppState* st);
void onSystemSettings(AppState* st);  // Settings ▸ System… (log level + beta features)
// Re-apply the PIP z-order policy. `appActive` is whether RabbitEars is the foreground app —
// with pipAlwaysOnTop off, PIP is topmost only then. No-op when there is no floating pane.
void applyPipTopmost(AppState* st, bool appActive);
void onTogglePipAlwaysOnTop(AppState* st);
// PIP ⇄ main: exchange the two panes' channels (PIP right-click menu). No-op outside PIP view;
// refused while either pane is recording.
void swapPipWithMain(AppState* st);
void showSettingsMenu(HWND hwnd, AppState* st, const RECT& anchor);
// Recreate the three chrome fonts (uiFont/titleFont/glyphFont) for the active skin AND active UI
// language, re-applying them to the controls that carry them. Not theme-gated: themeFont() resolves
// a CJK face (Yu Gothic UI / Microsoft JhengHei UI) from the active language in BOTH flag builds, so
// the live language switch needs this even when the theme engine is compiled out.
void remakeUiFonts(AppState* st);
// Apply a UI-language change LIVE (no restart): remake the CJK-aware fonts, re-translate the
// built-once chrome (search cue, buffer label, nav tree), recreate the Direct2D grid/guide text
// formats, refresh the status line, and repaint. Call AFTER i18n::setActiveLang(). See
// setLanguageSelection (MainWindowCommands.cpp).
void applyLanguageChange(AppState* st);
#ifdef RABBITEARS_THEME_ENGINE
void applyActiveSkin(HWND hwnd, AppState* st, bool repaint);
void setSkinSelection(HWND hwnd, AppState* st, const char* sel);
#endif

}  // namespace mw
}  // namespace rabbitears
