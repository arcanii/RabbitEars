// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcp/McpTools.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <optional>

#include "core/GuideSources.h"  // splitGuideUrls — a playlist's guide links, for agentPlaylistName
#include "core/Json.h"
#include "db/Database.h"
#include "mcp/AppControl.h"
#include "mcp/JsonWriter.h"
#include "models/RecordingRule.h"
#include "models/ScheduledRecording.h"
#include "platform/Encoding.h"
#include "platform/Log.h"
#include "platform/UrlRedact.h"  // agentPlaylistName — a login in a playlist's NAME

namespace rabbitears::mcp {

long long AppControl::now() { return static_cast<long long>(std::time(nullptr)); }

// =================================================================================================
// The tool table. Descriptions are written for the AGENT: what the tool does, what it returns, and
// what to call first. Schemas are JSON text, checked to parse by the self-test.
// =================================================================================================

namespace {

constexpr const char* kPaneProp =
    R"("pane":{"type":"integer","minimum":0,"description":"Video pane index: 0 is the main pane; the 2x2 split has 0-3 and picture-in-picture has 0-1 (1 is the inset). Default: the active pane."})";
constexpr const char* kChannelProps =
    R"("channel_id":{"type":"integer","description":"The channel's id, from search_channels."},)"
    R"("number":{"type":"integer","description":"Alternatively, the channel number the user assigned."})";

const std::vector<ToolSpec> kTools = {
    {"get_status", "Get player status",
     "What RabbitEars is doing right now: the layout, volume, whether it is full screen, and for each video "
     "pane the channel, its playback state (idle, opening, playing, paused, ended, error), the programme "
     "on now, and whether it is recording. Also the next scheduled recording.",
     R"({"type":"object","properties":{},"additionalProperties":false})",
     true, false, true, false},

    {"search_channels", "Search channels",
     "Find channels in the user's playlists by name (case- and accent-insensitive substring), by group, or "
     "among favourites. Returns each channel's id (needed by the other tools), name, group, channel number, "
     "favourite flag and whether it has guide data.",
     R"({"type":"object","properties":{)"
     R"("query":{"type":"string","description":"Text the channel name contains."},)"
     R"("group":{"type":"string","description":"Only channels in this group (from list_groups)."},)"
     R"("favourites_only":{"type":"boolean","description":"Only the user's starred channels."},)"
     R"("limit":{"type":"integer","minimum":1,"maximum":100,"default":25}},)"
     R"("additionalProperties":false})",
     true, false, true, false},

    {"list_groups", "List channel groups",
     "The groups (categories) live channels are filed under, e.g. News or Sports.",
     R"({"type":"object","properties":{)"
     R"("query":{"type":"string","description":"Only groups whose name contains this text."},)"
     R"("limit":{"type":"integer","minimum":1,"maximum":1000,"default":200}},)"
     R"("additionalProperties":false})",
     true, false, true, false},

    {"list_playlists", "List playlists",
     "The user's playlists: id, name, channel count, whether it is enabled and whether it has a TV guide.",
     R"({"type":"object","properties":{},"additionalProperties":false})",
     true, false, true, false},

    {"whats_on", "What's on a channel",
     "A channel's TV guide schedule from now: the programme on now and the ones after it.",
     nullptr,  // built below
     true, false, true, false},

    {"search_guide", "Search the TV guide",
     "Find upcoming and currently airing programmes whose title contains the text (or whose description "
     "has the words), across every channel with guide data. Returns each programme with its times and the "
     "channel it airs on, ready for play_channel or schedule_recording.",
     R"({"type":"object","properties":{)"
     R"("query":{"type":"string","minLength":1,"description":"Title text or description words."},)"
     R"("limit":{"type":"integer","minimum":1,"maximum":50,"default":20}},)"
     R"("required":["query"],"additionalProperties":false})",
     true, false, true, false},

    {"list_recordings", "List recordings",
     "The recording queue (scheduled and in progress, soonest first) and the series rules that add to it. "
     "With include_past, also finished, missed, failed and cancelled ones.",
     R"({"type":"object","properties":{)"
     R"("include_past":{"type":"boolean","default":false},)"
     R"("limit":{"type":"integer","minimum":1,"maximum":200,"default":50}},)"
     R"("additionalProperties":false})",
     true, false, true, false},

    {"play_channel", "Play a channel",
     "Start playing a channel in a video pane (the active one unless pane is given). Playback starts in the "
     "background: call get_status a few seconds later to see whether it is playing or failed. Opens a "
     "connection to the user's IPTV provider.",
     nullptr,  // built below (needs kChannelProps + kPaneProp)
     false, false, true, true},

    {"stop_playback", "Stop playback",
     "Stop the video in a pane (the active one unless pane is given). A recording in that pane keeps going; "
     "use set_recording to stop it.",
     nullptr,
     false, false, true, false},

    {"set_audio", "Set volume or mute",
     "Set the volume (0-100) and/or mute or unmute. Unmuting restores the volume from before the mute.",
     R"({"type":"object","properties":{)"
     R"("volume":{"type":"integer","minimum":0,"maximum":100},)"
     R"("muted":{"type":"boolean"}},)"
     R"("additionalProperties":false})",
     false, false, true, false},

    {"set_view", "Set layout or full screen",
     "Switch the video layout - single (one pane), split (2x2, four channels at once) or pip (a "
     "picture-in-picture inset) - and/or enter or leave full screen.",
     R"({"type":"object","properties":{)"
     R"("layout":{"type":"string","enum":["single","split","pip"]},)"
     R"("fullscreen":{"type":"boolean"}},)"
     R"("additionalProperties":false})",
     false, false, true, false},

    {"set_recording", "Record now",
     "Start or stop recording the channel playing in a pane (the active one unless pane is given). "
#if defined(_WIN32)
     "Recordings are saved to the user's Videos\\RabbitEars folder. "
#else
     "Recordings are saved to ~/Movies/RabbitEars. "
#endif
     "Recording opens a second connection to the provider.",
     nullptr,
     false, false, true, true},

    {"schedule_recording", "Schedule a recording",
     "Queue a recording of a channel between two times - typically a programme found with search_guide or "
#if defined(_WIN32)
     "whats_on. It runs while RabbitEars is open and the computer is awake - and, when the user's \"Wake "
     "this PC to record\" setting is on (the default), Windows also wakes a sleeping PC and opens RabbitEars "
     "for it. The result's note says which applies. One scheduled recording runs at a time.",
#else
     "whats_on. It runs only while RabbitEars is open and the computer is awake, and one scheduled "
     "recording runs at a time.",
#endif
     nullptr,
     false, false, false, true},

    {"add_series_rule", "Record a series",
     "Record every airing of a programme title on a channel, from the TV guide, now and as the guide "
     "refreshes. The channel must have guide data (has_guide in search_channels).",
     nullptr,
     false, false, false, true},

    {"set_favourite", "Star or unstar a channel",
     "Add a channel to, or remove it from, the user's favourites.",
     nullptr,
     false, false, true, false},
};

// The schemas that splice shared fragments together are built once, here, and kept alive for the
// process — ToolSpec holds plain const char*.
std::vector<ToolSpec> buildTools() {
    static const std::string whatsOn = std::string(R"({"type":"object","properties":{)") + kChannelProps +
        R"(,"hours":{"type":"integer","minimum":1,"maximum":48,"default":4,"description":"How far ahead to look."})"
        R"(,"limit":{"type":"integer","minimum":1,"maximum":50,"default":20}},"additionalProperties":false})";
    static const std::string play = std::string(R"({"type":"object","properties":{)") + kChannelProps + "," +
                                    kPaneProp + R"(},"additionalProperties":false})";
    static const std::string paneOnly = std::string(R"({"type":"object","properties":{)") + kPaneProp +
                                        R"(},"additionalProperties":false})";
    static const std::string record = std::string(R"({"type":"object","properties":{)") +
        R"("recording":{"type":"boolean","description":"true to start, false to stop."},)" + kPaneProp +
        R"(},"required":["recording"],"additionalProperties":false})";
    static const std::string schedule = std::string(R"({"type":"object","properties":{)") + kChannelProps +
        R"(,"start":{"type":"string","description":"ISO 8601 start time, e.g. 2026-12-13T20:00 (local time unless an offset or Z is given)."})"
        R"(,"end":{"type":"string","description":"ISO 8601 end time."})"
        R"(,"title":{"type":"string","description":"A label for the recording, e.g. the programme title."}},)"
        R"("required":["start","end"],"additionalProperties":false})";
    static const std::string series = std::string(R"({"type":"object","properties":{)") + kChannelProps +
        R"(,"title":{"type":"string","minLength":1,"description":"The programme title to match."})"
        R"(,"match":{"type":"string","enum":["exact","contains"],"default":"exact","description":"exact: the title equals this (ignoring case); contains: the title contains it."}},)"
        R"("required":["title"],"additionalProperties":false})";
    static const std::string favourite = std::string(R"({"type":"object","properties":{)") + kChannelProps +
        R"(,"favourite":{"type":"boolean"}},"required":["favourite"],"additionalProperties":false})";

    std::vector<ToolSpec> t = kTools;
    for (ToolSpec& s : t) {
        const std::string n = s.name;
        if (n == "whats_on") s.inputSchema = whatsOn.c_str();
        else if (n == "play_channel") s.inputSchema = play.c_str();
        else if (n == "stop_playback") s.inputSchema = paneOnly.c_str();
        else if (n == "set_recording") s.inputSchema = record.c_str();
        else if (n == "schedule_recording") s.inputSchema = schedule.c_str();
        else if (n == "add_series_rule") s.inputSchema = series.c_str();
        else if (n == "set_favourite") s.inputSchema = favourite.c_str();
    }
    return t;
}

}  // namespace

const std::vector<ToolSpec>& toolSpecs() {
    static const std::vector<ToolSpec> tools = buildTools();
    return tools;
}

ServerInfo serverInfo(const std::string& version) {
    ServerInfo i;
    i.name = "rabbitears";
    i.version = version;
    i.instructions =
        "RabbitEars is the user's IPTV player: live TV channels from their own playlists. Find a channel with "
        "search_channels (or browse list_groups), then play_channel with its id; get_status shows what each "
        "video pane is playing. For the TV guide use search_guide and whats_on; schedule_recording and "
#if defined(_WIN32)
        "add_series_rule queue recordings, which run while RabbitEars is open and the computer is awake - and, "
        "when the user's \"Wake this PC to record\" setting is on, Windows also wakes a sleeping PC and opens "
        "RabbitEars for them (each result's note says which applies). "
#else
        "add_series_rule queue recordings, which run only while RabbitEars is open and the computer is awake. "
#endif
        "Times are ISO 8601 in the user's local time zone, and you may give times the same way (the offset is "
        "optional). Playing or recording opens a connection to the user's IPTV provider, and many providers "
        "allow only one or two at a time - check get_status before starting another.";
    return i;
}

// =================================================================================================
// Time
// =================================================================================================

namespace {

// Days since 1970-01-01 of a proleptic Gregorian date (H. Hinnant's days_from_civil) — portable,
// unlike timegm (POSIX) / _mkgmtime (MSVC).
long long daysFromCivil(long long y, unsigned m, unsigned d) {
    y -= m <= 2 ? 1 : 0;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned mp = m > 2 ? m - 3 : m + 9;
    const unsigned doy = (153 * mp + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long long>(doe) - 719468;
}

bool localTm(long long utc, std::tm* out) {
    const std::time_t t = static_cast<std::time_t>(utc);
#if defined(_WIN32)
    return localtime_s(out, &t) == 0;
#else
    return localtime_r(&t, out) != nullptr;
#endif
}

bool readDigits(const std::string& s, size_t& i, int n, int* out) {
    if (i + n > s.size()) return false;
    int v = 0;
    for (int k = 0; k < n; ++k) {
        const char c = s[i + k];
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    i += n;
    *out = v;
    return true;
}

}  // namespace

std::string formatLocalTime(long long utc) {
    std::tm tm{};
    if (!localTm(utc, &tm)) return std::to_string(utc);
    const long long localAsUtc =
        daysFromCivil(tm.tm_year + 1900LL, static_cast<unsigned>(tm.tm_mon + 1), static_cast<unsigned>(tm.tm_mday)) *
            86400 +
        tm.tm_hour * 3600LL + tm.tm_min * 60LL + tm.tm_sec;
    long long off = localAsUtc - utc;  // seconds EAST of UTC
    const char sign = off < 0 ? '-' : '+';
    if (off < 0) off = -off;
    char buf[40];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d%c%02lld:%02lld", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, sign, off / 3600, (off % 3600) / 60);
    return buf;
}

bool parseTime(const std::string& text, long long* utc) {
    size_t b = 0, e = text.size();
    while (b < e && (text[b] == ' ' || text[b] == '\t')) ++b;
    while (e > b && (text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
    const std::string s = text.substr(b, e - b);
    if (s.empty()) return false;

    // A bare unix timestamp.
    if (std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        if (s.size() > 12) return false;
        *utc = std::strtoll(s.c_str(), nullptr, 10);
        return true;
    }

    size_t i = 0;
    int Y, M, D, h, m, sec = 0;
    if (!readDigits(s, i, 4, &Y) || i >= s.size() || s[i++] != '-' || !readDigits(s, i, 2, &M) ||
        i >= s.size() || s[i++] != '-' || !readDigits(s, i, 2, &D))
        return false;
    if (i >= s.size() || (s[i] != 'T' && s[i] != 't' && s[i] != ' ')) return false;
    ++i;
    if (!readDigits(s, i, 2, &h) || i >= s.size() || s[i++] != ':' || !readDigits(s, i, 2, &m)) return false;
    if (i < s.size() && s[i] == ':') {
        ++i;
        if (!readDigits(s, i, 2, &sec)) return false;
        if (i < s.size() && (s[i] == '.' || s[i] == ',')) {  // fractional seconds: read and dropped
            ++i;
            const size_t f = i;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
            if (i == f) return false;
        }
    }
    if (M < 1 || M > 12 || D < 1 || D > 31 || h > 23 || m > 59 || sec > 60) return false;

    if (i == s.size()) {  // no offset: the user's local time
        std::tm tm{};
        tm.tm_year = Y - 1900;
        tm.tm_mon = M - 1;
        tm.tm_mday = D;
        tm.tm_hour = h;
        tm.tm_min = m;
        tm.tm_sec = sec;
        tm.tm_isdst = -1;  // let the C library decide DST for that date
        const std::time_t t = std::mktime(&tm);
        if (t == static_cast<std::time_t>(-1)) return false;
        *utc = static_cast<long long>(t);
        return true;
    }

    long long offsetSec = 0;
    if (s[i] == 'Z' || s[i] == 'z') {
        ++i;
    } else if (s[i] == '+' || s[i] == '-') {
        const int sign = s[i] == '-' ? -1 : 1;
        ++i;
        int oh, om = 0;
        if (!readDigits(s, i, 2, &oh)) return false;
        if (i < s.size()) {
            if (s[i] == ':') ++i;
            if (!readDigits(s, i, 2, &om)) return false;
        }
        if (oh > 18 || om > 59) return false;
        offsetSec = sign * (oh * 3600LL + om * 60LL);
    } else {
        return false;
    }
    if (i != s.size()) return false;
    *utc = daysFromCivil(Y, static_cast<unsigned>(M), static_cast<unsigned>(D)) * 86400 + h * 3600LL + m * 60LL +
           sec - offsetSec;
    return true;
}

// =================================================================================================
// Running the tools
// =================================================================================================

namespace {

// A failure the agent should read: thrown by the argument helpers and the tools, caught once in
// callTool and returned as a toolError.
struct ToolFailure {
    std::string message;
};
[[noreturn]] void fail(const std::string& m) { throw ToolFailure{m}; }

std::optional<long long> optInt(const JsonValue& a, const char* key) {
    const JsonValue& v = a[key];
    if (v.isNull()) return std::nullopt;
    if (v.isNumber() || v.isNumericString()) return v.asInt64();
    fail(std::string(key) + " must be a whole number");
}

std::optional<bool> optBool(const JsonValue& a, const char* key) {
    const JsonValue& v = a[key];
    if (v.isNull()) return std::nullopt;
    if (v.isBool()) return v.asBool();
    if (v.isString()) {
        const std::string s = v.asString();
        if (s == "true") return true;
        if (s == "false") return false;
    }
    fail(std::string(key) + " must be true or false");
}

std::optional<std::string> optString(const JsonValue& a, const char* key) {
    const JsonValue& v = a[key];
    if (v.isNull()) return std::nullopt;
    if (v.isString()) return v.asString();
    fail(std::string(key) + " must be a string");
}

int clampedLimit(const JsonValue& a, int def, int max) {
    const auto v = optInt(a, "limit");
    if (!v) return def;
    return static_cast<int>(std::clamp<long long>(*v, 1, max));
}

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

std::wstring lowerAscii(std::wstring s) {
    for (wchar_t& c : s)
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c + 32);
    return s;
}

std::wstring trimW(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t')) ++b;
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t')) --e;
    return s.substr(b, e - b);
}

// Is the channel in `group` — its whole group-title (what list_groups returns, e.g. "Test;News"), or
// one of the ';'-separated groups inside it ("News")? ASCII case-insensitive.
bool inGroup(const Channel& c, const std::wstring& group) {
    const std::wstring want = lowerAscii(trimW(group));
    if (lowerAscii(trimW(c.groupTitle)) == want) return true;
    size_t start = 0;
    const std::wstring& g = c.groupTitle;
    while (start <= g.size()) {
        size_t semi = g.find(L';', start);
        if (semi == std::wstring::npos) semi = g.size();
        if (lowerAscii(trimW(g.substr(start, semi - start))) == want) return true;
        start = semi + 1;
    }
    return false;
}

// At most `n` characters of a description, cut at a character boundary.
std::wstring clip(const std::wstring& s, size_t n) {
    if (s.size() <= n) return s;
    std::wstring r = s.substr(0, n);
    if (!r.empty() && r.back() >= 0xD800 && r.back() <= 0xDBFF) r.pop_back();  // UTF-16: half a pair
    return r + L"…";
}

const char* kindName(Channel::Kind k) {
    switch (k) {
        case Channel::Kind::Movie: return "movie";
        case Channel::Kind::Episode: return "episode";
        default: return "live";
    }
}

const char* stateName(PaneState s) {
    switch (s) {
        case PaneState::Opening: return "opening";
        case PaneState::Playing: return "playing";
        case PaneState::Paused: return "paused";
        case PaneState::Ended: return "ended";
        case PaneState::Error: return "error";
        default: return "idle";
    }
}

const char* layoutName(ViewLayout l) {
    switch (l) {
        case ViewLayout::Split: return "split";
        case ViewLayout::Pip: return "pip";
        default: return "single";
    }
}

const char* statusName(ScheduleStatus s) {
    switch (s) {
        case ScheduleStatus::Recording: return "recording";
        case ScheduleStatus::Done: return "done";
        case ScheduleStatus::Missed: return "missed";
        case ScheduleStatus::Failed: return "failed";
        case ScheduleStatus::Cancelled: return "cancelled";
        case ScheduleStatus::Skipped: return "skipped";
        default: return "pending";
    }
}

// 🔒 The ONLY way a channel reaches a tool result. No stream URL, logo URL, user-agent or referrer —
// see the header. Add a field here only if it cannot carry a provider credential.
void writeChannel(JsonWriter& w, const Channel& c) {
    w.beginObject().key("id").value(c.id).key("name").value(c.name);
    if (!c.groupTitle.empty()) w.key("group").value(c.groupTitle);
    if (c.lcn) w.key("number").value(*c.lcn);
    w.key("favourite").value(c.favourite);
    if (c.kind != Channel::Kind::Live) w.key("kind").value(kindName(c.kind));
    w.key("has_guide").value(!c.tvgId.empty());
    if (c.deadStatus == DeadStatus::Dead) w.key("unavailable").value(true);
    w.endObject();
}

void writeProgramme(JsonWriter& w, const Programme& p, long long now) {
    w.beginObject().key("title").value(p.title);
    if (!p.subTitle.empty()) w.key("subtitle").value(p.subTitle);
    w.key("start").value(formatLocalTime(p.startUtc));
    if (p.stopUtc) w.key("end").value(formatLocalTime(p.stopUtc));
    if (p.startUtc <= now && (p.stopUtc == 0 || now < p.stopUtc)) w.key("on_now").value(true);
    if (!p.category.empty()) w.key("category").value(p.category);
    if (!p.descr.empty()) w.key("description").value(clip(p.descr, 280));
    w.endObject();
}

Database& requireDb(AppControl& app) {
    Database* db = app.database();
    if (!db || !db->isOpen()) fail("RabbitEars could not open its database, so channels and the guide are unavailable.");
    return *db;
}

Channel resolveChannel(Database& db, const JsonValue& a) {
    if (const auto id = optInt(a, "channel_id")) {
        if (auto c = db.channelById(*id)) return *c;
        fail("No channel has id " + std::to_string(*id) +
             " (it may be in a disabled playlist). Use search_channels to find one.");
    }
    if (const auto n = optInt(a, "number")) {
        if (auto c = db.channelByLcn(static_cast<int>(*n))) return *c;
        fail("No channel is numbered " + std::to_string(*n) + ".");
    }
    fail("Give channel_id (from search_channels) or number.");
}

int resolvePane(AppControl& app, const JsonValue& a) {
    const AppStatus st = app.status();
    const auto p = optInt(a, "pane");
    if (!p) {
        for (const PaneInfo& pi : st.panes)
            if (pi.active) return pi.index;
        return 0;
    }
    if (*p < 0 || *p >= static_cast<long long>(st.panes.size()))
        fail("There is no pane " + std::to_string(*p) + " in the " + layoutName(st.layout) + " layout (panes 0-" +
             std::to_string(st.panes.empty() ? 0 : st.panes.size() - 1) + ").");
    return static_cast<int>(*p);
}

// ---- read tools -----------------------------------------------------------------------------------

std::string getStatus(AppControl& app) {
    const AppStatus st = app.status();
    Database* db = app.database();
    if (db && !db->isOpen()) db = nullptr;
    const long long now = app.now();

    JsonWriter w;
    w.beginObject()
        .key("layout").value(layoutName(st.layout))
        .key("fullscreen").value(st.fullscreen)
        .key("volume").value(st.volume)
        .key("muted").value(st.muted)
        .key("panes").beginArray();
    for (const PaneInfo& p : st.panes) {
        w.beginObject().key("pane").value(p.index).key("active").value(p.active).key("state").value(stateName(p.state));
        std::optional<Channel> ch;
        if (db && p.channelId) ch = db->channelById(p.channelId);
        if (ch) {
            w.key("channel");
            writeChannel(w, *ch);
            if (!ch->tvgId.empty()) {
                for (const Programme& prog : db->nowNext(ch->playlistId, ch->tvgId, now)) {
                    if (prog.startUtc <= now) {
                        w.key("on_now");
                        writeProgramme(w, prog, now);
                        break;
                    }
                }
            }
        } else if (p.catchup) {
            w.key("catchup_programme").value(p.title);
        } else if (p.channelId) {
            w.key("channel").beginObject().key("id").value(p.channelId).key("name").value(p.title).endObject();
        }
        w.key("recording").value(p.recording);
        if (p.recording && !p.recordingFile.empty()) w.key("recording_file").value(p.recordingFile);
        w.endObject();
    }
    w.endArray();
    if (db) {
        for (const ScheduledRecording& s : db->listSchedules()) {
            if ((s.status != ScheduleStatus::Pending && s.status != ScheduleStatus::Recording) || s.stopUtc <= now)
                continue;
            w.key("next_scheduled_recording").beginObject()
                .key("id").value(s.id)
                .key("title").value(s.title)
                .key("channel").value(s.channelName)
                .key("start").value(formatLocalTime(s.startUtc))
                .key("end").value(formatLocalTime(s.stopUtc))
                .key("status").value(statusName(s.status))
                .endObject();
            break;  // listSchedules is ordered by start
        }
    }
    w.endObject();
    return toolResult(w.str());
}

std::string searchChannels(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const std::string query = trim(optString(a, "query").value_or(""));
    const std::string group = trim(optString(a, "group").value_or(""));
    const bool favOnly = optBool(a, "favourites_only").value_or(false);
    const int limit = clampedLimit(a, 25, 100);
    const std::wstring groupW = wideFromUtf8(group);

    // Ask for one more than the limit, so "truncated" is a fact, not a guess. A post-filter (group or
    // favourites on top of a text search) needs a wider net first.
    GridFilter g;
    std::vector<Channel> v;
    if (!query.empty()) {
        g.limit = (favOnly || !group.empty()) ? 2000 : limit + 1;
        v = db.searchChannels(wideFromUtf8(query), g);
    } else if (favOnly) {
        g.limit = group.empty() ? limit + 1 : 2000;
        v = db.favourites(g);
    } else if (!group.empty()) {
        g.limit = limit + 1;
        v = db.channelsByGroup(groupW, g);
    } else {
        fail("Give a query, a group, or favourites_only.");
    }
    if (favOnly || (!group.empty() && !query.empty())) {  // (channelsByGroup alone needs no filter)
        std::vector<Channel> kept;
        for (Channel& c : v) {
            if (favOnly && !c.favourite) continue;
            if (!group.empty() && !inGroup(c, groupW)) continue;
            kept.push_back(std::move(c));
        }
        v = std::move(kept);
    }
    const bool truncated = static_cast<int>(v.size()) > limit;
    if (truncated) v.resize(static_cast<size_t>(limit));

    JsonWriter w;
    w.beginObject().key("channels").beginArray();
    for (const Channel& c : v) writeChannel(w, c);
    w.endArray().key("truncated").value(truncated).endObject();
    return toolResult(w.str());
}

std::string listGroups(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const std::wstring q = lowerAscii(wideFromUtf8(trim(optString(a, "query").value_or(""))));
    const int limit = clampedLimit(a, 200, 1000);
    std::vector<std::wstring> groups;
    for (std::wstring& g : db.listGroups())
        if (q.empty() || lowerAscii(g).find(q) != std::wstring::npos) groups.push_back(std::move(g));
    JsonWriter w;
    w.beginObject().key("total").value(static_cast<long long>(groups.size())).key("groups").beginArray();
    for (size_t i = 0; i < groups.size() && static_cast<int>(i) < limit; ++i) w.value(groups[i]);
    w.endArray().key("truncated").value(static_cast<int>(groups.size()) > limit).endObject();
    return toolResult(w.str());
}

// The parts of an http(s) URL agentPlaylistName needs: "user:pass@" (or empty), host[:port], path segments.
struct UrlParts {
    std::wstring              userinfo, host;
    std::vector<std::wstring> segments;
};
UrlParts splitUrl(const std::wstring& url) {
    UrlParts u;
    const std::wstring s = url.substr(0, url.find_first_of(L"?#"));
    const size_t scheme = s.find(L"://");
    if (scheme == std::wstring::npos) return u;
    const size_t pathAt = s.find(L'/', scheme + 3);
    std::wstring authority =
        s.substr(scheme + 3, pathAt == std::wstring::npos ? std::wstring::npos : pathAt - scheme - 3);
    if (const size_t at = authority.find_last_of(L'@'); at != std::wstring::npos) {
        u.userinfo = authority.substr(0, at + 1);
        authority.erase(0, at + 1);
    }
    u.host = authority;
    for (size_t i = pathAt == std::wstring::npos ? s.size() : pathAt + 1; i < s.size();) {
        const size_t j = s.find(L'/', i);
        const size_t e = j == std::wstring::npos ? s.size() : j;
        if (e > i) u.segments.push_back(s.substr(i, e - i));
        if (j == std::wstring::npos) break;
        i = j + 1;
    }
    return u;
}

// 🔒 A playlist's name as an agent sees it. Windows before 0.2.22 named a playlist added by URL after the
// URL's last segment, query included — "get.php?username=…&password=…" — and those names are still in
// libraries; mac names one with no file segment after its host, user-info included. So, for a name the
// source URL itself contains: cut it at the query or fragment; and when what is left is a script
// (get.php, which names nothing) or a bare path segment that may BE a login or token (…/USER/PASS,
// …/m3u/<token> — any extension-less segment but the endpoint words m3u / m3u_plus), the host instead.
// Then, in any name: the URL's "user:pass@" removed, and every login the playlist's URL and guide links
// carry (user-info, credential-named query values — platform/UrlRedact) masked wherever it stands as a
// whole token. A name the user gave is left alone unless it holds one of those.
std::wstring agentPlaylistName(const Playlist& p) {
    std::wstring n = p.name;
    const UrlParts u = splitUrl(p.sourceUrl);
    if (!p.sourceUrl.empty() && !n.empty() && p.sourceUrl.find(n) != std::wstring::npos) {
        const size_t q = n.find_first_of(L"?#");
        if (q != std::wstring::npos) n.erase(q);
        const std::wstring low = lowerAscii(n);
        const bool script = low.size() >= 4 && low.compare(low.size() - 4, 4, L".php") == 0;
        const bool bareSegment = n.find(L'.') == std::wstring::npos && low != L"m3u" && low != L"m3u_plus" &&
                                 std::find(u.segments.begin(), u.segments.end(), n) != u.segments.end();
        if (!u.host.empty() && (script || bareSegment)) n = u.host;
    }
    if (!u.userinfo.empty())
        for (size_t at; (at = n.find(u.userinfo)) != std::wstring::npos;) n.erase(at, u.userinfo.size());
    std::vector<std::wstring> secrets = urlCredentials(p.sourceUrl);
    for (const std::wstring& g : splitGuideUrls(p.epgUrl))
        for (std::wstring& s : urlCredentials(g)) secrets.push_back(std::move(s));
    std::sort(secrets.begin(), secrets.end(),
              [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });
    n = redactUrls(n, secrets);
    return n.empty() ? L"Playlist " + std::to_wstring(p.id) : n;
}

std::string listPlaylists(AppControl& app) {
    Database& db = requireDb(app);
    JsonWriter w;
    w.beginObject().key("playlists").beginArray();
    for (const Playlist& p : db.listPlaylists()) {  // 🔒 source URL / path and guide URL left out
        w.beginObject()
            .key("id").value(p.id)
            .key("name").value(agentPlaylistName(p))
            .key("channel_count").value(p.channelCount)
            .key("enabled").value(p.enabled)
            .key("has_guide").value(!p.epgUrl.empty());
        if (p.lastRefreshedAt) w.key("last_refreshed").value(formatLocalTime(p.lastRefreshedAt));
        w.endObject();
    }
    w.endArray().endObject();
    return toolResult(w.str());
}

// ---- Lapsed guide notes ------------------------------------------------------------------------
// An empty schedule or search reads to an agent as "nothing is on". When the reason is that the stored
// guide ran out (no refresh for days), say so: the agent can tell the user instead of the wrong answer.
// Asked only when a result is empty, so a normal call pays nothing for it.
constexpr const char* kRefreshHint = " The user can update it in RabbitEars with Refresh Guide.";
constexpr const char* kSetGuideHint = " The user can add one in RabbitEars with Set Guide URL.";

// The hint that can help: Refresh Guide when the playlist has a guide link, Set Guide URL when it has none
// (its old programmes stay when a link is cleared — a refresh would have nothing to fetch).
const char* guideHint(Database& db, long long playlistId) {
    for (const Playlist& p : db.listPlaylists())
        if (p.id == playlistId) return p.epgUrl.empty() ? kSetGuideHint : kRefreshHint;
    return kRefreshHint;
}

// whats_on found nothing for a channel that has a guide id. Empty when the channel has listings ahead
// (a gap, or a window that ends before its next programme) — checked first: one channel's rows.
std::string emptyScheduleNote(Database& db, const Channel& c, long long now) {
    const long long channelEnd = db.guideEndUtc(c.playlistId, c.tvgId);  // matched as the TV Guide matches
    if (channelEnd > now) return {};
    if (!db.guideHasProgrammesAfter(c.playlistId, now)) {  // the whole guide has lapsed, or there is none
        const long long playlistEnd = db.guideEndUtc(c.playlistId);
        if (playlistEnd == 0)
            return std::string("No TV guide data is loaded for this channel's playlist.") + guideHint(db, c.playlistId);
        return "The TV guide data ran out at " + formatLocalTime(playlistEnd) + ", so nothing after that is known." +
               guideHint(db, c.playlistId);
    }
    if (channelEnd == 0) return "The TV guide has no listings for this channel.";
    return "The TV guide's listings for this channel ran out at " + formatLocalTime(channelEnd) + "." +
           guideHint(db, c.playlistId);
}

// search_guide found nothing. Empty when every enabled playlist's guide reaches past now.
std::string emptySearchNote(Database& db, long long now) {
    long long latest = 0;
    std::vector<std::pair<std::wstring, long long>> lapsed;  // agentPlaylistName, end
    bool anyCurrent = false;
    for (const Playlist& p : db.listPlaylists()) {
        if (!p.enabled) continue;
        if (db.guideHasProgrammesAfter(p.id, now)) {  // current: no need for its end
            anyCurrent = true;
            continue;
        }
        const long long end = db.guideEndUtc(p.id);
        if (end == 0) continue;
        latest = std::max(latest, end);
        lapsed.emplace_back(agentPlaylistName(p), end);
    }
    if (latest == 0 && !anyCurrent)
        return "No TV guide data is loaded, so there is nothing to search. The user can add a guide in "
               "RabbitEars with Set Guide URL, or update one with Refresh Guide.";
    if (!anyCurrent)
        return "The TV guide data ran out at " + formatLocalTime(latest) +
               ", so no upcoming programmes are known." + kRefreshHint;
    if (lapsed.empty()) return {};
    std::string names;
    for (const auto& [name, end] : lapsed) {
        if (!names.empty()) names += ", ";
        names += "\"" + utf8FromWide(name) + "\" (ran out at " + formatLocalTime(end) + ")";
    }
    return "The TV guide for " + names + " is out of date, so its channels could not match." + kRefreshHint;
}

std::string whatsOn(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const Channel c = resolveChannel(db, a);
    const long long hours = std::clamp<long long>(optInt(a, "hours").value_or(4), 1, 48);
    const int limit = clampedLimit(a, 20, 50);
    const long long now = app.now();
    JsonWriter w;
    w.beginObject().key("channel");
    writeChannel(w, c);
    w.key("programmes").beginArray();
    std::vector<Programme> programmes;
    if (!c.tvgId.empty())
        programmes = db.programmesForChannel(c.playlistId, c.tvgId, now, now + hours * 3600, limit);
    for (const Programme& p : programmes) writeProgramme(w, p, now);
    w.endArray();
    if (c.tvgId.empty()) {
        w.key("note").value("This channel has no guide ID, so it has no TV guide data.");
    } else if (programmes.empty()) {
        const std::string note = emptyScheduleNote(db, c, now);
        if (!note.empty()) w.key("note").value(note);
    }
    w.endObject();
    return toolResult(w.str());
}

std::string searchGuide(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const std::string query = trim(optString(a, "query").value_or(""));
    if (query.empty()) fail("Give the text to search for.");
    const int limit = clampedLimit(a, 20, 50);
    const long long now = app.now();
    db.refreshProgrammeSearchChannels();  // which channels a search may return (~90 ms on a big library)
    bool truncated = false;
    const auto hits = db.searchProgrammes(wideFromUtf8(query), now, limit, &truncated);

    std::map<std::wstring, std::optional<Channel>> byTvgId;  // one lookup per guide channel, not per hit
    JsonWriter w;
    w.beginObject().key("programmes").beginArray();
    for (const Database::ProgrammeHit& h : hits) {
        auto it = byTvgId.find(h.channelTvgId);
        if (it == byTvgId.end()) it = byTvgId.emplace(h.channelTvgId, db.channelByTvgId(h.channelTvgId)).first;
        const Programme& p = h.programme;
        w.beginObject().key("title").value(p.title);
        if (!p.subTitle.empty()) w.key("subtitle").value(p.subTitle);
        w.key("start").value(formatLocalTime(p.startUtc));
        if (p.stopUtc) w.key("end").value(formatLocalTime(p.stopUtc));
        if (p.startUtc <= now) w.key("on_now").value(true);
        if (!h.inTitle) w.key("matched_in").value("description");
        if (!p.descr.empty()) w.key("description").value(clip(p.descr, 200));
        if (it->second) {
            w.key("channel");
            writeChannel(w, *it->second);
        } else {
            w.key("channel").beginObject().key("name").value(h.channelName).endObject();
        }
        w.endObject();
    }
    w.endArray().key("truncated").value(truncated);
    if (hits.empty()) {
        const std::string note = emptySearchNote(db, now);
        if (!note.empty()) w.key("note").value(note);
    }
    w.endObject();
    return toolResult(w.str());
}

std::string listRecordings(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const bool past = optBool(a, "include_past").value_or(false);
    const int limit = clampedLimit(a, 50, 200);
    const long long now = app.now();
    JsonWriter w;
    w.beginObject().key("recordings").beginArray();
    int n = 0;
    bool truncated = false;
    for (const ScheduledRecording& s : db.listSchedules()) {
        const bool live = (s.status == ScheduleStatus::Pending || s.status == ScheduleStatus::Recording) &&
                          s.stopUtc > now;
        if (!live && !past) continue;
        if (n++ == limit) {
            truncated = true;
            break;
        }
        w.beginObject()
            .key("id").value(s.id)
            .key("title").value(s.title)
            .key("channel").value(s.channelName)
            .key("start").value(formatLocalTime(s.startUtc))
            .key("end").value(formatLocalTime(s.stopUtc))
            .key("status").value(statusName(s.status));
        if (!s.filePath.empty()) w.key("file").value(s.filePath);
        if (s.ruleId) w.key("series_rule_id").value(s.ruleId);
        w.endObject();
    }
    w.endArray().key("truncated").value(truncated).key("series_rules").beginArray();
    for (const RecordingRule& r : db.listRules()) {
        w.beginObject()
            .key("id").value(r.id)
            .key("title").value(r.titleMatch)
            .key("match").value(r.match == RuleMatch::Contains ? "contains" : "exact")
            .key("channel").value(r.channelName.empty() ? std::wstring(L"any channel") : r.channelName)
            .key("enabled").value(r.enabled)
            .endObject();
    }
    w.endArray().endObject();
    return toolResult(w.str());
}

// ---- action tools ---------------------------------------------------------------------------------

// The scheduling tools' note when the app can wake to record (AppControl::canWakeToRecord).
constexpr const char* kWakeNote =
    "It records even if RabbitEars is closed or the computer is asleep: Windows wakes the PC from sleep and opens "
    "RabbitEars shortly before (two minutes ahead when there is time). It cannot wake a PC that is shut down or "
    "hibernating, the user must be signed "
    "in, and the power plan must allow wake timers.";

std::string playChannel(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const Channel c = resolveChannel(db, a);
    const int pane = resolvePane(app, a);
    if (const std::string err = app.playChannel(c, pane); !err.empty()) fail(err);
    JsonWriter w;
    w.beginObject().key("pane").value(pane).key("channel");
    writeChannel(w, c);
    w.key("note").value("Playback is starting. Call get_status in a few seconds to see whether it is playing.");
    w.endObject();
    return toolResult(w.str());
}

std::string stopPlayback(AppControl& app, const JsonValue& a) {
    const int pane = resolvePane(app, a);
    if (const std::string err = app.stopPane(pane); !err.empty()) fail(err);
    JsonWriter w;
    w.beginObject().key("pane").value(pane).key("stopped").value(true).endObject();
    return toolResult(w.str());
}

std::string setAudio(AppControl& app, const JsonValue& a) {
    const auto vol = optInt(a, "volume");
    const auto muted = optBool(a, "muted");
    if (!vol && !muted) fail("Give volume (0-100) and/or muted.");
    if (vol) app.setVolume(static_cast<int>(std::clamp<long long>(*vol, 0, 100)));
    if (muted) app.setMuted(*muted);
    const AppStatus st = app.status();
    JsonWriter w;
    w.beginObject().key("volume").value(st.volume).key("muted").value(st.muted).endObject();
    return toolResult(w.str());
}

std::string setView(AppControl& app, const JsonValue& a) {
    const auto layout = optString(a, "layout");
    const auto full = optBool(a, "fullscreen");
    if (!layout && !full) fail("Give layout (single, split or pip) and/or fullscreen.");
    if (layout) {
        ViewLayout l = ViewLayout::Single;
        if (*layout == "single") l = ViewLayout::Single;
        else if (*layout == "split") l = ViewLayout::Split;
        else if (*layout == "pip") l = ViewLayout::Pip;
        else fail("layout must be single, split or pip.");
        if (const std::string why = app.layoutBlocked(l); !why.empty()) fail(why);
        app.setLayout(l);
    }
    if (full) app.setFullscreen(*full);
    const AppStatus st = app.status();
    JsonWriter w;
    w.beginObject()
        .key("layout").value(layoutName(st.layout))
        .key("panes").value(static_cast<long long>(st.panes.size()))
        .key("fullscreen").value(st.fullscreen)
        .endObject();
    return toolResult(w.str());
}

std::string setRecording(AppControl& app, const JsonValue& a) {
    const auto on = optBool(a, "recording");
    if (!on) fail("Give recording: true to start or false to stop.");
    const int pane = resolvePane(app, a);
    if (const std::string err = app.setRecording(pane, *on); !err.empty()) fail(err);
    const AppStatus st = app.status();
    JsonWriter w;
    w.beginObject().key("pane").value(pane);
    for (const PaneInfo& p : st.panes) {
        if (p.index != pane) continue;
        w.key("recording").value(p.recording);
        if (p.recording && !p.recordingFile.empty()) w.key("file").value(p.recordingFile);
    }
    w.endObject();
    return toolResult(w.str());
}

std::string scheduleRecording(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const Channel c = resolveChannel(db, a);
    long long start = 0, stop = 0;
    const std::string startS = optString(a, "start").value_or("");
    const std::string endS = optString(a, "end").value_or("");
    if (!parseTime(startS, &start)) fail("start must be an ISO 8601 time such as 2026-12-13T20:00.");
    if (!parseTime(endS, &stop)) fail("end must be an ISO 8601 time such as 2026-12-13T21:00.");
    const long long now = app.now();
    if (stop <= start) fail("end must be after start.");
    if (stop <= now) fail("That time has already passed.");
    if (stop - start > 24 * 3600) fail("A scheduled recording can be at most 24 hours long.");
    if (c.isVod()) fail("That is a film, not a live channel - there is nothing to schedule.");

    ScheduledRecording s;
    s.channelId = c.tvgId;  // reference only; the scheduler records from the captured stream
    s.channelName = c.name;
    s.streamUrl = c.streamUrl;
    s.userAgent = c.userAgent;
    s.referrer = c.referrer;
    s.title = wideFromUtf8(trim(optString(a, "title").value_or("")));
    s.startUtc = start;
    s.stopUtc = stop;
    s.mux = app.recordingFormat();
    s.createdAt = now;

    // The scheduler has ONE recorder: anything this overlaps will be missed (or will miss this).
    int overlaps = 0;
    for (const ScheduledRecording& o : db.listSchedules())
        if ((o.status == ScheduleStatus::Pending || o.status == ScheduleStatus::Recording) && o.startUtc < stop &&
            o.stopUtc > start)
            ++overlaps;

    const long long id = db.addSchedule(s);
    if (id <= 0) fail("RabbitEars could not save the recording (the database may be busy). Try again.");
    app.schedulesChanged();

    JsonWriter w;
    w.beginObject().key("scheduled").beginObject()
        .key("id").value(id)
        .key("title").value(s.title)
        .key("channel").value(c.name)
        .key("start").value(formatLocalTime(start))
        .key("end").value(formatLocalTime(stop))
        .endObject();
    if (overlaps)
        w.key("warning").value("This overlaps " + std::to_string(overlaps) +
                               " other scheduled recording(s). RabbitEars records one scheduled programme at a "
                               "time, so one of them will be missed.");
    w.key("note").value(app.canWakeToRecord() ? kWakeNote : "It records only while RabbitEars is open and the computer is awake.");
    w.endObject();
    return toolResult(w.str());
}

std::string addSeriesRule(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const Channel c = resolveChannel(db, a);
    const std::string title = trim(optString(a, "title").value_or(""));
    if (title.empty()) fail("Give the programme title to record.");
    const std::string match = optString(a, "match").value_or("exact");
    if (match != "exact" && match != "contains") fail("match must be exact or contains.");
    if (c.tvgId.empty())
        fail("This channel has no guide ID, so a series rule could never match it. Use schedule_recording instead.");

    RecordingRule r;
    r.channelId = c.tvgId;
    r.channelName = c.name;
    r.titleMatch = wideFromUtf8(title);
    r.match = match == "contains" ? RuleMatch::Contains : RuleMatch::Exact;
    r.enabled = true;
    r.mux = app.recordingFormat();
    r.createdAt = app.now();
    const long long id = db.addRule(r);
    if (id <= 0) fail("RabbitEars could not save the rule (the database may be busy). Try again.");
    const int queued = app.rulesChanged();

    JsonWriter w;
    w.beginObject()
        .key("rule").beginObject()
            .key("id").value(id)
            .key("title").value(r.titleMatch)
            .key("match").value(match)
            .key("channel").value(c.name)
        .endObject()
        .key("recordings_queued").value(queued)
        .key("note").value(std::string("New airings are queued as the TV guide refreshes. ") +
                           (app.canWakeToRecord() ? kWakeNote
                                                  : "Recordings run only while RabbitEars is open and the computer is "
                                                    "awake."))
        .endObject();
    return toolResult(w.str());
}

std::string setFavourite(AppControl& app, const JsonValue& a) {
    Database& db = requireDb(app);
    const Channel c = resolveChannel(db, a);
    const auto fav = optBool(a, "favourite");
    if (!fav) fail("Give favourite: true or false.");
    db.setFavourite(c.id, *fav);
    app.favouritesChanged();
    const Channel after = db.channelById(c.id).value_or(c);
    JsonWriter w;
    w.beginObject().key("channel");
    writeChannel(w, after);
    w.endObject();
    return toolResult(w.str());
}

}  // namespace

std::string callTool(AppControl& app, const std::string& name, const JsonValue& args) {
    diag::info(L"agent: " + wideFromUtf8(name));  // the tool only — arguments can be the user's searches
    try {
        if (name == "get_status") return getStatus(app);
        if (name == "search_channels") return searchChannels(app, args);
        if (name == "list_groups") return listGroups(app, args);
        if (name == "list_playlists") return listPlaylists(app);
        if (name == "whats_on") return whatsOn(app, args);
        if (name == "search_guide") return searchGuide(app, args);
        if (name == "list_recordings") return listRecordings(app, args);
        if (name == "play_channel") return playChannel(app, args);
        if (name == "stop_playback") return stopPlayback(app, args);
        if (name == "set_audio") return setAudio(app, args);
        if (name == "set_view") return setView(app, args);
        if (name == "set_recording") return setRecording(app, args);
        if (name == "schedule_recording") return scheduleRecording(app, args);
        if (name == "add_series_rule") return addSeriesRule(app, args);
        if (name == "set_favourite") return setFavourite(app, args);
    } catch (const ToolFailure& f) {
        return toolError(f.message);
    }
    return toolError("Unknown tool: " + name);
}

}  // namespace rabbitears::mcp
