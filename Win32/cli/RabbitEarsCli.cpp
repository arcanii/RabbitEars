// SPDX-License-Identifier: GPL-3.0-or-later
// RabbitEarsCli — headless test/inspection tool for the RabbitEars core (M3U
// parser + SQLite store), the GUI-free way to prove the core end-to-end (mirrors
// the sibling apps' GvasCli). Usage:
//   RabbitEarsCli --selftest              run parser + DB round-trip assertions
//   RabbitEarsCli <file.m3u> [--limit N]  parse a playlist file, store it, dump it
//   RabbitEarsCli --xtream [url] [--raw]  probe a real Xtream provider's player_api.php
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <unordered_set>
#include <string>
#include <vector>

#include <windows.h>
#include <aclapi.h>  // selftest only: GetSecurityInfo — the agent-control pipe's DACL
#include <sddl.h>

#include <sqlite3.h>  // selftest only: hand-builds a pre-EPG (v2) DB to test the upgrade

#include "core/GuideSources.h"
#include "core/Gzip.h"
#include "core/Http.h"
#include "core/Json.h"
#include "core/XtreamClient.h"
#include "core/M3uParser.h"
#include "core/M3uWriter.h"
#include "core/PowerPolicy.h"
#include "core/RecordingRules.h"
#include "core/SearchFold.h"
#include "core/UrlCanon.h"
#include "core/Strings.h"
#include "core/RecordingScheduler.h"
#include "core/XmltvParser.h"
#include "db/Database.h"
#include "mcp/AppControl.h"
#include "mcp/JsonWriter.h"
#include "mcp/McpServer.h"
#include "mcp/McpTools.h"
#include "platform/Encoding.h"
#include "platform/McpPipe.h"  // Win32/platform — agent control's named pipe
#include "platform/TimeZone.h"
#include "platform/UrlRedact.h"
#include "ui/CatchupSync.h"  // common/ui — the provider sync's catch-up decisions (shared with mac)
#include "ui/DockLayout.h"
#include "ui/GuideModel.h"  // common/ui — the TV Guide's row build (shared with the mac guide)
#include "ui/MeterTray.h"   // Win32/ui — the transport strip's meter geometry (header-only)
#include "ui/MiniMeter.h"  // Win32/ui — only its header-inline parts: needle width, audio reading, the look codec
                           // and count (no GUI code)
#include "ui/PhotoCells.h"  // common/ui — the photoreal cell looks' geometry + rasteriser (pixels only, shared with mac)
#include "audio/SpectrumTap.h"  // Win32/audio — only its header-inline level math (rmsDbfs, programmeDbfs)
#include "core/DeadLinkCheck.h"
#include "ui/GlassMask.h"
#include "ui/VuLamp.h"
#include "ui/Skin.h"
#include "ui/VideoGrid.h"
#include "ui/VlcLogFilter.h"  // Win32/ui — which libVLC log lines go to Debug (header-only)
#include "ui/PlaylistName.h"  // Win32/ui — a playlist's name from its URL or file (header-only)

#include "XtreamRecon.h"
// A Win32/ GUI header: only its header-inline bufferGrid() and bufferLedPitch() are used — the rest of the
// declarations here are never called, so nothing from the GUI TU has to link.
#include "../ui/BufferMeter.h"

using namespace rabbitears;

// Core code logs through diag::write; the CLI has no log file (the agent tools log each call).
namespace rabbitears::diag {
void write(const wchar_t*, const std::wstring&) {}
}  // namespace rabbitears::diag

namespace {

void out(const std::string& s) { fwrite(s.data(), 1, s.size(), stdout); }
void outw(const std::wstring& w) { out(utf8FromWide(w)); }
void line(const std::wstring& w) { outw(w); out("\n"); }

int g_fail = 0;
void expect(bool cond, const std::string& what) {
    if (cond) {
        out("  [ok]  " + what + "\n");
    } else {
        out("  [FAIL] " + what + "\n");
        ++g_fail;
    }
}

long long findId(const std::vector<Channel>& v, const std::wstring& name) {
    for (const auto& c : v)
        if (c.name == name) return c.id;
    return 0;
}
bool hasGroup(const std::vector<std::wstring>& v, const std::wstring& g) {
    for (const auto& x : v)
        if (x == g) return true;
    return false;
}
bool hasChannelNamed(const std::vector<Channel>& v, const std::wstring& name) {
    for (const auto& c : v)
        if (c.name == name) return true;
    return false;
}

int selftest() {
    out("== Gzip (gunzip) ==\n");
    {
        // A real gzip member (FLG=0) of the 43-byte XML string below, produced by
        // .NET GzipStream — exercises the fixed-header fast path end to end.
        const std::string plain = "<tv><programme>News at Ten</programme></tv>";
        const unsigned char gz[] = {
            0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0xb3, 0x29,
            0x29, 0xb3, 0xb3, 0x29, 0x28, 0xca, 0x4f, 0x2f, 0x4a, 0xcc, 0xcd, 0x4d,
            0xb5, 0xf3, 0x4b, 0x2d, 0x2f, 0x56, 0x48, 0x2c, 0x51, 0x08, 0x49, 0xcd,
            0xb3, 0xd1, 0x47, 0x08, 0xdb, 0xe8, 0x03, 0x95, 0x01, 0x00, 0xd0, 0x64,
            0x56, 0xce, 0x2b, 0x00, 0x00, 0x00};
        const std::string gzStr(reinterpret_cast<const char*>(gz), sizeof(gz));
        expect(gunzipIfNeeded(gzStr) == plain, "gunzip inflates a real gzip member");

        // Same stream with an FNAME field injected (set FLG bit 3, splice "epg.xml\0"
        // after the 10-byte fixed header). The CRC32 covers the *uncompressed* data,
        // so it stays valid — this exercises the optional-field skip.
        std::string named = gzStr;
        named[3] = static_cast<char>(static_cast<unsigned char>(named[3]) | 0x08);
        const char fname[] = "epg.xml";  // sizeof includes the trailing NUL
        named.insert(10, std::string(fname, sizeof(fname)));
        expect(gunzipIfNeeded(named) == plain, "gunzip skips the FNAME header field");

        // Non-gzip bytes pass through untouched; a truncated stream fails to empty.
        expect(gunzipIfNeeded(plain) == plain, "non-gzip bytes pass through unchanged");
        expect(gunzipIfNeeded(gzStr.substr(0, 20)).empty(), "truncated gzip -> empty (failure)");
    }

    out("== M3U parser ==\n");
    const std::string sample =
        "\xEF\xBB\xBF"  // UTF-8 BOM (must be stripped)
        "#EXTM3U x-tvg-url=\"http://epg.example/guide.xml\"\r\n"
        "#EXTINF:-1 tvg-id=\"a.b\" tvg-logo=\"http://l/a.png\" group-title=\"News;Local\",Channel, One\r\n"
        "http://s/a.m3u8\r\n"
        "#EXTINF:-1 tvg-chno=\"12\" tvg-name=\"Bee\" group-title=\"Movies\",Bee TV\n"
        "#EXTVLCOPT:http-user-agent=UA/1.0\n"
        "#EXTVLCOPT:http-referrer=http://ref/\n"
        "http://s/b.m3u8\n"
        "\n"
        "#EXTINF:0,Gamma\n"
        "#EXTGRP:Sports\n"
        "http://s/c\n"
        "http://bare/d.m3u8\n";

    const M3uDocument doc = parseM3u(sample);
    expect(doc.epgUrl == L"http://epg.example/guide.xml", "EXTM3U x-tvg-url captured");
    expect(doc.channels.size() == 4, "4 channels parsed (got " + std::to_string(doc.channels.size()) + ")");
    if (doc.channels.size() == 4) {
        const auto& a = doc.channels[0];
        expect(a.name == L"Channel, One", "title with comma preserved (first unquoted comma splits)");
        expect(a.groupTitle == L"News;Local", "quoted group with semicolons preserved");
        expect(a.tvgId == L"a.b", "tvg-id parsed");
        expect(a.logoUrl == L"http://l/a.png", "tvg-logo parsed");
        expect(a.streamUrl == L"http://s/a.m3u8", "stream url captured");

        const auto& b = doc.channels[1];
        expect(b.name == L"Bee TV", "name parsed");
        expect(b.chno == 12, "tvg-chno parsed as int");
        expect(b.tvgName == L"Bee", "tvg-name parsed");
        expect(b.userAgent == L"UA/1.0", "#EXTVLCOPT http-user-agent captured");
        expect(b.referrer == L"http://ref/", "#EXTVLCOPT http-referrer captured");

        const auto& c = doc.channels[2];
        expect(c.name == L"Gamma", "name parsed (no attrs)");
        expect(c.groupTitle == L"Sports", "#EXTGRP applied to following entry");

        const auto& d = doc.channels[3];
        expect(d.name == L"d.m3u8", "bare-URL entry names itself from the URL");
        expect(d.streamUrl == L"http://bare/d.m3u8", "bare-URL stream captured");
    }

    out("== M3U writer (round-trip) ==\n");
    {
        // Everything the parser produced must survive write -> re-parse unchanged —
        // this is the favourites-export contract.
        const M3uDocument rt = parseM3u(writeM3u(doc));
        expect(rt.epgUrl == doc.epgUrl, "x-tvg-url round-trips");
        expect(rt.channels.size() == doc.channels.size(),
               "channel count round-trips (got " + std::to_string(rt.channels.size()) + ")");
        if (rt.channels.size() == doc.channels.size()) {
            bool all = true;
            for (size_t i = 0; i < rt.channels.size(); ++i) {
                const auto& x = doc.channels[i];
                const auto& y = rt.channels[i];
                all = all && x.name == y.name && x.streamUrl == y.streamUrl &&
                      x.logoUrl == y.logoUrl && x.groupTitle == y.groupTitle &&
                      x.tvgId == y.tvgId && x.tvgName == y.tvgName && x.chno == y.chno &&
                      x.userAgent == y.userAgent && x.referrer == y.referrer;
            }
            expect(all, "every field of every channel round-trips");
            expect(rt.channels[0].name == L"Channel, One",
                   "comma-in-name survives (quoted attrs shield the split)");
        }
        // A quote inside an attribute value can't be represented — it degrades to an
        // apostrophe but must still re-parse as ONE channel with the other fields intact.
        M3uDocument tricky;
        ParsedChannel t;
        t.name = L"Quote \"Show\"";
        t.groupTitle = L"Say \"Hi\"";
        t.streamUrl = L"http://s/q.m3u8";
        tricky.channels.push_back(t);
        const M3uDocument rq = parseM3u(writeM3u(tricky));
        expect(rq.channels.size() == 1 && rq.channels[0].groupTitle == L"Say 'Hi'" &&
                   rq.channels[0].streamUrl == L"http://s/q.m3u8",
               "embedded quotes degrade to apostrophes, entry still parses");
        expect(writeM3u(M3uDocument{}) == "#EXTM3U\r\n", "empty document -> bare header");
    }

    out("== EPG parser (XMLTV) ==\n");
    {
        const std::string xml =
            "\xEF\xBB\xBF"  // BOM tolerated
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<!DOCTYPE tv SYSTEM \"xmltv.dtd\">\n"
            "<tv generator-info-name=\"test\">\n"
            "  <channel id=\"cnn.us\"><display-name>CNN</display-name></channel>\n"
            "  <programme start=\"20260705140000 +0000\" stop=\"20260705150000 +0000\" channel=\"cnn.us\">\n"
            "    <title lang=\"en\">News &amp; Weather</title>\n"
            "    <sub-title>Caf&#233;</sub-title>\n"
            "    <desc>Plain &amp; <![CDATA[<raw> tags]]> end</desc>\n"
            "    <category lang=\"en\">News</category>\n"
            "    <episode-num system=\"onscreen\">S05E03</episode-num>\n"
            "    <icon src=\"http://x/icon.png\"/>\n"
            "  </programme>\n"
            "  <programme start=\"20260705150000 +0100\" stop=\"20260705160000 +0100\" channel=\"bbc.uk\">\n"
            "    <title>Match of the Day</title>\n"
            "  </programme>\n"
            "</tv>\n";
        const XmltvDocument epgDoc = parseXmltv(xml);
        expect(epgDoc.programmes.size() == 2,
               "2 programmes parsed (got " + std::to_string(epgDoc.programmes.size()) + ")");
        if (epgDoc.programmes.size() == 2) {
            const auto& p = epgDoc.programmes[0];
            expect(p.channelId == L"cnn.us", "programme @channel captured");
            expect(p.title == L"News & Weather", "&amp; entity decoded in title");
            expect(p.subTitle == L"Café", "decimal numeric entity (&#233;) decoded");
            expect(p.descr == L"Plain & <raw> tags end", "entities + CDATA verbatim in desc");
            expect(p.category == L"News", "first <category> captured");
            expect(p.episodeNum == L"S05E03", "<episode-num> captured");
            expect(p.iconUrl == L"http://x/icon.png", "self-closing <icon src> captured");
            expect(p.startUtc == 1783260000LL, "start -> UTC epoch (2026-07-05 14:00Z)");
            expect(p.stopUtc - p.startUtc == 3600, "stop - start == 1h");

            const auto& q = epgDoc.programmes[1];
            expect(q.startUtc == p.startUtc, "tz offset applied (15:00 +0100 == 14:00 +0000)");
        }
        expect(parseXmltvTime("20260705140000") == 1783260000LL, "missing tz treated as UTC");
        expect(parseXmltvTime("202607051400") == 1783260000LL, "missing seconds tolerated");
        expect(parseXmltvTime("2026") == 0, "too-few digits -> 0");

        // Progress overload (the guide refresh's running count): called at each multiple of
        // kXmltvProgressEvery, never with 0; same result as the plain overload.
        std::string big = "<tv>";
        const size_t nBig = 2 * kXmltvProgressEvery + kXmltvProgressEvery / 2;  // 2,500
        for (size_t k = 0; k < nBig; ++k)
            big += "<programme start=\"20260705140000 +0000\" channel=\"c\"><title>t</title></programme>";
        big += "</tv>";
        std::vector<size_t> calls;
        const XmltvDocument withProgress =
            parseXmltv(big, [&calls](size_t soFar) { calls.push_back(soFar); });
        expect(withProgress.programmes.size() == nBig && parseXmltv(big).programmes.size() == nBig,
               "progress overload parses the same " + std::to_string(nBig) + " programmes");
        expect(calls.size() == 2 && calls[0] == kXmltvProgressEvery &&
                   calls[1] == 2 * kXmltvProgressEvery,
               "progress called at 1000 and 2000 only (got " + std::to_string(calls.size()) + " calls)");
    }

    out("== Guide links naming several guides (core/GuideSources) ==\n");
    {
        using V = std::vector<std::wstring>;
        // The parser keeps the header's list as written; Refresh Guide splits it.
        const M3uDocument two = parseM3u("#EXTM3U url-tvg=\"https://a.example/epg.xml.gz,https://b.example/x.xml\"\n"
                                         "#EXTINF:-1,One\nhttp://s/1\n");
        expect(two.epgUrl == L"https://a.example/epg.xml.gz,https://b.example/x.xml",
               "M3U: a url-tvg listing two guides is kept as written");
        expect(splitGuideUrls(two.epgUrl) == V{L"https://a.example/epg.xml.gz", L"https://b.example/x.xml"},
               "splitGuideUrls: two comma-separated guides -> two links, in order");
        expect(splitGuideUrls(L"http://h.example/xmltv.php?username=u&password=p") ==
                       V{L"http://h.example/xmltv.php?username=u&password=p"} &&
                   splitGuideUrls(L"  http://h.example/g.xml \t") == V{L"http://h.example/g.xml"},
               "splitGuideUrls: one link stays one (trimmed)");
        expect(splitGuideUrls(L"http://a/x.php?ids=1,2,3&k=http") == V{L"http://a/x.php?ids=1,2,3&k=http"} &&
                   splitGuideUrls(L"http://a/x.xml,httpx://b/y.xml") == V{L"http://a/x.xml,httpx://b/y.xml"} &&
                   splitGuideUrls(L"http://a/x.xml,ftp://b/y.xml") == V{L"http://a/x.xml,ftp://b/y.xml"} &&
                   splitGuideUrls(L"http://a/x.xml,http:/b") == V{L"http://a/x.xml,http:/b"},
               "splitGuideUrls: a comma not followed by http(s):// stays inside the link");
        expect(splitGuideUrls(L"http://a/x.xml , HTTPS://b/y.xml,,\thttp://c/z.xml") ==
                       V{L"http://a/x.xml", L"HTTPS://b/y.xml", L"http://c/z.xml"} &&
                   splitGuideUrls(L"http://a/x.xml http://b/y.xml") == V{L"http://a/x.xml", L"http://b/y.xml"},
               "splitGuideUrls: a run of commas and spaces separates (scheme in any case)");
        expect(splitGuideUrls(L"http://a/x.xml,http://b/y.xml,http://a/x.xml") ==
                       V{L"http://a/x.xml", L"http://b/y.xml"} &&
                   splitGuideUrls(L"").empty() && splitGuideUrls(L" \t ").empty() &&
                   splitGuideUrls(L"http://a/x.xml,") == V{L"http://a/x.xml,"},
               "splitGuideUrls: a repeat dropped; blank = none; ONE link's trailing comma is left as written");
        expect(splitGuideUrls(L"https://a/x.xml.gz,https://b/y.xml.gz,") ==
                       V{L"https://a/x.xml.gz", L"https://b/y.xml.gz"} &&
                   splitGuideUrls(L"http://a/x.xml,,http://a/x.xml ,") == V{L"http://a/x.xml"} &&
                   splitGuideUrls(L"EPG Link : http://h/xmltv.php?username=u&password=p") ==
                       V{L"http://h/xmltv.php?username=u&password=p"} &&
                   splitGuideUrls(L"EPG: http://a/x.xml, http://b/y.xml") == V{L"http://a/x.xml", L"http://b/y.xml"},
               "splitGuideUrls: a list drops a label before its first link and separators after its last");

        // Merging: a channel's programmes come from the FIRST guide that lists it.
        auto prog = [](const wchar_t* ch, const wchar_t* title) {
            Programme p;
            p.channelId = ch;
            p.title = title;
            p.startUtc = 1000;
            return p;
        };
        std::vector<std::vector<Programme>> guides(3);
        // The first guide spells a channel "One.UK@HD", a later one "one.uk": the SAME channel only once
        // both are normalised, as the guide joins them.
        guides[0] = {prog(L"One.UK@HD", L"A1"), prog(L"One.UK@HD", L"A2"), prog(L"two.uk", L"A3")};
        // Out of channel order on purpose: the merge must not assume a guide groups its channels.
        guides[1] = {prog(L"three.uk", L"B1"), prog(L"one.uk", L"B2"), prog(L"three.uk", L"B3")};
        // Starts with guide 1's last channel: a per-channel cache carried across guides would keep it.
        guides[2] = {prog(L"three.uk", L"C1"), prog(L"Two.UK", L"C2"), prog(L"four.uk", L"C3")};
        const GuideMerge m = mergeGuideSources(std::move(guides));
        std::wstring titles;
        for (const auto& p : m.programmes) titles += p.title + L" ";
        expect(titles == L"A1 A2 A3 B1 B3 C3 ",
               "mergeGuideSources: each channel from the first guide listing it, in order (got " +
                   utf8FromWide(titles) + ")");
        expect(m.kept == std::vector<size_t>{3, 2, 1} && m.dropped == std::vector<size_t>{0, 1, 2},
               "mergeGuideSources: per-guide kept 3/2/1, left out 0/1/2 (ids as the guide joins them: "
               "case and @suffix ignored)");
        std::vector<std::vector<Programme>> one(1);
        one[0] = {prog(L"x", L"X1"), prog(L"x", L"X2")};
        const GuideMerge m1 = mergeGuideSources(std::move(one));
        expect(m1.programmes.size() == 2 && m1.programmes[1].title == L"X2" && m1.kept == std::vector<size_t>{2} &&
                   m1.dropped == std::vector<size_t>{0} && mergeGuideSources({}).programmes.empty(),
               "mergeGuideSources: one guide passes through whole; none gives nothing");
        // A programme the store would not keep (no readable start) claims no channel.
        std::vector<std::vector<Programme>> unreadable(2);
        Programme noStart = prog(L"five.uk", L"F0");
        noStart.startUtc = 0;
        Programme orphan = prog(L"six.uk", L"S1");  // listed by no guide with a readable start
        orphan.startUtc = 0;
        Programme alsoNoStart = prog(L"five.uk", L"F2");  // on a channel its own guide owns
        alsoNoStart.startUtc = 0;
        unreadable[0] = {noStart};
        unreadable[1] = {prog(L"five.uk", L"F1"), alsoNoStart, orphan};
        const GuideMerge mu = mergeGuideSources(std::move(unreadable));
        std::wstring ut;
        for (const auto& p : mu.programmes) ut += p.title + L" ";
        expect(ut == L"F0 F1 " && mu.kept == std::vector<size_t>{1, 1} && mu.dropped == std::vector<size_t>{0, 2},
               "mergeGuideSources: a programme with no readable start claims no channel (the next guide's is "
               "taken; the first guide still passes whole), and a later guide's is left out (got " +
                   utf8FromWide(ut) + ")");

        // Set Guide URL: a typed LIST is kept whole; anything else keeps one address (the old rules).
        expect(guideUrlList(L"http://a.example/x.xml, https://b.example/y.xml.gz", L"") ==
                       L"http://a.example/x.xml,https://b.example/y.xml.gz" &&
                   guideUrlList(L"EPG: http://a.example/x.xml, http://b.example/y.xml", L"") ==
                       L"http://a.example/x.xml,http://b.example/y.xml",
               "guideUrlList: a list of guide links (a label before it dropped) -> joined with commas");
        expect(guideUrlList(L"http://a.example/x.xml", L"").empty() &&
                   guideUrlList(L"http://h/get.php?username=u&password=p http://h/xmltv.php?username=u&password=p",
                                L"")
                       .empty() &&
                   guideUrlList(L"http://host:8080/c/ http://host:8080/xmltv.php?username=U&password=P", L"").empty() &&
                   guideUrlList(L"https://prov.example/epg.xml.gz https://prov.example/", L"").empty(),
               "guideUrlList: one link, or a playlist, portal or website link beside a guide link -> not a list");
        expect(guideUrlList(L"http://h/epg1, http://h/epg2", L"http://h/epg1,http://h/epg2") ==
                       L"http://h/epg1,http://h/epg2" &&
                   guideUrlList(L"http://h/epg1,http://h/epg2, https://x.example/y.xml", L"http://h/epg1,http://h/epg2") ==
                       L"http://h/epg1,http://h/epg2,https://x.example/y.xml" &&
                   guideUrlList(L"http://h/epg1,http://h/epg3", L"http://h/epg1,http://h/epg2").empty(),
               "guideUrlList: the playlist's stored links are kept whatever their shape; a new one must look like "
               "a guide link");
        const std::wstring storedWithPlaylist = L"http://h/get.php?username=u&password=p,http://h/xmltv.php";
        expect(guideUrlList(storedWithPlaylist, storedWithPlaylist).empty(),
               "guideUrlList: a stored list with a playlist link in it is not kept as a list (the prompt's one-address "
               "rules then take the guide link)");
    }

    out("== libVLC log: routine HTTP/2 resets (Win32 VlcLogFilter) ==\n");
    {
        // The two libVLC 3.0.23 lines ("local stream %u error: %s (0x%X)", logged at ERROR) as the owner's
        // log shows them.
        expect(isRoutineH2Reset("local stream 19 error: Cancellation (0x8)") &&
                   isRoutineH2Reset("local stream 27 error: Stream closed (0x5)") &&
                   isRoutineH2Reset("local stream 4294967295 error: Cancellation (0x8)") &&
                   isRoutineH2Reset("local stream 1 error: Stream closed (0x5)"),
               "VlcLogFilter: local Cancellation (0x8) / Stream closed (0x5) resets are routine");
        expect(!isRoutineH2Reset("peer stream 19 error: Cancellation (0x8)") &&
                   !isRoutineH2Reset("local stream 19 error: Protocol error (0x1)") &&
                   !isRoutineH2Reset("local stream 19 error: Internal error (0x2)") &&
                   !isRoutineH2Reset("local stream 19 error: Cancellation (0x5)") &&
                   !isRoutineH2Reset("local stream 19 error: Stream closed (0x8)"),
               "VlcLogFilter: a peer reset, another code, or a name/code mismatch is not routine");
        expect(!isRoutineH2Reset("local stream  error: Cancellation (0x8)") &&
                   !isRoutineH2Reset("local stream 12345678901 error: Cancellation (0x8)") &&
                   !isRoutineH2Reset("local stream 19 error: Cancellation (0x8) ") &&
                   !isRoutineH2Reset("local stream 19 error: Cancellation") &&
                   !isRoutineH2Reset("xlocal stream 19 error: Cancellation (0x8)") &&
                   !isRoutineH2Reset("local stream 19 shut down") && !isRoutineH2Reset(""),
               "VlcLogFilter: no number, an over-long one, extra text or a cut line is not matched");
    }

    out("== Log masking + pasted guide URL (Win32 UrlRedact) ==\n");
    {
        // A guide/playlist URL: credential-named query values are masked with no registration.
        const std::wstring epgLine =
            L"set epg_url for playlist id=3 to \"http://h.example:8080/xmltv.php?username=alice123&password=s3cretPW\"";
        const std::wstring m1 = redactUrls(epgLine, {});
        expect(m1 == L"set epg_url for playlist id=3 to \"http://h.example:8080/xmltv.php?username=***&password=***\"",
               "query username/password masked; host, path and quotes kept");
        expect(redactUrls(L"http://h/x?PassWord=xyz1234&type=m3u_plus&action=get_live_streams", {}) ==
                   L"http://h/x?PassWord=***&type=m3u_plus&action=get_live_streams",
               "param names case-insensitive; non-credential params kept");
        expect(redactUrls(L"http://h/x?user=ab", {}) == L"http://h/x?user=***",
               "a credential-named value is masked whatever its length");

        // A login in a path the shape rules do not recognise needs registration.
        const std::vector<std::wstring> creds =
            urlCredentials(L"http://h/get.php?username=alice123&password=s3cretPW&type=m3u_plus");
        expect(creds.size() == 2 && creds[0] == L"alice123" && creds[1] == L"s3cretPW",
               "urlCredentials: username + password from the query (got " + std::to_string(creds.size()) + ")");
        expect(redactUrls(L"play: http://h:80/alice123/s3cretPW/index.m3u8", creds) ==
                   L"play: http://h:80/***/***/index.m3u8",
               "registered login masked in a path that is not a stream shape");

        // The spelling XtreamClient writes into a stream path is registered from the playlist URL
        // alone (pins encodeLikeXtream to XtreamClient's encoder), so last session's log is masked
        // at startup even where it quotes the path without its scheme.
        {
            const std::wstring pl =
                L"http://h:8080/get.php?username=us%21er9&password=p%40ss+w0rd%23&type=m3u_plus";
            XtreamCreds xc;
            expect(parseXtreamPlaylistUrl(pl, xc), "pin: the tricky playlist URL parses");
            const std::wstring movie = xtreamMovieUrl(xc, 77, L"mkv");
            const size_t pathAt = movie.find(L'/', movie.find(L"://") + 3);
            const std::wstring bare = L"open failed for " + movie.substr(pathAt);  // no scheme
            const std::wstring masked = redactUrls(bare, urlCredentials(pl));
            expect(!movie.empty() && masked == L"open failed for /movie/***/***/77.mkv",
                   "pin: XtreamClient's path spelling of a special-character login is registered");
        }
        expect(redactUrls(L"http://h/x?username=abcd&password=ab#cdef", {}) ==
                   L"http://h/x?username=***&password=***",
               "a '#' inside a query value does not end it (XtreamClient reads past it)");
        expect(redactUrls(L"alice123 opened http://h/alice123/x", creds) == L"*** opened http://h/***/x",
               "a registered login is masked anywhere in the line, not only in a URL");
        expect(redactUrls(L"http stream error for /alice123/s3cretPW/12345.ts", creds) ==
                   L"http stream error for /***/***/12345.ts",
               "...including a stream path quoted without its scheme");
        expect(redactUrls(L"a plain line, no secrets", creds) == L"a plain line, no secrets",
               "a line with no URL and no registered login is returned unchanged");
        expect(redactUrls(L"a http://h/?password=abcd1 b http://g/x?user=efgh2&q=1 c", {}) ==
                   L"a http://h/?password=*** b http://g/x?user=***&q=1 c",
               "every URL on a line is masked (no registered secrets: the URL scan alone)");
        expect(redactUrls(L"x https://bob:hunter22@host/p y", {}) == L"x https://***@host/p y",
               "user-info masked");

        // Xtream stream paths are masked by shape, with nothing registered.
        expect(redactUrls(L"play: http://h:8080/abcuser/abcpass/123456", {}) ==
                   L"play: http://h:8080/***/***/123456",
               "stream path /USER/PASS/123 masked unregistered");
        expect(redactUrls(L"http://h/live/abcuser/abcpass/123456.ts http://h/movie/abcuser/abcpass/77.mkv", {}) ==
                   L"http://h/live/***/***/123456.ts http://h/movie/***/***/77.mkv",
               "/live/ and /movie/ stream paths masked unregistered");
        expect(redactUrls(L"http://h/timeshift/u1234/p1234/60/2026-09-24:10-00/123.ts", {}) ==
                   L"http://h/timeshift/***/***/60/2026-09-24:10-00/123.ts",
               "/timeshift/ path: only the two login segments masked");
        expect(redactUrls(L"https://cdn.x/a/b/playlist.m3u8 http://h/x/12.ts http://h/a/b/c/12.ts", {}) ==
                   L"https://cdn.x/a/b/playlist.m3u8 http://h/x/12.ts http://h/a/b/c/12.ts",
               "non-stream shapes untouched (non-numeric last segment; 2 segments; 4 without a kind)");
        expect(redactUrls(L"see http://h/abcuser/abcpass/123.ts, ok (http://h/abcuser/abcpass/9)", {}) ==
                   L"see http://h/***/***/123.ts, ok (http://h/***/***/9)",
               "stream shape still recognised with the sentence's punctuation after it");
        expect(redactUrls(L"http://a/e.xml,http://u1:pw12@b/abcuser/abcpass/1.ts", {}) ==
                   L"http://a/e.xml,http://***@b/***/***/1.ts",
               "two URLs run together are analysed separately");
        expect(redactUrls(L"http://h/x?password=abcd;ef&type=m3u_plus", {}) ==
                   L"http://h/x?password=***&type=m3u_plus",
               "';' is part of a query value, not a separator");
        expect(redactUrls(L"http://h/x?u=1&amp;password=abcd12", {}) == L"http://h/x?u=1&amp;password=***",
               "an HTML-escaped &amp;password= still counts");
        expect(redactUrls(L"alive=1 live /live/ x", { L"live" }) == L"alive=1 *** /***/ x",
               "a registered login is masked only as a whole token (not inside 'alive')");
        expect(redactUrls(L"u=http%3A%2F%2Fh%2Falice123%2Fx", creds) == L"u=http%3A%2F%2Fh%2F***%2Fx",
               "...where a %XX escape before it counts as a boundary");
        // A stream path's login is registered only for an account already known.
        const std::vector<std::wstring> sc =
            streamLoginToRegister(L"http://h/movie/abcuser/ab%20cd12/9.mkv", { L"abcuser" });
        auto scHas = [&sc](const wchar_t* v) { return std::find(sc.begin(), sc.end(), v) != sc.end(); };
        expect(sc.size() == 3 && scHas(L"abcuser") && scHas(L"ab%20cd12") && scHas(L"ab cd12"),
               "streamLoginToRegister: a known account's path login, as written and decoded");
        expect(streamLoginToRegister(L"http://h/movie/abcuser/abcpass/9.mkv", {}).empty() &&
                   streamLoginToRegister(L"http://h/stream/channel/5.ts", { L"alice123" }).empty(),
               "streamLoginToRegister: nothing for an unknown account or a lookalike (no ordinary words)");
        expect(urlCredentials(L"http://h/live/abcuser/abcpass/1.ts").empty(),
               "urlCredentials never returns a stream path's segments");
        const std::vector<std::wstring> plus = urlCredentials(L"http://h/?password=ab+cd12");
        expect(std::find(plus.begin(), plus.end(), L"ab+cd12") != plus.end() &&
                   std::find(plus.begin(), plus.end(), L"ab cd12") != plus.end(),
               "urlCredentials: a query value also with '+' read as a space");
        expect(redactUrls(L"http://h/live/chan1/123.m3u8 and http://h/hls/live/123.m3u8", {}) ==
                   L"http://h/live/chan1/123.m3u8 and http://h/***/***/123.m3u8",
               "3 segments starting with a kind word are not /USER/PASS/123; any other 3 are "
               "(masked in that line only - the documented cost)");
        expect(redactUrls(L"udp://@239.1.1.1:1234 rtp://@232.0.0.1:5000", {}) ==
                   L"udp://@239.1.1.1:1234 rtp://@232.0.0.1:5000",
               "an empty user-info (multicast) is not masked");
        expect(redactUrls(L"x!abc123 y and pass!x", { L"!abc123", L"pass!" }) == L"x*** y and ***x",
               "a secret's punctuation edge matches whatever is beside it");
        {
            std::wstring big;
            for (int k = 0; k < 200000; ++k) big += L" alice123";
            const auto t0 = std::chrono::steady_clock::now();
            const std::wstring masked = redactUrls(big, { L"alice123" });
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            expect(masked.find(L"alice123") == std::wstring::npos && masked.size() == 200000u * 4u &&
                       ms < 2000,
                   "200,000 hits masked in one pass (" + std::to_string(ms) + " ms; an in-place loop took seconds)");
        }
        expect(redactUrls(L"http://h/ab/cd/x.ts ab", { L"ab" }) == L"http://h/ab/cd/x.ts ab",
               "a registered secret under 4 chars is ignored");
        expect(urlCredentials(L"http://h/?username=ab&password=abc").empty(),
               "urlCredentials skips values under 4 chars");
        const std::vector<std::wstring> enc = urlCredentials(L"http://h/?username=u%40mail&password=p%2Bw0rd");
        auto has = [&enc](const wchar_t* v) { return std::find(enc.begin(), enc.end(), v) != enc.end(); };
        expect(has(L"u%40mail") && has(L"u@mail") && has(L"p%2Bw0rd") && has(L"p+w0rd"),
               "urlCredentials returns the raw AND the percent-decoded form");
        const std::vector<std::wstring> ui = urlCredentials(L"ftp://bob:hunter22@host/");
        expect(ui.size() == 1 && ui[0] == L"hunter22",
               "urlCredentials: user-info password kept, the 3-char user skipped");

        // Set Guide URL: keep just the address out of whatever was pasted.
        expect(extractHttpUrl(L"EPG Link : http://h.example/xmltv.php?username=a&password=b") ==
                   L"http://h.example/xmltv.php?username=a&password=b",
               "extractHttpUrl: a provider email line yields just the address");
        expect(extractHttpUrl(L"  https://h/x.php?password=Secret!.  ") == L"https://h/x.php?password=Secret!.",
               "extractHttpUrl: a lone address is kept exactly as typed (a password may end in ! or .)");
        expect(extractHttpUrl(L"Guide: https://h/x.xml.gz.") == L"https://h/x.xml.gz",
               "extractHttpUrl: an address in prose loses the sentence's full stop");
        expect(extractHttpUrl(L"(see http://h/guide)") == L"http://h/guide",
               "extractHttpUrl: an unmatched closing parenthesis dropped");
        expect(extractHttpUrl(L"http://h/a_(b)") == L"http://h/a_(b)",
               "extractHttpUrl: a matched parenthesis kept");
        expect(extractHttpUrl(L"<http://h/g>") == L"http://h/g", "extractHttpUrl: angle brackets end it");
        expect(extractHttpUrl(L"HTTP://H/G") == L"HTTP://H/G", "extractHttpUrl: scheme case-insensitive, kept as typed");
        expect(extractHttpUrl(L"x https://a/1 then http://b/2") == L"https://a/1",
               "extractHttpUrl: the FIRST address wins, https or http");
        expect(extractHttpUrl(L"no address here").empty() && extractHttpUrl(L"http://").empty() &&
                   extractHttpUrl(L"ftp://h/x").empty(),
               "extractHttpUrl: none, a bare scheme, or a non-http scheme -> empty");
        // ...and warn when what was pasted is the PLAYLIST link.
        expect(looksLikePlaylistUrl(L"http://h:80/get.php?username=u&password=p&type=m3u_plus&output=ts") &&
                   looksLikePlaylistUrl(L"http://h/GET.PHP?username=u") &&
                   looksLikePlaylistUrl(L"https://h/list/playlist.m3u") &&
                   looksLikePlaylistUrl(L"https://h/live/index.M3U8?token=1") &&
                   looksLikePlaylistUrl(L"http://h/panel_api.php?type=m3u&u=1") &&
                   looksLikePlaylistUrl(L"http://h/x.php?a=1&type=m3u_plus#frag") &&
                   looksLikePlaylistUrl(L"http://h:8080/playlist/user/pass/m3u_plus") &&
                   looksLikePlaylistUrl(L"http://h/playlist/user/pass/M3U?output=ts"),
               "looksLikePlaylistUrl: get.php, the path form, .m3u/.m3u8 and type=m3u[_plus] flagged");
        expect(!looksLikePlaylistUrl(L"http://h/xmltv.php?username=u&password=p") &&
                   !looksLikePlaylistUrl(L"https://h/guide.xml") && !looksLikePlaylistUrl(L"https://h/epg.xml.gz") &&
                   !looksLikePlaylistUrl(L"https://h/epg.gz?type=m3u") && !looksLikePlaylistUrl(L"https://h/epg") &&
                   !looksLikePlaylistUrl(L"http://h/x.php?type=m3u8") &&
                   !looksLikePlaylistUrl(L"http://h/x.php?subtype=m3u") &&
                   !looksLikePlaylistUrl(L"http://h/get.php.xml"),
               "looksLikePlaylistUrl: guide shapes (xmltv.php, .xml, .gz), unknowns and near-misses not flagged");
        expect(looksLikeGuideUrl(L"http://h/xmltv.php?username=u&password=p") &&
                   looksLikeGuideUrl(L"https://h/EPG.XML.GZ?x=1#f") && looksLikeGuideUrl(L"https://h/guide.xml") &&
                   !looksLikeGuideUrl(L"http://h/c/") && !looksLikeGuideUrl(L"http://h/get.php?type=m3u") &&
                   !looksLikeGuideUrl(L"http://h/x.php?file=a.xml"),
               "looksLikeGuideUrl: the clear guide shapes only (the path, not the query)");
    }

    out("== SQLite store ==\n");
    // Isolate to a temp dir; wipe any prior run.
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"rabbitears_selftest";
    _wputenv_s(L"RABBITEARS_DATA_DIR", dir.c_str());
    const std::wstring dbPath = Database::defaultDbPath();
    DeleteFileW(dbPath.c_str());
    DeleteFileW((dbPath + L"-wal").c_str());
    DeleteFileW((dbPath + L"-shm").c_str());

    Database db;
    std::wstring err;
    expect(db.open(dbPath, &err), "database opens" + (err.empty() ? "" : " (" + utf8FromWide(err) + ")"));

    const long long pid = db.addPlaylist(L"Test", L"http://x", true, 1000);
    expect(pid > 0, "addPlaylist returns id");
    const int n = db.bulkInsertChannels(pid, doc.channels, 1000);
    expect(n == 4, "bulkInsertChannels inserted 4 (got " + std::to_string(n) + ")");

    auto chans = db.channelsByPlaylist(pid);
    expect(chans.size() == 4, "channelsByPlaylist returns 4");

    auto groups = db.listGroups();
    expect(hasGroup(groups, L"Movies") && hasGroup(groups, L"News;Local") && hasGroup(groups, L"Sports"),
           "listGroups has Movies/News;Local/Sports");

    auto byLcn = db.channelByLcn(12);
    expect(byLcn && byLcn->name == L"Bee TV", "channelByLcn(12) -> Bee TV");

    if (byLcn) {
        auto byId = db.channelById(byLcn->id);
        expect(byId && byId->name == L"Bee TV", "channelById round-trips the primary key");
    }
    expect(!db.channelById(999999), "channelById(unknown) -> nullopt");

    expect(hasChannelNamed(db.searchChannels(L"bee"), L"Bee TV"), "searchChannels('bee') finds Bee TV");

    const long long chanOneId = findId(chans, L"Channel, One");
    db.toggleFavourite(chanOneId);
    expect(db.favourites().size() == 1, "toggleFavourite -> 1 favourite");

    db.setChannelNumber(chanOneId, 5);
    auto byLcn5 = db.channelByLcn(5);
    expect(byLcn5 && byLcn5->name == L"Channel, One", "setChannelNumber(5) -> channelByLcn(5)");

    // Idempotent refresh: re-insert the same parse; count stays 4 and user data (fav/lcn) survives.
    const int n2 = db.bulkInsertChannels(pid, doc.channels, 2000);
    expect(n2 == 4, "re-insert reports 4 (upsert)");
    expect(db.channelsByPlaylist(pid).size() == 4, "still 4 channels after refresh (deduped)");
    expect(db.favourites().size() == 1, "favourite preserved across refresh");
    expect(db.channelByLcn(5) && db.channelByLcn(5)->name == L"Channel, One",
           "custom LCN preserved across refresh");

    db.setSetting(L"volume", L"80");
    auto vol = db.getSetting(L"volume");
    expect(vol && *vol == L"80", "settings get/set round-trip");

    out("== EPG store ==\n");
    {
        const long long epgPid =
            db.addPlaylist(L"Guide", L"http://x/pl", true, 1000, L"http://x/epg.xml.gz");
        expect(epgPid > 0, "addPlaylist with epgUrl");
        std::wstring storedEpg;
        for (const auto& pl : db.listPlaylists())
            if (pl.id == epgPid) storedEpg = pl.epgUrl;
        expect(storedEpg == L"http://x/epg.xml.gz", "epg_url persisted + read back via listPlaylists");

        // Custom EPG-URL override: point Refresh Guide at a better guide than the M3U's x-tvg-url.
        db.setPlaylistEpgUrl(epgPid, L"http://x/override.xml.gz");
        std::wstring overEpg;
        for (const auto& pl : db.listPlaylists())
            if (pl.id == epgPid) overEpg = pl.epgUrl;
        expect(overEpg == L"http://x/override.xml.gz", "setPlaylistEpgUrl overrides the guide URL");
        db.setPlaylistEpgUrl(epgPid, L"");  // clearing resets it back to the original for the rows below
        std::wstring clearedEpg = L"unset";
        for (const auto& pl : db.listPlaylists())
            if (pl.id == epgPid) clearedEpg = pl.epgUrl;
        expect(clearedEpg.empty(), "setPlaylistEpgUrl(\"\") clears the override");
        db.setPlaylistEpgUrl(epgPid, L"http://x/epg.xml.gz");  // restore for downstream programme tests

        auto mk = [](const wchar_t* ch, long long s, long long e, const wchar_t* t) {
            Programme p;
            p.channelId = ch;
            p.startUtc = s;
            p.stopUtc = e;
            p.title = t;
            return p;
        };
        const std::vector<Programme> progs = {mk(L"cnn.us", 1000, 2000, L"Morning"),
                                              mk(L"cnn.us", 2000, 3000, L"Noon"),
                                              mk(L"cnn.us", 3000, 4000, L"Evening"),
                                              mk(L"bbc.uk", 1500, 2500, L"Football")};
        const int storedN = db.bulkInsertProgrammes(epgPid, progs, 9999);
        expect(storedN == 4, "bulkInsertProgrammes stored 4 (got " + std::to_string(storedN) + ")");

        // At t=2500, "Noon" (2000..3000) is airing and "Evening" is next.
        const auto nn = db.nowNext(epgPid, L"cnn.us", 2500);
        expect(nn.size() == 2 && nn[0].title == L"Noon" && nn[1].title == L"Evening",
               "nowNext returns the airing programme + the following one");

        // Window [1800,2200) overlaps Morning + Noon (cnn) + Football (bbc) = 3.
        expect(db.programmesInWindow(epgPid, 1800, 2200).size() == 3,
               "programmesInWindow returns overlapping rows across channels");

        // A refresh is authoritative: re-inserting a smaller batch replaces the old one.
        const std::vector<Programme> fewer = {mk(L"cnn.us", 1000, 2000, L"Only")};
        expect(db.bulkInsertProgrammes(epgPid, fewer, 9999) == 1, "refresh re-inserts (1 row)");
        expect(db.programmesInWindow(epgPid, 0, 100000).size() == 1,
               "old programmes cleared on refresh (authoritative)");

        // FK cascade: deleting the playlist drops its guide.
        db.deletePlaylist(epgPid);
        expect(db.programmesInWindow(epgPid, 0, 100000).empty(),
               "ON DELETE CASCADE removes the playlist's programmes");
    }

    out("== Programme search (schema v10, FTS5) ==\n");
    {
        using State = Database::ProgrammeSearchState;
        const std::wstring spath = dir + L"\\search_selftest.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((spath + sfx).c_str());
        const long long now = 1'800'000'000;  // a fixed "now": everything below is relative to it
        auto mk = [](const wchar_t* ch, long long s, long long e, const wchar_t* t, const wchar_t* d) {
            Programme p;
            p.channelId = ch;
            p.startUtc = s;
            p.stopUtc = e;
            p.title = t;
            p.descr = d;
            return p;
        };
        auto titles = [](const std::vector<Database::ProgrammeHit>& hs) {
            std::wstring s;
            for (const auto& h : hs) s += (s.empty() ? L"" : L"|") + h.programme.title;
            return s;
        };
        auto chan = [](const wchar_t* name, const wchar_t* tvg, const wchar_t* url) {
            ParsedChannel c;
            c.name = name;
            c.tvgId = tvg;
            c.streamUrl = url;
            return c;
        };
        long long p1 = 0, p2 = 0;
        {
            Database sdb;
            expect(sdb.open(spath), "search: a fresh DB opens");
            expect(sdb.programmeSearchState() == State::NeedsRebuild,
                   "search: a fresh DB reaches v10 (tables exist, index not built yet)");
            p1 = sdb.addPlaylist(L"P1", L"http://p1", true, 1000, L"http://p1/epg");
            p2 = sdb.addPlaylist(L"P2", L"http://p2", true, 1000, L"http://p2/epg");
            sdb.bulkInsertChannels(p1, {chan(L"CBC Toronto", L"CBCToronto.ca@HD", L"http://s/1"),
                                        chan(L"Global", L"Global.ca", L"http://s/2"),
                                        chan(L"ERT", L"Ert.gr", L"http://s/3"),
                                        chan(L"BBC", L"bbc.uk", L"http://s/4")},
                                   1000);
            sdb.bulkInsertChannels(p2, {chan(L"Disabled Chan", L"dis.xx", L"http://s/5")}, 1000);
            std::vector<Programme> g1 = {
                mk(L"cbctoronto.ca", now + 100, now + 200, L"Toronto Tonight", L"local news"),
                mk(L"global.ca", now + 300, now + 400, L"The Québec Hour", L"a tour of Montréal"),
                mk(L"ert.gr", now + 500, now + 600, L"ΕΛΛΑΔΑ Σήμερα", L""),
                mk(L"ert.gr", now + 610, now + 620, L"ΣΉΜΕΡΑ", L""),    // a capital with a tonos
                mk(L"ert.gr", now + 630, now + 640, L"Ο κόσμος", L""),  // a final sigma
                mk(L"cbctoronto.ca", now - 900, now - 100, L"Past Toronto Show", L"already over"),
                mk(L"unknown.xx", now + 100, now + 200, L"Hidden Toronto", L"no such channel"),
                mk(L"bbc.uk", now + 900, now + 999, L"Doctor Who", L"the doctor travels in time"),
                mk(L"bbc.uk", now + 700, now + 800, L"Who Knows", L"a quiz about the doctor"),
                mk(L"bbc.uk", now + 50, now + 60, L"Crime (Beat) \"AND\" OR*", L"literal syntax"),
            };
            for (int k = 0; k < 30; ++k)  // 30 upcoming "Loop" shows on an allowed channel...
                g1.push_back(mk(L"global.ca", now + 1000 + k, now + 2000 + k, L"Loop Show", L""));
            for (int k = 0; k < 5; ++k)   // ...and 5 EARLIER ones the user cannot play
                g1.push_back(mk(L"unknown.xx", now + 10 + k, now + 20 + k, L"Loop Hidden", L""));
            expect(sdb.bulkInsertProgrammes(p1, g1, 5000) == static_cast<int>(g1.size()),
                   "search: fixture guide stored");
            expect(sdb.bulkInsertProgrammes(p2, {mk(L"dis.xx", now + 100, now + 200,
                                                    L"Toronto Disabled", L"")}, 5000) == 1,
                   "search: second playlist's guide stored");
            expect(sdb.rebuildProgrammeIndex() && sdb.programmeSearchState() == State::Ready,
                   "search: rebuildProgrammeIndex -> Ready");
            // Load the channel set while P2 is still enabled, THEN disable it: its channel stays in
            // the set, so only the query's own enabled-playlist guard can drop its programme.
            expect(sdb.refreshProgrammeSearchChannels(), "search: channel set loaded");
            sdb.setPlaylistEnabled(p2, false);

            auto r = sdb.searchProgrammes(L"ronto", now, 200);
            expect(titles(r) == L"Toronto Tonight",
                   "search: title substring; past, unknown-channel and disabled-playlist rows dropped (got " +
                       utf8FromWide(titles(r)) + ")");
            expect(r.size() == 1 && r[0].inTitle &&
                       r[0].markedTitle.find(L'\x02') != std::wstring::npos &&
                       r[0].markedTitle.find(L'\x03') != std::wstring::npos,
                   "search: a title match is marked (U+0002 ... U+0003)");
            r = sdb.searchProgrammes(L"quebec", now, 200);
            expect(titles(r) == L"The Québec Hour",
                   "search: accent-insensitive title ('quebec' finds 'Québec')");
            expect(r.size() == 1 && r[0].markedTitle == L"The \x02Québec\x03 Hour",
                   "search: ... and marks the accented 'Québec' it found");
            r = sdb.searchProgrammes(L"ελλαδα", now, 200);
            expect(!r.empty(), "search: non-Latin case folding (Greek lower finds upper)");
            expect(r.size() == 1 && r[0].markedTitle == L"\x02ΕΛΛΑΔΑ\x03 Σήμερα",
                   "search: ... and marks the upper-case Greek it found");
            r = sdb.searchProgrammes(L"σήμερα", now, 200);
            expect(titles(r) == L"ΕΛΛΑΔΑ Σήμερα|ΣΉΜΕΡΑ" && r[0].markedTitle == L"ΕΛΛΑΔΑ \x02Σήμερα\x03" &&
                       r[1].markedTitle == L"\x02ΣΉΜΕΡΑ\x03",
                   "search: a Greek word with a tonos finds AND marks its capitals (Ή = ή) (got " +
                       utf8FromWide(titles(r)) + ")");
            r = sdb.searchProgrammes(L"ΚΌΣΜΟΣ", now, 200);
            expect(titles(r) == L"Ο κόσμος" && r[0].markedTitle == L"Ο \x02κόσμος\x03",
                   "search: Greek capitals find AND mark a final sigma (Σ = ς) (got " + utf8FromWide(titles(r)) +
                       ")");
            r = sdb.searchProgrammes(L"montreal", now, 200);
            expect(r.size() == 1 && !r[0].inTitle && !r[0].snippet.empty(),
                   "search: a description word matches accent-insensitively ('montreal' -> 'Montréal')");
            expect(r.size() == 1 && r[0].snippet == L"a tour of \x02Montréal\x03",
                   "search: ... and the snippet marks 'Montréal'");
            // searchFold's Latin edges: accents dropped, letters of their own kept (lower-cased).
            expect(searchFold(L'É') == L'e' && searchFold(L'ç') == L'c' && searchFold(L'Ł') == L'l' &&
                       searchFold(L'Ÿ') == L'y' && searchFold(L'ÿ') == L'y' && searchFold(L'Ĺ') == L'l' &&
                       searchFold(L'ž') == L'z' && searchFold(L'ſ') == L's',
                   "searchFold: Latin accents fold to the base letter");
            expect(searchFold(L'Æ') == L'æ' && searchFold(L'Œ') == L'œ' && searchFold(L'Ĳ') == L'ĳ' &&
                       searchFold(L'ß') == L'ß' && searchFold(L'×') == L'×' && searchFold(L'÷') == L'÷' &&
                       searchFold(L'ı') == L'ı' && searchFold(L'ĸ') == L'ĸ',
                   "searchFold: ligatures and letters of their own keep their identity");
            expect(searchFold(L'Σ') == L'σ' && searchFold(L'Ж') == L'ж' && searchFold(L'Ё') == L'ё' &&
                       searchFold(L'東') == L'東' && searchFold(L'Z') == L'z' && searchFold(L'-') == L'-',
                   "searchFold: Greek + Cyrillic case; CJK and punctuation unchanged");
            expect(searchFold(L'Ά') == L'ά' && searchFold(L'Έ') == L'έ' && searchFold(L'Ί') == L'ί' &&
                       searchFold(L'Ό') == L'ό' && searchFold(L'Ώ') == L'ώ' && searchFold(L'Ϋ') == L'ϋ' &&
                       searchFold(L'ς') == L'σ' && searchFold(L'ά') == L'ά',
                   "searchFold: Greek as FTS5 folds it (case only, the tonos kept; final sigma = sigma)");
            expect(searchFold(L'Ș') == L's' && searchFold(L'ș') == L's' && searchFold(L'Ț') == L't' &&
                       searchFold(L'ț') == L't',
                   "searchFold: Romanian comma-below letters");
            expect(searchFold(L'µ') == L'μ' && searchFold(L'Ґ') == L'ґ' && searchFold(L'ґ') == L'ґ',
                   "searchFold: micro sign and Ukrainian Ґ, as FTS5 folds them");
            r = sdb.searchProgrammes(L"local", now, 200);
            expect(r.size() == 1 && !r[0].inTitle &&
                       r[0].snippet == L"\x02local\x03 news",
                   "search: a description-only match carries a marked snippet");
            expect(r.size() == 1 && r[0].channelName == L"CBC Toronto" && r[0].channelTvgId == L"CBCToronto.ca@HD",
                   "search: a hit names the user's channel and its FULL tvg-id (for Play/Schedule)");
            {  // the TV Guide's coverage count: distinct guide ids, as the guide joins them, live only
                const long long p3 = sdb.addPlaylist(L"P3", L"http://p3", true, 1000);
                ParsedChannel mv = chan(L"A Movie", L"movie.id", L"http://s/m1");
                mv.kind = Channel::Kind::Movie;
                sdb.bulkInsertChannels(p3, {chan(L"CNN HD", L"CNN.us@HD", L"http://s/c1"),
                                            chan(L"CNN SD", L"cnn.us@SD", L"http://s/c2"),
                                            chan(L"Local", L"", L"http://s/c3"), mv},
                                       1000);
                std::map<long long, int> ids;
                for (const auto& [plId, count] : sdb.distinctLiveGuideIds()) ids[plId] = count;
                expect(ids.size() == 3 && ids[p1] == 4 && ids[p2] == 1 && ids[p3] == 1,
                       "distinctLiveGuideIds: per playlist (disabled ones too); CNN.us@HD = cnn.us@SD; no-id "
                       "rows and movies not counted");
            }
            r = sdb.searchProgrammes(L"travel", now, 200);
            expect(titles(r) == L"Doctor Who" && !r[0].inTitle,
                   "search: the last description word is a prefix ('travel' finds 'travels')");
            expect(titles(sdb.searchProgrammes(L"doctor", now, 200)) == L"Doctor Who|Who Knows",
                   "search: title matches rank before description-only ones, even when later");
            expect(titles(sdb.searchProgrammes(L"(Beat) \"AND\" OR*", now, 200)) ==
                       L"Crime (Beat) \"AND\" OR*",
                   "search: typed FTS5 syntax is searched literally");
            for (const wchar_t* odd : {L"-", L"\"", L"NEAR(", L"a\"b", L"*", L"AND", L"(((", L"  "}) {
                sdb.searchProgrammes(odd, now, 200);  // must not throw, crash or poison the connection
            }
            expect(titles(sdb.searchProgrammes(L"ronto", now, 200)) == L"Toronto Tonight",
                   "search: odd input left the connection usable");
            expect(titles(sdb.searchProgrammes(L"to", now, 200)).find(L"Toronto Tonight") != std::wstring::npos,
                   "search: a 2-character term falls back to a title scan");
            bool more = false;
            r = sdb.searchProgrammes(L"loop", now, 10, &more);
            expect(r.size() == 10 && more && titles(r).find(L"Hidden") == std::wstring::npos,
                   "search: the limit counts only playable rows, and reports there were more");

            // A refresh makes the index stale: until rebuilt it is never READ (LIKE answers).
            expect(sdb.bulkInsertProgrammes(p1, {mk(L"cbctoronto.ca", now + 100, now + 200,
                                                    L"Fresh Title", L"brand new description")},
                                            6000) == 1,
                   "search: refresh stored");
            expect(sdb.programmeSearchState() == State::NeedsRebuild,
                   "search: a refresh leaves NeedsRebuild");
            expect(titles(sdb.searchProgrammes(L"fresh", now, 200)) == L"Fresh Title" &&
                       sdb.searchProgrammes(L"ronto", now, 200).empty(),
                   "search: a stale index is bypassed (LIKE finds the new title, not the old)");
            expect(sdb.rebuildProgrammeIndex() && titles(sdb.searchProgrammes(L"fresh", now, 200)) ==
                                                       L"Fresh Title",
                   "search: after the rebuild the index finds the new title");
            sdb.deletePlaylist(p2);
            expect(sdb.programmeSearchState() == State::NeedsRebuild,
                   "search: deleting a playlist leaves NeedsRebuild");
            expect(sdb.rebuildProgrammeIndex(), "search: rebuilt after the delete");
        }
        {   // A FRESH connection must read the saved stamp as current — else every launch would pay a
            // full rebuild (~1.5 s on the owner's guide) before its first search.
            Database sdb;
            expect(sdb.open(spath), "search: reopens after the rebuild");
            expect(sdb.programmeSearchState() == State::Ready,
                   "search: a new connection finds the saved index current (no rebuild per launch)");
        }
        // An OLDER build's refresh (no re-index), simulated on a raw connection: a same-sized
        // re-import that reuses the same ids — only epg_refreshed_<id> tells it apart.
        auto rawExec = [&spath](const char* sql) {
            sqlite3* raw = nullptr;
            bool ok = false;
            if (sqlite3_open16(spath.c_str(), &raw) == SQLITE_OK)
                ok = sqlite3_exec(raw, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
            if (raw) sqlite3_close(raw);
            return ok;
        };
        const std::string oldRefresh =
            "BEGIN; UPDATE epg_programmes SET title='Old Build Title';"
            " INSERT INTO settings(key,value) VALUES('epg_refreshed_" + std::to_string(p1) +
            "','7777') ON CONFLICT(key) DO UPDATE SET value=excluded.value; COMMIT;";
        expect(rawExec(oldRefresh.c_str()), "search: simulated older-build refresh applied");
        {
            Database sdb;
            expect(sdb.open(spath), "search: reopens");
            expect(sdb.programmeSearchState() == State::NeedsRebuild,
                   "search: an older build's same-sized refresh is detected (epg_refreshed changed)");
        }
        // v9 -> v10 on an existing library must NOT re-run v9's URL rewrite (a canary row in a
        // spelling v9 would rewrite), and a failed v10 must leave v9 with search still answering.
        // A REAL v9 database has no channel index either (v11): drop it too, so the retry below builds
        // it from scratch — the v9 -> v10 -> v11 path in one open.
        const std::string downgrade =
            "BEGIN; DROP TABLE epg_fts_title; DROP TABLE epg_fts_descr;"
            " DROP TRIGGER channels_fts_ai; DROP TRIGGER channels_fts_ad; DROP TRIGGER channels_fts_au;"
            " DROP TABLE channels_fts;"
            " UPDATE channels SET stream_url='http://Canary.EXAMPLE:80/x.ts' WHERE name='Global';"
            " CREATE TABLE epg_fts_title(x); PRAGMA user_version=9; COMMIT;";
        expect(rawExec(downgrade.c_str()), "search: fixture turned into a v9 DB with a squatter table");
        expect(canonicalStreamUrl(L"http://Canary.EXAMPLE:80/x.ts") != L"http://Canary.EXAMPLE:80/x.ts",
               "search: the canary is a spelling v9 WOULD rewrite (else the next checks prove nothing)");
        auto canaryUrl = [](Database& d, long long pid) {
            for (const auto& c : d.channelsByPlaylist(pid))
                if (c.name == L"Global") return c.streamUrl;
            return std::wstring(L"<missing>");
        };
        {
            Database sdb;
            expect(sdb.open(spath), "search: the v9 DB opens");
            expect(sdb.programmeSearchState() == State::Unavailable,
                   "search: v10 failed (a non-FTS table squats the name) -> Unavailable, not a crash");
            expect(canaryUrl(sdb, p1) == L"http://Canary.EXAMPLE:80/x.ts",
                   "search: v9's URL rewrite was NOT re-run on a v9 DB");
            sdb.refreshProgrammeSearchChannels();
            expect(titles(sdb.searchProgrammes(L"brand new", now, 200)) == L"Old Build Title",
                   "search: with no index, LIKE still searches descriptions");
        }
        expect(rawExec("DROP TABLE epg_fts_title;"), "search: squatter removed");
        {
            Database sdb;
            expect(sdb.open(spath), "search: reopens after the squatter is gone");
            expect(sdb.programmeSearchState() == State::NeedsRebuild,
                   "search: the retried v10 lands on the next open");
            expect(canaryUrl(sdb, p1) == L"http://Canary.EXAMPLE:80/x.ts",
                   "search: ...still without re-running v9");
            expect(sdb.channelSearchIndexed() &&
                       rawExec("INSERT INTO channels_fts(channels_fts, rank) VALUES('integrity-check', 1)") &&
                       !sdb.searchChannels(L"toronto").empty(),
                   "search: ...and v11 follows in the same open, the channel index built from the v9 rows");
        }
        {   // Performance guard: a large synthetic guide stays fast to search — THROUGH THE INDEX.
            Database sdb;
            expect(sdb.open(spath), "search/perf: opens");
            std::vector<Programme> big;
            big.reserve(40000);
            for (int k = 0; k < 40000; ++k)
                big.push_back(mk(L"global.ca", now + k, now + k + 30,
                                 (L"Show " + std::to_wstring(k % 997) + L" news").c_str(),
                                 L"the evening news and weather"));
            expect(sdb.bulkInsertProgrammes(p1, big, 8000) == 40000, "search/perf: 40,000 stored");
            expect(sdb.rebuildProgrammeIndex() && sdb.programmeSearchState() == State::Ready,
                   "search/perf: indexed (so the timing below is the index path, not LIKE)");
            sdb.refreshProgrammeSearchChannels();
            const auto t0 = std::chrono::steady_clock::now();
            const auto hits = sdb.searchProgrammes(L"news", now, 200);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0).count();
            expect(hits.size() == 200 && ms < 500,
                   "search: 40,000 programmes, a word in every row, 200 results in " + std::to_string(ms) +
                       " ms (< 500)");
        }
        {   // One playlist: a refresh empties the table, so its new rows REUSE the old ids — a stale
            // index read by mistake would answer "alpha" with whatever now sits at alpha's id. Plus
            // two description cases the marking must handle: CJK (no word boundaries) and a word
            // right after typographic punctuation.
            const std::wstring rpath = dir + L"\\search_reuse.db";
            for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((rpath + sfx).c_str());
            Database rdb;
            expect(rdb.open(rpath), "search/reuse: opens");
            const long long rp = rdb.addPlaylist(L"R", L"http://r", true, 1000, L"http://r/epg");
            rdb.bulkInsertChannels(rp, {chan(L"Chan", L"chan.xx", L"http://s/9")}, 1000);
            expect(rdb.bulkInsertProgrammes(rp, {mk(L"chan.xx", now + 10, now + 20, L"Alpha Show", L"")},
                                            5000) == 1,
                   "search/reuse: first guide stored");
            expect(rdb.rebuildProgrammeIndex() && rdb.refreshProgrammeSearchChannels(),
                   "search/reuse: indexed");
            const auto a = rdb.searchProgrammes(L"alpha", now, 200);
            expect(titles(a) == L"Alpha Show", "search/reuse: 'alpha' found through the index");
            expect(rdb.bulkInsertProgrammes(rp, {mk(L"chan.xx", now + 10, now + 20, L"Beta Show", L"")},
                                            6000) == 1,
                   "search/reuse: refreshed (index now stale)");
            const auto b = rdb.searchProgrammes(L"beta", now, 200);
            expect(!a.empty() && b.size() == 1 && b[0].id == a[0].id,
                   "search/reuse: the refresh really reused alpha's id (else the next check proves nothing)");
            expect(rdb.searchProgrammes(L"alpha", now, 200).empty(),
                   "search/reuse: the stale index is not read (it would answer 'alpha' with 'Beta Show')");

            const std::wstring tokyo = L"東京都の天気予報です";
            expect(rdb.bulkInsertProgrammes(
                       rp, {mk(L"chan.xx", now + 10, now + 20, L"Weather", tokyo.c_str()),
                            mk(L"chan.xx", now + 30, now + 40, L"Special",
                               L"It’s a “Doctor Who” special")},
                       7000) == 2 &&
                       rdb.rebuildProgrammeIndex(),
                   "search/reuse: CJK + punctuation fixture indexed");
            auto w = rdb.searchProgrammes(L"天気", now, 200);  // 2 CJK characters: a whole word
            expect(titles(w) == L"Weather" && !w[0].inTitle &&
                       w[0].snippet == L"東京都の\x02天気\x03予報です",
                   "search/reuse: a 2-character CJK word is found in a description, and marked mid-run");
            expect(titles(rdb.searchProgrammes(L"天気予", now, 200)) == L"Weather",
                   "search/reuse: a 3-character CJK term (index path) still searches descriptions");
            auto d = rdb.searchProgrammes(L"doctor", now, 200);
            expect(titles(d) == L"Special" && d[0].snippet.find(L"\x02" L"Doctor\x03") != std::wstring::npos,
                   "search/reuse: a word right after a curly quote is found AND marked");
        }
    }

    out("== Search marking follows the match (core/SearchFold ftsFold) ==\n");
    {
        // 1. ftsFold IS FTS5's fold: every BMP and plane-1 character (plane 1 holds every cased script
        //    beyond the BMP; FTS5 folds only Deseret there), through the vendored SQLite's own two tokenizers.
        sqlite3* fdb = nullptr;
        const bool opened =
            sqlite3_open(":memory:", &fdb) == SQLITE_OK &&
            sqlite3_exec(fdb,
                         "CREATE VIRTUAL TABLE t USING fts5(x, tokenize='trigram remove_diacritics 1');"
                         "CREATE VIRTUAL TABLE ti USING fts5vocab(t, 'instance');"
                         "CREATE VIRTUAL TABLE u USING fts5(x, tokenize='unicode61 remove_diacritics 2');"
                         "CREATE VIRTUAL TABLE ui USING fts5vocab(u, 'instance');",
                         nullptr, nullptr, nullptr) == SQLITE_OK;
        auto utf8Of = [](char32_t cp) {
            std::string s;
            if (cp < 0x80) {
                s += static_cast<char>(cp);
            } else if (cp < 0x800) {
                s += static_cast<char>(0xC0 | (cp >> 6));
                s += static_cast<char>(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                s += static_cast<char>(0xE0 | (cp >> 12));
                s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                s += static_cast<char>(0x80 | (cp & 0x3F));
            } else {
                s += static_cast<char>(0xF0 | (cp >> 18));
                s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                s += static_cast<char>(0x80 | (cp & 0x3F));
            }
            return s;
        };
        auto codePoints32 = [](const std::string& s) {  // strict enough for SQLite's own output
            std::vector<char32_t> v;
            for (size_t i = 0; i < s.size();) {
                const unsigned char b = static_cast<unsigned char>(s[i]);
                const int n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
                char32_t cp = n == 1 ? b : n == 2 ? (b & 0x1F) : n == 3 ? (b & 0x0F) : (b & 0x07);
                for (int k = 1; k < n && i + k < s.size(); ++k)
                    cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
                v.push_back(cp);
                i += n;
            }
            return v;
        };
        std::vector<char32_t> cps;
        for (char32_t cp = 1; cp <= 0xFFFF; ++cp)
            if (cp < 0xD800 || cp > 0xDFFF) cps.push_back(cp);
        for (char32_t cp = 0x10000; cp <= 0x1FFFF; ++cp) cps.push_back(cp);
        std::unordered_map<long long, std::string> tri, uni;
        bool likeAsciiOnly = false, accentInsideToken = false;
        if (opened) {
            sqlite3_exec(fdb, "BEGIN", nullptr, nullptr, nullptr);
            sqlite3_stmt* insT = nullptr;
            sqlite3_stmt* insU = nullptr;
            sqlite3_prepare_v2(fdb, "INSERT INTO t(rowid, x) VALUES (?, ?)", -1, &insT, nullptr);
            sqlite3_prepare_v2(fdb, "INSERT INTO u(rowid, x) VALUES (?, ?)", -1, &insU, nullptr);
            for (char32_t cp : cps) {
                const std::string one = utf8Of(cp), three = one + one + one;  // trigram: ONE token
                sqlite3_bind_int64(insT, 1, cp);
                sqlite3_bind_text(insT, 2, three.c_str(), static_cast<int>(three.size()), SQLITE_TRANSIENT);
                sqlite3_step(insT);
                sqlite3_reset(insT);
                sqlite3_bind_int64(insU, 1, cp);
                sqlite3_bind_text(insU, 2, one.c_str(), static_cast<int>(one.size()), SQLITE_TRANSIENT);
                sqlite3_step(insU);
                sqlite3_reset(insU);
            }
            sqlite3_finalize(insT);
            sqlite3_finalize(insU);
            sqlite3_exec(fdb, "COMMIT", nullptr, nullptr, nullptr);
            for (auto [sql, into] : {std::pair<const char*, std::unordered_map<long long, std::string>*>{
                                         "SELECT doc, term FROM ti", &tri},
                                     {"SELECT doc, term FROM ui", &uni}}) {
                sqlite3_stmt* q = nullptr;
                sqlite3_prepare_v2(fdb, sql, -1, &q, nullptr);
                while (sqlite3_step(q) == SQLITE_ROW)
                    (*into)[sqlite3_column_int64(q, 0)] = reinterpret_cast<const char*>(sqlite3_column_text(q, 1));
                sqlite3_finalize(q);
            }
            // LIKE's own rule, which the Like marking mirrors: ASCII letters case-blind, the rest exact.
            sqlite3_stmt* q = nullptr;
            sqlite3_prepare_v2(fdb, "SELECT 'Af' LIKE 'aF', 'Á' LIKE 'a', 'Á' LIKE 'á', 'Ｑ' LIKE 'ｑ'", -1, &q,
                               nullptr);
            likeAsciiOnly = sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0) == 1 &&
                            sqlite3_column_int(q, 1) == 0 && sqlite3_column_int(q, 2) == 0 &&
                            sqlite3_column_int(q, 3) == 0;
            sqlite3_finalize(q);
            // unicode61 keeps a dropped accent INSIDE its token ("e + U+0301 cole" is one word, "ecole"),
            // which is why marking skips it within a word and looking back for a word's start.
            accentInsideToken =
                sqlite3_exec(fdb,
                             "CREATE VIRTUAL TABLE w USING fts5(x, tokenize='unicode61 remove_diacritics 2');"
                             "CREATE VIRTUAL TABLE wi USING fts5vocab(w, 'instance');"
                             "INSERT INTO w(x) VALUES ('e\xCC\x81" "cole');",
                             nullptr, nullptr, nullptr) == SQLITE_OK;
            q = nullptr;
            sqlite3_prepare_v2(fdb, "SELECT group_concat(term, '|') FROM wi", -1, &q, nullptr);
            accentInsideToken = accentInsideToken && sqlite3_step(q) == SQLITE_ROW && sqlite3_column_text(q, 0) &&
                                std::string(reinterpret_cast<const char*>(sqlite3_column_text(q, 0))) == "ecole";
            sqlite3_finalize(q);
            sqlite3_close(fdb);
        }
        size_t bad = 0, badUni = 0, dropped = 0;
        std::string firstBad;
        for (char32_t cp : cps) {
            char32_t want = 0;  // no trigram at all: the tokenizer drops it
            if (const auto t = tri.find(cp); t != tri.end()) {
                const std::vector<char32_t> v = codePoints32(t->second);
                want = (v.size() == 3 && v[0] == v[1] && v[1] == v[2]) ? v[0] : 0xFFFFFFFF;
            } else {
                ++dropped;
            }
            if (ftsFoldCodePoint(cp) != want) {
                ++bad;
                if (firstBad.size() < 120) {
                    char b[40];
                    snprintf(b, sizeof b, " U+%04X->%X(fts %X)", static_cast<unsigned>(cp),
                             static_cast<unsigned>(ftsFoldCodePoint(cp)), static_cast<unsigned>(want));
                    firstBad += b;
                }
            }
            if (const auto u = uni.find(cp); u != uni.end()) {  // a character unicode61 keeps
                const std::vector<char32_t> v = codePoints32(u->second);
                if (v.size() != 1 || v[0] != want) ++badUni;
            }
        }
        expect(opened && !tri.empty() && bad == 0,
               "ftsFold == the vendored FTS5's fold for all " + std::to_string(cps.size()) +
                   " code points (BMP + plane 1; trigram; " + std::to_string(bad) + " differ" + firstBad + ")");
        expect(opened && uni.size() > 40000 && badUni == 0,
               "ftsFold: unicode61 (descriptions) folds every character it keeps as trigram does (" +
                   std::to_string(uni.size()) + " kept, " + std::to_string(badUni) + " differ)");
        expect(dropped > 0 && ftsFold(L'\u0301') == 0 && ftsFoldCodePoint(0x10400) == 0x10428,
               "ftsFold: combining accents the tokenizers drop fold to 0; Deseret capitals fold (+40)");
        expect(likeAsciiOnly, "LIKE (vendored SQLite): ASCII letters case-blind, accents and fullwidth exact");
        expect(accentInsideToken, "unicode61 (vendored SQLite) keeps a dropped accent inside its word (e+U+0301 "
                                  "cole -> 'ecole')");
        // 2. searchFold: ftsFold one character for one, plus the stroke letters FTS5 keeps.
        expect(searchFold(L'ộ') == L'o' && searchFold(L'Ǎ') == L'a' && searchFold(L'Ａ') == L'ａ' &&
                   searchFold(L'Ƀ') == L'ƀ' && searchFold(L'\u2126') == L'ω' && searchFold(L'\u0301') == L'\u0301',
               "searchFold: FTS5's fold beyond Latin-1/Extended-A (Vietnamese, pinyin, fullwidth, Latin "
               "Extended-B, the ohm sign); a dropped accent stays itself (one for one)");
        expect(searchFold(L'Ø') == L'o' && searchFold(L'đ') == L'd' && searchFold(L'Ħ') == L'h' &&
                   searchFold(L'ŀ') == L'l' && searchFold(L'Ł') == L'l' && searchFold(L'ŧ') == L't' &&
                   ftsFold(L'Ł') == L'ł' && ftsFold(L'Ø') == L'ø',
               "searchFold folds the stroke letters Ø Đ Ħ Ŀ Ł Ŧ; ftsFold keeps them, as FTS5 does");

        // 3. Marking, through the real search: marked the way each result was matched.
        const std::wstring mpath = dir + L"\\mark_selftest.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((mpath + sfx).c_str());
        const long long now = 1'800'000'000;
        auto mk = [](long long s, const wchar_t* t, const wchar_t* d) {
            Programme p;
            p.channelId = L"mark.tv";
            p.startUtc = s;
            p.stopUtc = s + 5;
            p.title = t;
            p.descr = d;
            return p;
        };
        auto marked = [](const std::vector<Database::ProgrammeHit>& hs) {
            std::wstring s;
            for (const auto& h : hs) s += (s.empty() ? L"" : L"|") + (h.inTitle ? h.markedTitle : h.snippet);
            return s;
        };
        Database mdb;
        const bool mopen = mdb.open(mpath);
        const long long mp = mopen ? mdb.addPlaylist(L"M", L"http://m", true, 1000, L"http://m/epg") : 0;
        ParsedChannel mc;
        mc.name = L"Mark TV";
        mc.tvgId = L"mark.tv";
        mc.streamUrl = L"http://s/m";
        std::wstring pasted;  // a pasted sentence longer than the excerpt's 90 characters after a match
        for (int k = 0; k < 20; ++k) pasted += (k ? L" " : L"") + std::wstring(L"qwert");
        const std::wstring pastedDescr = L"x " + pasted + L" y" + std::wstring(50, L'z');
        const std::vector<Programme> mg = {
            mk(now + 10, L"Hà Nội Tonight", L""),
            mk(now + 20, L"Lodz vs Łódź", L""),
            mk(now + 30, L"Que\u0301bec Morning", L""),  // decomposed: e + a combining acute
            mk(now + 40, L"Cafe\u0301 Hour", L""),
            mk(now + 50, L"ＮＨＫ World", L""),
            mk(now + 60, L"África or Africa", L""),
            mk(now + 70, L"Weather", L"明日の東京 天気 予報、天気"),
            mk(now + 80, L"Evening", L"the sunnews hour"),
            mk(now + 90, L"VTV Morning", L"tin tức Hà Nội hôm nay"),
            mk(now + 100, L"東京 天気 特集", L""),
            // A spaced term matched deep into a long description with no space after it: the excerpt
            // must not end inside the match.
            mk(now + 110, L"Long Weather", (std::wstring(L"明日の大阪 天気") + std::wstring(100, L'晴')).c_str()),
            mk(now + 120, L"Accent Start", L"x \u0301abcd"),  // a dropped accent before a word
            mk(now + 130, L"Pasted", pastedDescr.c_str()),
        };
        expect(mopen && mp > 0 && mdb.bulkInsertChannels(mp, {mc}, 1000) == 1 &&
                   mdb.bulkInsertProgrammes(mp, mg, 5000) == static_cast<int>(mg.size()) &&
                   mdb.rebuildProgrammeIndex() && mdb.refreshProgrammeSearchChannels(),
               "mark: fixture guide stored and indexed");
        std::wstring got = marked(mdb.searchProgrammes(L"noi", now, 200));
        expect(got == L"Hà \x02Nội\x03 Tonight|tin tức Hà \x02Nội\x03 hôm nay",
               "mark: Vietnamese 'noi' found by the index AND marked on 'Nội', in a title and a description (got " +
                   utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"lodz", now, 200));
        expect(got == L"\x02Lodz\x03 vs Łódź",
               "mark: 'lodz' marks 'Lodz' only - the index keeps Ł, so 'Łódź' is not what it matched (got " +
                   utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"quebec", now, 200));
        expect(got == L"\x02Que\u0301bec\x03 Morning",
               "mark: a decomposed 'Québec' is marked whole, its combining accent inside (got " + utf8FromWide(got) +
                   ")");
        got = marked(mdb.searchProgrammes(L"que\u0301bec", now, 200));
        expect(got == L"\x02Que\u0301bec\x03 Morning",
               "mark: a combining accent TYPED in the search is skipped too (got " + utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"bec", now, 200));
        expect(got == L"Que\u0301\x02" L"bec\x03 Morning",
               "mark: an occurrence never starts on a dropped accent (it belongs to the letter before) (got " +
                   utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"cafe", now, 200));
        expect(got == L"\x02" L"Cafe\u0301\x03 Hour",
               "mark: a combining accent on the last letter is inside the mark (got " + utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"ｎｈｋ", now, 200));
        expect(got == L"\x02ＮＨＫ\x03 World",
               "mark: fullwidth letters fold case as the index does (got " + utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"af", now, 200));
        expect(got == L"C\x02" L"af\x03" L"e\u0301 Hour|África or \x02" L"Af\x03rica",
               "mark: a 2-character term (LIKE) marks as LIKE matched - ASCII case only, 'Áf' left (got " +
                   utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"東京 天気", now, 200));
        expect(got == L"\x02東京 天気\x03 特集|明日の\x02東京 天気\x03 予報、天気",
               "mark: a CJK term - its title by the index, a description (LIKE) as the whole term once, not each "
               "word (got " + utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"大阪 天気", now, 200));
        expect(got == L"明日の\x02大阪 天気\x03" + std::wstring(85, L'晴') + L"…",
               "mark: an excerpt never ends inside a spaced term's match (got " + utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(L"abcd", now, 200));
        expect(got == L"x \u0301\x02" L"abcd\x03",
               "mark: a word start is found looking back past an accent the index drops (got " + utf8FromWide(got) +
                   ")");
        expect(mdb.bulkInsertProgrammes(mp, mg, 6000) == static_cast<int>(mg.size()) &&
                   mdb.programmeSearchState() != Database::ProgrammeSearchState::Ready,
               "mark: (fixture) the guide stored again - the index is stale, so searches use LIKE");
        got = marked(mdb.searchProgrammes(L"news", now, 200));
        expect(got == L"the sun\x02news\x03 hour",
               "mark: a description LIKE found mid-word is marked there (got " + utf8FromWide(got) + ")");
        got = marked(mdb.searchProgrammes(pasted, now, 200));
        expect(got == L"x \x02" + pasted + L"\x03…",
               "mark: an excerpt runs past its 90 characters to the end of a longer match (got " + utf8FromWide(got) +
                   ")");
    }

    out("== Meter tray geometry (photoreal stage A, ui/MeterTray.h) ==\n");
    {
        // The standard height IS the historical tray, to the pixel, at every common scaling: the 50-dp
        // strip, the 30-dp meters, the unscaled widths — the owner's rule (existing looks unchanged).
        bool standardSame = true;
        std::string where;
        for (UINT dpi : {96u, 120u, 144u, 150u, 168u, 192u}) {
            const StripMetrics m = stripMetrics(kMeterHeightStd, dpi);
            bool ok = m.stripPx == MulDiv(50, static_cast<int>(dpi), 96) && m.meterPx == MulDiv(30, static_cast<int>(dpi), 96);
            for (int w : {112, 58, 96, 72, 115}) ok = ok && trayWidth(w, m.meterPx, dpi) == MulDiv(w, static_cast<int>(dpi), 96);
            // A cap never shrinks the standard strip (its floor is the standard strip itself).
            const StripMetrics capped = stripMetrics(kMeterHeightStd, dpi, 10);
            ok = ok && capped.stripPx == m.stripPx && capped.meterPx == m.meterPx;
            if (!ok) {
                standardSame = false;
                where += " " + std::to_string(dpi);
            }
        }
        expect(standardSame, "meter tray: the standard height is the historical tray at every dpi (differs at:" +
                                 where + ")");
        // Taller: an own row — 10 dp, the meters, the 50-dp transport row (150 %: 15 + h + 75 px).
        const StripMetrics large = stripMetrics(kMeterHeightLarge, 144), xl = stripMetrics(kMeterHeightXLarge, 144);
        expect(large.ownRow && large.stripPx == 165 && large.meterPx == 75 && xl.ownRow && xl.stripPx == 198 &&
                   xl.meterPx == 108 && trayWidth(115, xl.meterPx, 144) == 415 && !stripMetrics(30, 144).ownRow,
               "meter tray: taller than standard, the meters take a row of their own above the transport row; "
               "the widths scale with the height (150 %)");
        const StripMetrics cap = stripMetrics(kMeterHeightMax, 144, 150);
        expect(cap.ownRow && cap.stripPx == 150 && cap.meterPx == 60 && stripMetrics(kMeterHeightMax, 144).stripPx == 270,
               "meter tray: capped at half the video panel, the meters take what the strip leaves");
        // The tank (always shown) fits the row: 300 px wide -> meters <= 300 * 45 / 173 = 78 px, tank 300.
        const StripMetrics narrow = stripMetrics(kMeterHeightXLarge, 144, 0, 300);
        expect(narrow.ownRow && narrow.meterPx == 78 && trayWidth(115, narrow.meterPx, 144) <= 300,
               "meter tray: the meters stop where the tank would no longer fit the panel's width");
        const StripMetrics tooSmall = stripMetrics(kMeterHeightLarge, 144, 100), tooNarrow = stripMetrics(50, 144, 0, 150);
        expect(!tooSmall.ownRow && tooSmall.stripPx == 75 && tooSmall.meterPx == 45 && !tooNarrow.ownRow,
               "meter tray: no room for meters taller than standard -> the standard strip");
        expect(clampMeterHeightDp(10) == kMeterHeightMin && clampMeterHeightDp(500) == kMeterHeightMax &&
                   stripMetrics(10, 96).stripPx == 50 && stripMetrics(500, 96).meterPx == 120,
               "meter tray: heights outside 30..120 dp are clamped");
        // The edge drag: the standard strip until it can hold an own row of taller meters, then the height
        // that fills it; its range stops where the strip or the tank would no longer fit.
        expect(meterHeightForStripPx(75, 144) == 30 && meterHeightForStripPx(135, 144) == 30 &&
                   meterHeightForStripPx(165, 144) == 50 && meterHeightForStripPx(2000, 144) == 120,
               "meter tray: the drag keeps the standard strip until an own row fits, then follows the edge");
        expect(maxMeterHeightDp(144, 0, 0) == 120 && maxMeterHeightDp(144, 150, 0) == 40 &&
                   maxMeterHeightDp(144, 100, 0) == 30 && maxMeterHeightDp(144, 0, 300) == 52 &&
                   stripMetrics(maxMeterHeightDp(144, 150, 300), 144, 150, 300).meterPx == trayDp(40, 144),
               "meter tray: the drag's range — what fits whole, strip and tank");
        // A capped strip shows a whole-dp height the drag can reach: 46 px (between dp 30 = 45 and dp 31 =
        // 47 at 150 %) is no own row; 60 px shows exactly dp 40.
        expect(!stripMetrics(kMeterHeightMax, 144, 136).ownRow && stripMetrics(kMeterHeightMax, 144, 137).meterPx == 47,
               "meter tray: a capped own row is always a whole-dp height (no 46-px row the drag cannot keep)");
        // Hysteresis at the standard <-> own-row switch (150 %: the smallest own row is 137 px, 9 px margin).
        expect(meterHeightForDrag(145, false, 144) == 30 && meterHeightForDrag(146, false, 144) == 37 &&
                   meterHeightForDrag(129, true, 144) == 31 && meterHeightForDrag(127, true, 144) == 30 &&
                   meterHeightForDrag(200, true, 144) == 73,
               "meter tray: the drag switches layouts only past a margin either way (no flip-flop on the edge)");
        // The Bitrate history outlasts the widest Bitrate meter's columns (one per sample) at every scaling
        // from 100 to 500 %: a shorter ring leaves the left of a tall dial empty, as the old 64 did. Counted
        // over the meter's whole width, its chrome included — an over-count, so the check is conservative.
        int mostCols = 0, mostPct = 0;
        for (int pct = 100; pct <= 500; ++pct) {
            const UINT dpi = static_cast<UINT>(MulDiv(96, pct, 100));
            const int cols = trayWidth(kTrayMeterW96[2], trayDp(kMeterHeightMax, dpi), dpi) / bitrateColumnPx(dpi);
            if (cols > mostCols) {
                mostCols = cols;
                mostPct = pct;
            }
        }
        expect(mostCols > 0 && mostCols <= kBitrateHistory,
               "meter tray: the Bitrate history (" + std::to_string(kBitrateHistory) +
                   " samples) outlasts the widest meter's columns (" + std::to_string(mostCols) + " at " +
                   std::to_string(mostPct) + " %)");
        // Meter labels (ui/MeterLabels.h): an own row gains a row for them under the meters (14 dp — 21 px at
        // 150 %), and the edge drag and the height cap count it; off (0), every number is the one above. The
        // standard strip has no room and gets none.
        const int lab = meterLabelPx(true, 144);
        const StripMetrics largeLab = stripMetrics(kMeterHeightLarge, 144, 0, 0, lab);
        expect(lab == 21 && meterLabelPx(false, 144) == 0 && largeLab.ownRow && largeLab.stripPx == 186 &&
                   largeLab.meterPx == 75 && stripMetrics(kMeterHeightStd, 144, 0, 0, lab).stripPx == 75 &&
                   stripMetrics(kMeterHeightLarge, 144, 0, 0, 0).stripPx == 165,
               "meter labels: an own row gains the labels' row under the meters; the standard strip none");
        expect(meterHeightForStripPx(186, 144, lab) == 50 && meterHeightForDrag(166, false, 144, lab) == 30 &&
                   meterHeightForDrag(167, false, 144, lab) == 37 && maxMeterHeightDp(144, 150, 0, lab) == 30 &&
                   maxMeterHeightDp(144, 150, 0) == 40 && !stripMetrics(kMeterHeightMax, 144, 150, 0, lab).ownRow,
               "meter labels: the edge drag and the height cap count the labels' row");
        // An own row's meters touch (the owner's ask); inline they keep their 6 dp, as they always had.
        expect(trayMeterGapPx(true, 144) == 0 && trayMeterGapPx(false, 144) == 9 && trayMeterGapPx(false, 96) == 6,
               "meter tray: an own row's meters stand side by side; the standard tray keeps its 6-dp gaps");
    }

    out("== The audio needle reads the programme's level (audio/SpectrumTap.h, ui/MiniMeter.h) ==\n");
    {
        // A window's level: its RMS in dBFS, sine-calibrated — a full-scale sine reads 0, a sine at the
        // EBU alignment level -18, silence the floor. (1024 samples, 10 whole cycles: a mean square of
        // exactly a half of the amplitude squared.)
        auto sineDb = [](double amp) {
            double sum = 0.0;
            for (int i = 0; i < 1024; ++i) {
                const double v = amp * std::sin(2.0 * 3.14159265358979323846 * 10.0 * i / 1024.0);
                sum += v * v;
            }
            return SpectrumTap::rmsDbfs(sum, 1024);
        };
        const float full = sineDb(1.0), align = sineDb(std::pow(10.0, -18.0 / 20.0));
        expect(std::fabs(full) < 0.01f && std::fabs(align + 18.0f) < 0.01f &&
                   SpectrumTap::rmsDbfs(0.0, 1024) == SpectrumTap::kSilenceDbfs &&
                   SpectrumTap::rmsDbfs(1e-30, 1024) == SpectrumTap::kSilenceDbfs &&
                   SpectrumTap::rmsDbfs(1.0, 0) == SpectrumTap::kSilenceDbfs &&
                   SpectrumTap::rmsDbfs(std::nan(""), 1024) == SpectrumTap::kSilenceDbfs,  // never a NaN level
               "audio level: a full-scale sine reads " + std::to_string(full) + " dBFS, one at -18 dBFS reads " +
                   std::to_string(align) + "; silence the floor");
        // The programme's level: the capture comes after our session's volume (the owner saw the needle drop
        // with the slider), so what the volume took off is added back — a session volume of 0.5 gives +6 dB,
        // 0.125 +18 dB, 0.002 +54 dB; 1 changes nothing; never past full scale (+3.01 dBFS, a full-scale square
        // wave); muted, under -100 dB (1e-5), or silence itself: the floor.
        const float half = SpectrumTap::programmeDbfs(-20.0f, 0.5f), eighth = SpectrumTap::programmeDbfs(-20.0f, 0.125f),
                    faint = SpectrumTap::programmeDbfs(-74.0f, 0.002f);
        const float silenceF = SpectrumTap::kSilenceDbfs;
        expect(SpectrumTap::programmeDbfs(-20.0f, 1.0f) == -20.0f && std::fabs(half + 13.9794f) < 0.01f &&
                   std::fabs(eighth + 1.9382f) < 0.01f && std::fabs(faint + 20.0206f) < 0.01f &&
                   SpectrumTap::programmeDbfs(-20.0f, 1.5f) == -20.0f &&
                   SpectrumTap::programmeDbfs(-20.0f, 0.01f) == SpectrumTap::kFullScaleDbfs &&
                   SpectrumTap::programmeDbfs(-100.0f, 2e-5f) > -10.0f &&
                   SpectrumTap::programmeDbfs(-100.0f, 5e-6f) == silenceF &&
                   SpectrumTap::programmeDbfs(-20.0f, 0.0f) == silenceF &&
                   SpectrumTap::programmeDbfs(silenceF, 0.5f) == silenceF &&
                   SpectrumTap::programmeDbfs(-20.0f, std::nanf("")) == silenceF,
               "audio level: the programme's, whatever the volume — -20 dBFS heard at a session volume of 0.5 "
               "reads " + std::to_string(half) + ", at 0.125 " + std::to_string(eighth) +
                   "; capped at full scale; muted: the floor");
        // The needle's reading: 0 VU at -18 dBFS; the Sens knob evenly in dB (0.5 unity, 1.0 +12 dB, 0.25 -6 dB,
        // 0 -12 dB).
        const float zero = vuReadingOfDbfs(-18.0f, 0.5f), up = vuReadingOfDbfs(-18.0f, 1.0f),
                    down = vuReadingOfDbfs(-18.0f, 0.25f), quiet = vuReadingOfDbfs(-26.0f, 0.5f);
        expect(std::fabs(zero) < 1e-4f && std::fabs(up - 12.0f) < 1e-4f && std::fabs(down + 6.0f) < 1e-4f &&
                   std::fabs(vuReadingOfDbfs(-18.0f, 0.0f) + 12.0f) < 1e-4f && std::fabs(quiet + 8.0f) < 1e-4f,
               "audio level: -18 dBFS reads 0 VU (" + std::to_string(zero) + "); Sens moves it by dB (" +
                   std::to_string(up) + " / " + std::to_string(down) + ")");
    }

    out("== Needle meters' own width (own row + bridge; ui/VuDial.h, ui/MiniMeter.h) ==\n");
    {
        // At its own width a face's window has exactly its aspect and exactly its margins either side, at
        // every dial height, and a pixel narrower squeezes it — the builders place the window by the same
        // vuDialWindow, so this is where the face is drawn.
        bool exact = true;
        std::string where;
        for (VuFace face : {VuFace::Backlit, VuFace::Silver}) {
            const float aspect = face == VuFace::Silver ? kVuSilverAspect : kVuBacklitAspect;
            for (int h = 8; h <= 600; ++h) {
                const int w = vuDialNaturalWidth(face, h);
                const VuDialWindow win = vuDialWindow(face, w, h), narrower = vuDialWindow(face, w - 1, h);
                const bool ok = win.openW == static_cast<int>(std::lround(win.openH * aspect)) &&
                                w - win.openW == 2 * win.mx && narrower.openW == win.openW - 1;
                if (!ok && exact) {
                    exact = false;
                    where = std::string(face == VuFace::Silver ? "Silver" : "Backlit") + " h=" + std::to_string(h);
                }
            }
        }
        expect(exact, "needle width: the window at its own aspect, the face's margins either side, no more" +
                          (exact ? std::string() : " (first miss: " + where + ")"));
        // A meter: the instrument plus the meter's chrome — at Large, 150 %, Silver 163 px and Backlit 112 px
        // (the kind widths are 280 / 145 / 240 / 180 px: the Signal meter squeezed a Silver dial, the others
        // padded it). A look without a width of its own answers 0, and so does a dial too small to draw.
        const int silver = miniMeterNaturalWidth(MeterStyle::VuSilver, 75, 144),
                  backlit = miniMeterNaturalWidth(MeterStyle::Vu, 75, 144);
        const bool othersZero = miniMeterNaturalWidth(MeterStyle::Led, 75, 144) == 0 &&
                                miniMeterNaturalWidth(MeterStyle::Tube, 75, 144) == 0 &&
                                miniMeterNaturalWidth(MeterStyle::Lcd, 75, 144) == 0 &&
                                miniMeterNaturalWidth(MeterStyle::Scope, 75, 144) == 0 &&
                                miniMeterNaturalWidth(MeterStyle::VuSilver, 12, 144) == 0;
        expect(silver == 163 && backlit == 112 && othersZero,
               "needle width: Silver " + std::to_string(silver) + " px, Backlit " + std::to_string(backlit) +
                   " px at Large, 150 %; the other looks and a too-small dial 0");
    }

    out("== The data-flow tank's opt-in scaled dots (ui/BufferMeter.h bufferLedPitch) ==\n");
    {
        // Off, it is the classic grid at every size and scaling (the owner's rule: the default look never moves).
        // On, its dots have exactly the pitch and gap of the photoreal cells beside them — a meter as tall as the
        // tank, in the same skin's material (photoRows of photoDialPx) — at every height, scaling and material; so
        // at the standard height they are the classic grid, and from Large up (every scaling) they are bigger.
        bool offClassic = true, matches = true, stdSame = true, grows = true;
        std::string miss;
        const SkinMaterial mats[] = {SkinMaterial::Flat, SkinMaterial::Anodised, SkinMaterial::Satin, SkinMaterial::Brass,
                                     SkinMaterial::NeonGlass};
        for (UINT dpi = 96; dpi <= 480; ++dpi) {
            const int gap0 = std::max(1, MulDiv(1, static_cast<int>(dpi), 96));
            const int pitch0 = std::max(gap0 + 2, MulDiv(3, static_cast<int>(dpi), 96));
            const int stdH = MulDiv(kMeterHeightStd, static_cast<int>(dpi), 96);
            const int largeH = MulDiv(kMeterHeightLarge, static_cast<int>(dpi), 96);
            for (SkinMaterial m : mats) {
                for (int h = stdH; h <= 600; ++h) {
                    const BufferPitch off = bufferLedPitch(h, dpi, false, m), on = bufferLedPitch(h, dpi, true, m);
                    const PhotoRows cells = photoRows(photoDialPx(h, dpi, m), dpi);
                    if (off.gap != gap0 || off.pitch != pitch0) offClassic = false;
                    if (on.pitch != cells.pitch || on.gap != cells.gap || on.pitch - on.gap < 2) {
                        if (matches) miss = "dpi " + std::to_string(dpi) + " h " + std::to_string(h);
                        matches = false;
                    }
                }
                const BufferPitch s = bufferLedPitch(stdH, dpi, true, m), l = bufferLedPitch(largeH, dpi, true, m);
                if (s.gap != gap0 || s.pitch != pitch0) stdSame = false;
                if (l.pitch <= pitch0) grows = false;
            }
        }
        // Pinned: Extra large at 150 % on the Dark skin (Anodised; a 108-px tank): a 9-px pitch — the Studio LED's
        // beside it — 12 rows edge to edge, where the classic grid has 22 at 5.
        const BufferPitch xl = bufferLedPitch(108, 144, true, SkinMaterial::Anodised);
        const BufferGrid g = bufferGrid(415, 108, xl.gap, xl.pitch, 0);
        const BufferPitch cl = bufferLedPitch(108, 144, false, SkinMaterial::Anodised);
        const BufferGrid classic = bufferGrid(415, 108, cl.gap, cl.pitch, 0);
        expect(offClassic && matches && stdSame && grows && xl.pitch == 9 && g.rows == 12 && classic.rows == 22,
               "tank dots: off = the classic grid everywhere; on = the photoreal cells' pitch and gap at every height, "
               "dpi 96-480 and material — the classic grid at the standard height, bigger from Large up; Extra large "
               "150 % Dark: " + std::to_string(g.rows) + " rows at a " + std::to_string(xl.pitch) + "-px pitch" +
                   (miss.empty() ? std::string() : " (first miss: " + miss + ")"));
    }

    out("== Photoreal cell looks (stage B; ui/PhotoCells.h, ui/MiniMeter.h) ==\n");
    {
        // Every look survives the settings store: its own token, parsed back to itself (a look missing from
        // either codec is saved as "led" and comes back as LED), no two looks sharing one.
        bool codec = true;
        std::string codecMiss;
        std::set<std::wstring> tokens;
        for (int s = 0; s < kMeterStyleCount; ++s) {
            const MeterStyle look = static_cast<MeterStyle>(s);
            const std::wstring t = meterStyleToString(look);
            const MeterStyle other = look == MeterStyle::Led ? MeterStyle::Tube : MeterStyle::Led;
            if (meterStyleFromString(t, other) != look || !tokens.insert(t).second) {
                if (codec) codecMiss = "look " + std::to_string(s);
                codec = false;
            }
        }
        expect(codec && tokens.size() == 9 && isPhotoCellLook(MeterStyle::StudioLed) &&
                   isPhotoCellLook(MeterStyle::BacklitLcd) && isPhotoCellLook(MeterStyle::Vfd) &&
                   !isPhotoCellLook(MeterStyle::Led) && !isPhotoCellLook(MeterStyle::Lcd) &&
                   !isPhotoCellLook(MeterStyle::Tube),
               "every look's token round-trips and is its own (" + std::to_string(tokens.size()) + " looks)" +
                   (codec ? std::string() : " (first miss: " + codecMiss + ")"));

        // The rows: whole cells inside the dial, as many as fit, the block centred, never finer than the classic
        // pitch (nor than the classic Bitrate column — so its history ring covers these columns too); once the
        // dial has room, the pitch is its height over kPhotoRows (floored), so 10 to 13 rows — at every dial
        // height a meter can have (a whole cell up to a 120-dp bridge meter at 500 %), every 25 % step from 100 %
        // to 500 %.
        bool rowsOk = true;
        std::string rowsMiss;
        for (UINT dpi = 96; dpi <= 480; dpi += 24)
            for (int h = photoClassicPitch(dpi); h <= 600; ++h) {
                const PhotoRows g = photoRows(h, dpi);
                const int topMargin = g.cellTop(g.rows - 1), bottomMargin = h - g.bottom;
                const bool roomy = h >= kPhotoRows * photoClassicPitch(dpi);
                const bool ok = g.rows >= 1 && g.pitch >= photoClassicPitch(dpi) &&
                                g.pitch >= bitrateColumnPx(dpi) && g.gap >= 1 && g.gap < g.pitch &&
                                topMargin >= 0 && bottomMargin >= 0 && std::abs(topMargin - bottomMargin) <= 1 &&
                                g.rows * g.pitch - g.gap <= h && (g.rows + 1) * g.pitch - g.gap > h &&
                                (!roomy || (g.pitch == h / kPhotoRows && g.rows >= kPhotoRows && g.rows <= kPhotoRows + 3));
                if (!ok && rowsOk) rowsMiss = "dpi " + std::to_string(dpi) + " h " + std::to_string(h);
                rowsOk = rowsOk && ok;
            }
        // Pinned, at 150 % (144 dpi): the standard tray's 39-px dial keeps the classic 5-px pitch; a Flat skin's
        // Extra large dial (102 px — no frame beyond the chrome) has 10 rows at a 10-px pitch where the classic looks
        // draw 20 of 5. (A skin with a material frames it: 96 px, a 9-px pitch — the tank test below pins that.)
        const PhotoRows std150 = photoRows(39, 144), xl150 = photoRows(102, 144);
        expect(rowsOk && std150.pitch == 5 && xl150.pitch == 10 && xl150.rows == 10 && xl150.gap == 2,
               "photo rows: whole, centred, >= the classic pitch, 10-13 at size; 150 %: standard pitch " +
                   std::to_string(std150.pitch) + ", Extra large (Flat) " + std::to_string(xl150.rows) + " rows at a " +
                   std::to_string(xl150.pitch) + "-px pitch" +
                   (rowsOk ? std::string() : " (first miss: " + rowsMiss + ")"));

        // The columns: as many as fit (capped), inside the width, the block centred; the Signal bars climb to a
        // full column.
        bool colsOk = true;
        std::string colsMiss;
        for (int w = 1; w <= 700 && colsOk; ++w)
            for (int colW = 2; colW <= 40 && colsOk; ++colW)
                for (int gap = 1; gap < colW && colsOk; gap += 3)
                    for (int maxCols : {5, 16, 1 << 16}) {
                        const PhotoCols c = photoCols(w, colW, gap, maxCols);
                        const int used = c.cols * colW - gap, right = w - (c.left + std::max(0, used));
                        const bool ok = c.cols >= 0 && c.cols <= maxCols && c.left >= 0 && right >= 0 &&
                                        (c.cols == 0 || std::abs(c.left - right) <= 1) &&
                                        (c.cols == maxCols || (c.cols + 1) * colW - gap > w);
                        if (!ok) {
                            colsOk = false;
                            colsMiss = "w " + std::to_string(w) + " colW " + std::to_string(colW) + " gap " +
                                       std::to_string(gap) + " max " + std::to_string(maxCols);
                            break;
                        }
                    }
        bool signalOk = true;
        for (int rows = 1; rows <= 40; ++rows)
            for (int j = 0; j < 5; ++j) {
                const int cells = photoSignalCells(j, rows);
                signalOk = signalOk && cells >= 1 && cells <= rows &&
                           (j == 0 || cells >= photoSignalCells(j - 1, rows)) && (j != 4 || cells == rows);
            }
        expect(colsOk && signalOk, "photo columns: as many as fit, inside, centred; Signal bars climb to a full column" +
                                       (colsOk ? std::string() : " (first miss: " + colsMiss + ")"));

        // The rasteriser. A 200 x 60 buffer of a sentinel colour, a dial inside it, and cells that touch the
        // dial's edges (their glow would spill past them).
        constexpr uint32_t kSentinel = 0x00ABCDEFu;
        const int bw = 200, bh = 60;
        const RECT dial{20, 10, 180, 50};
        const COLORREF green = RGB(96, 205, 128), darkPanel = RGB(24, 22, 22), lightPanel = RGB(243, 243, 243);
        auto luma = [](uint32_t p) {
            return (299 * ((p >> 16) & 0xFF) + 587 * ((p >> 8) & 0xFF) + 114 * (p & 0xFF)) / 1000;
        };
        auto paint = [&](CellFinish f, COLORREF panel, float glow, const std::vector<PhotoCell>& cells,
                         PhotoCellCache* keep = nullptr) {
            std::vector<uint32_t> px(static_cast<size_t>(bw) * bh, kSentinel);
            PhotoScene sc;
            sc.finish = f;
            sc.panel = panel;
            sc.glow = glow;
            sc.pitch = 10;
            PhotoCellCache fresh;
            paintPhotoCells(px.data(), bw, bh, dial, sc, cells, keep ? *keep : fresh);
            return px;
        };
        auto at = [&](const std::vector<uint32_t>& px, int x, int y) { return px[static_cast<size_t>(y) * bw + x]; };
        // Cells 24 x 8 at the dial's corners and one in the middle (lit, then unlit).
        const std::vector<PhotoCell> edgeCells = {{RECT{20, 10, 44, 18}, green, true},
                                                  {RECT{156, 42, 180, 50}, green, true},
                                                  {RECT{80, 26, 104, 34}, green, true}};
        bool inside = true, filled = true;
        for (CellFinish f : {CellFinish::Led, CellFinish::Lcd, CellFinish::Vfd})
            for (COLORREF panel : {darkPanel, lightPanel}) {
                const std::vector<uint32_t> px = paint(f, panel, 1.0f, edgeCells);
                for (int y = 0; y < bh; ++y)
                    for (int x = 0; x < bw; ++x) {
                        const bool out = x < dial.left || x >= dial.right || y < dial.top || y >= dial.bottom;
                        if (out && at(px, x, y) != kSentinel) inside = false;
                        if (!out && at(px, x, y) == kSentinel) filled = false;
                    }
            }
        expect(inside && filled, "photo cells: every dial pixel drawn and nothing outside the dial (glow and all), "
                                 "every finish, dark and light");

        // An LED: lit, its core outshines its rim and any unlit lens; unlit, the lens still carries its hue.
        const std::vector<PhotoCell> litMid = {{RECT{80, 26, 104, 34}, green, true}};
        const std::vector<PhotoCell> offMid = {{RECT{80, 26, 104, 34}, green, false}};
        const std::vector<uint32_t> ledOn = paint(CellFinish::Led, darkPanel, 0.5f, litMid);
        const std::vector<uint32_t> ledOff = paint(CellFinish::Led, darkPanel, 0.5f, offMid);
        const uint32_t onCore = at(ledOn, 92, 30), onRim = at(ledOn, 81, 33), offCore = at(ledOff, 92, 30);
        const bool tinted = ((offCore >> 8) & 0xFF) > ((offCore >> 16) & 0xFF) && ((offCore >> 8) & 0xFF) > (offCore & 0xFF);
        const uint32_t flatGreen = ((green & 0xFFu) << 16) | (green & 0xFF00u) | ((green >> 16) & 0xFFu);  // as 0x00RRGGBB
        expect(luma(onCore) > luma(flatGreen) + 10 && luma(onCore) > luma(onRim) && luma(onRim) > luma(offCore) &&
                   tinted,
               "LED lens: lit core " + std::to_string(luma(onCore)) + " > its flat colour " +
                   std::to_string(luma(flatGreen)) + " (a hot core) and > rim " + std::to_string(luma(onRim)) +
                   " > unlit " + std::to_string(luma(offCore)) + "; the unlit lens green-tinted");
        // The key light's glint: one pixel inside the rim, top-left (the cell's second row, third column) is
        // lighter than the same spot top-right (its mirror image — the core and rim are symmetric), lit or not.
        const int glintOn = luma(at(ledOn, 82, 27)) - luma(at(ledOn, 101, 27));
        const int glintOff = luma(at(ledOff, 82, 27)) - luma(at(ledOff, 101, 27));
        expect(glintOn > 20 && glintOff > 5,
               "LED glint: top-left inside the rim " + std::to_string(glintOn) + " (lit) / " + std::to_string(glintOff) +
                   " (unlit) lighter than top-right");

        // Glow: on a dark panel a lit LED lights the housing beside it (more with the Glow knob up, none with it
        // down); on a light panel there is none (light added to white is lost).
        const int gx = 106, gy = 30;  // 2 px right of the cell, in the housing
        const uint32_t darkLit = at(ledOn, gx, gy), darkUnlit = at(ledOff, gx, gy);
        const uint32_t knobUp = at(paint(CellFinish::Led, darkPanel, 1.0f, litMid), gx, gy);
        const uint32_t knobOff = at(paint(CellFinish::Led, darkPanel, 0.0f, litMid), gx, gy);
        const uint32_t lightLit = at(paint(CellFinish::Led, lightPanel, 1.0f, litMid), gx, gy);
        const uint32_t lightUnlit = at(paint(CellFinish::Led, lightPanel, 1.0f, offMid), gx, gy);
        expect(luma(darkLit) > luma(darkUnlit) && luma(knobUp) > luma(darkLit) && knobOff == darkUnlit &&
                   lightLit == lightUnlit,
               "LED glow: the housing by a lit cell " + std::to_string(luma(darkLit)) + " > by an unlit one " +
                   std::to_string(luma(darkUnlit)) + ", Glow up " + std::to_string(luma(knobUp)) +
                   ", Glow off none; none on a light panel");
        // ...and it fades to nothing at its reach — no edge. This cell's glow reaches 6 px (0.7 of its 8-px
        // height): its last pixel (5 px out) and the first beyond it match, with Glow up; 1 px out it is bright.
        const std::vector<uint32_t> up = paint(CellFinish::Led, darkPanel, 1.0f, litMid);
        const int nearOut = luma(at(up, 104, 30)), lastIn = luma(at(up, 109, 30)), beyond = luma(at(up, 110, 30));
        expect(std::abs(lastIn - beyond) <= 1 && nearOut > beyond + 10,
               "LED glow fades out: 1 px out " + std::to_string(nearOut) + ", at its reach " + std::to_string(lastIn) +
                   ", beyond " + std::to_string(beyond));

        // The VFD's window is dark glass on a light panel too; the LCD's is a reflective grey-green there.
        const uint32_t vfdField = at(paint(CellFinish::Vfd, lightPanel, 0.5f, {}), 30, 40);
        const uint32_t lcdField = at(paint(CellFinish::Lcd, lightPanel, 0.5f, {}), 30, 40);
        const uint32_t lr = (lcdField >> 16) & 0xFF, lg = (lcdField >> 8) & 0xFF, lb = lcdField & 0xFF;
        expect(luma(vfdField) < 40 && luma(lcdField) > 150 && lg > lr && lg > lb,
               "VFD glass stays dark on a light panel (" + std::to_string(luma(vfdField)) +
                   "); the LCD's field is a light grey-green there (" + std::to_string(lr) + "," + std::to_string(lg) +
                   "," + std::to_string(lb) + ")");

        // The Backlit LCD's and the VFD's unlit cells follow the palette's Dim, as the LED's lens does (and the
        // classic LCD's ghost).
        auto unlitWith = [&](CellFinish f, COLORREF dim) {
            std::vector<uint32_t> px(static_cast<size_t>(bw) * bh, kSentinel);
            PhotoScene sc;
            sc.finish = f;
            sc.panel = darkPanel;
            sc.off = dim;
            sc.pitch = 10;
            PhotoCellCache c;
            paintPhotoCells(px.data(), bw, bh, dial, sc, offMid, c);
            return luma(at(px, 92, 30));
        };
        const int lcdDim = unlitWith(CellFinish::Lcd, RGB(38, 40, 44)), lcdBright = unlitWith(CellFinish::Lcd, RGB(200, 200, 200));
        const int vfdDim = unlitWith(CellFinish::Vfd, RGB(38, 40, 44)), vfdBright = unlitWith(CellFinish::Vfd, RGB(200, 200, 200));
        expect(lcdBright > lcdDim + 20 && vfdBright > vfdDim + 20,
               "unlit Backlit LCD / VFD cells follow Dim: " + std::to_string(lcdDim) + " -> " + std::to_string(lcdBright) +
                   " / " + std::to_string(vfdDim) + " -> " + std::to_string(vfdBright));

        // The cache changes nothing: a frame painted over a warm cache — even one that had to evict (more
        // colours than it keeps) — is the frame a fresh cache paints, and the frame a cache big enough never to
        // evict paints.
        std::vector<PhotoCell> many;
        for (int i = 0; i < 64; ++i) {
            const int x = 20 + (i % 16) * 10, y = 10 + (i / 16) * 10;
            many.push_back({RECT{x, y, x + 8, y + 8}, RGB(4 * i, 255 - 3 * i, 90 + i), (i % 3) != 0});
        }
        PhotoCellCache warm;
        paint(CellFinish::Vfd, darkPanel, 0.5f, many, &warm);
        std::vector<PhotoCell> shuffled(many.rbegin(), many.rend());
        paint(CellFinish::Vfd, darkPanel, 0.5f, shuffled, &warm);
        PhotoCellCache roomy(256);
        const std::vector<uint32_t> truth = paint(CellFinish::Vfd, darkPanel, 0.5f, many, &roomy);
        expect(paint(CellFinish::Vfd, darkPanel, 0.5f, many, &warm) == truth &&
                   paint(CellFinish::Vfd, darkPanel, 0.5f, many) == truth && many.size() > kPhotoSpriteCap,
               "photo cells: a warm evicting cache, a fresh one and one that never evicts paint the same frame");
        // ...and within one frame it keeps a lit cell and an unlit one of the same colour apart (a Spectrum
        // column is exactly that), in either order.
        bool apart = true;
        for (bool litFirst : {true, false})
            for (CellFinish f : {CellFinish::Led, CellFinish::Lcd, CellFinish::Vfd}) {
                const std::vector<PhotoCell> pair = {{RECT{30, 26, 54, 34}, green, litFirst},
                                                     {RECT{120, 26, 144, 34}, green, !litFirst}};
                const std::vector<uint32_t> px = paint(f, darkPanel, 0.5f, pair);
                const uint32_t litPx = at(px, litFirst ? 42 : 132, 30), offPx = at(px, litFirst ? 132 : 42, 30);
                apart = apart && luma(litPx) > luma(offPx) + 40;
            }
        expect(apart, "photo cells: a lit and an unlit cell of one colour in one frame each drawn as itself");
        // ...and a new scene (a skin switch, a new Bg) throws the old cells away: a cache warmed on a dark panel
        // paints a light one as a fresh cache does.
        PhotoCellCache switched;
        paint(CellFinish::Led, darkPanel, 0.5f, litMid, &switched);
        expect(paint(CellFinish::Led, lightPanel, 0.5f, litMid, &switched) == paint(CellFinish::Led, lightPanel, 0.5f, litMid),
               "photo cells: a cache warmed on one panel paints another as a fresh cache does");

        // Stage C: the frame. Its width is the chrome band (a Flat skin: nothing more), a sixteenth of the meter's
        // height once that is more; the dial is what is left inside it.
        bool frameOk = true;
        for (UINT dpi = 96; dpi <= 480; dpi += 24)
            for (int h = 1; h <= 600; ++h) {
                const int chrome = MulDiv(2, static_cast<int>(dpi), 96);
                frameOk = frameOk && photoBezelPx(h, dpi, SkinMaterial::Flat) == chrome &&
                          photoBezelPx(h, dpi, static_cast<SkinMaterial>(9)) == chrome &&  // unknown: as Flat
                          photoBezelPx(h, dpi, SkinMaterial::Brass) == std::max(chrome, h / 16) &&
                          photoDialPx(h, dpi, SkinMaterial::Anodised) == h - 2 * std::max(chrome, h / 16);
            }
        // The ring: every material but Flat fills exactly the ring — nothing inside the window, nothing outside the
        // meter — and Flat, or a material from a newer skin model this build does not know (9), draws nothing.
        const RECT meterRc{20, 10, 180, 50};
        auto bezelFrame = [&](SkinMaterial m, int bpx) {
            std::vector<uint32_t> px(static_cast<size_t>(bw) * bh, kSentinel);
            PhotoBezel bz;
            bz.material = m;
            bz.px = bpx;
            PhotoBezelCache c;
            paintPhotoBezel(px.data(), bw, bh, meterRc, bz, c);
            return px;
        };
        bool ringOk = true;
        for (SkinMaterial m : {SkinMaterial::Anodised, SkinMaterial::Satin, SkinMaterial::Brass, SkinMaterial::NeonGlass,
                               SkinMaterial::Flat, static_cast<SkinMaterial>(9)}) {
            const std::vector<uint32_t> px = bezelFrame(m, 7);
            for (int y = 0; y < bh; ++y)
                for (int x = 0; x < bw; ++x) {
                    const bool inMeter = x >= meterRc.left && x < meterRc.right && y >= meterRc.top && y < meterRc.bottom;
                    const bool inWindow = x >= meterRc.left + 7 && x < meterRc.right - 7 && y >= meterRc.top + 7 &&
                                          y < meterRc.bottom - 7;
                    const bool drawn = at(px, x, y) != kSentinel;
                    const bool known = m != SkinMaterial::Flat && static_cast<int>(m) != 9;
                    const bool want = known && inMeter && !inWindow;
                    if (drawn != want) ringOk = false;
                }
        }
        expect(frameOk && ringOk, "frame: the chrome band or a sixteenth of the height; each material fills exactly the "
                                  "ring round the window, Flat (or an unknown material) nothing");
        // Lit from above-left, a raised frame: the outer edge brighter on the left than on the right and on the top
        // than on the bottom; the lip at the window the other way round. NeonGlass carries its tube's colour down the
        // frame's middle — and, on a frame too narrow for a tube, along its outer edge.
        bool litOk = true;
        std::string litMiss;
        for (SkinMaterial m : {SkinMaterial::Anodised, SkinMaterial::Satin, SkinMaterial::Brass}) {
            const std::vector<uint32_t> px = bezelFrame(m, 7);
            const int my = 30, mx = 100;  // mid-height / mid-width, clear of the rivets
            const bool ok = luma(at(px, 20, my)) > luma(at(px, 179, my)) && luma(at(px, 26, my)) < luma(at(px, 173, my)) &&
                            luma(at(px, mx, 10)) > luma(at(px, mx, 49)) && luma(at(px, mx, 16)) < luma(at(px, mx, 43));
            if (!ok && litOk) litMiss = std::to_string(static_cast<int>(m));
            litOk = litOk && ok;
        }
        auto magenta = [](uint32_t p) {
            const int r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;  // the stock neon is magenta
            return r > 150 && r > g + 60 && b > g + 30;
        };
        const uint32_t tube = at(bezelFrame(SkinMaterial::NeonGlass, 7), 23, 30);  // 3 px in: the frame's middle
        const uint32_t edge2 = at(bezelFrame(SkinMaterial::NeonGlass, 2), 20, 30);  // a 2-px frame's outer pixel
        const int tr = (tube >> 16) & 0xFF, tg = (tube >> 8) & 0xFF, tb = tube & 0xFF;
        expect(litOk && magenta(tube) && magenta(edge2),
               "frame: lit from above-left (outer edge left > right, top > bottom; the lip the reverse); the neon tube "
               "magenta (" + std::to_string(tr) + "," + std::to_string(tg) + "," + std::to_string(tb) +
                   "), a 2-px frame's neon edge too" + (litOk ? std::string() : " (first miss: material " + litMiss + ")"));
    }

    out("== TV Guide rows + coverage (buildGuideModel) ==\n");
    {
        const std::wstring gpath = dir + L"\\guide_selftest.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((gpath + sfx).c_str());
        const long long now = 1'800'000'000;
        auto ch = [](const wchar_t* name, const wchar_t* tvg, const wchar_t* url, int chno = -1,
                     Channel::Kind kind = Channel::Kind::Live) {
            ParsedChannel c;
            c.name = name;
            c.tvgId = tvg;
            c.streamUrl = url;
            c.chno = chno;
            c.kind = kind;
            return c;
        };
        auto pr = [](const wchar_t* cid, long long s, long long e, const wchar_t* t) {
            Programme p;
            p.channelId = cid;
            p.startUtc = s;
            p.stopUtc = e;
            p.title = t;
            p.descr = std::wstring(L"about ") + t;
            return p;
        };
        Database gdb;
        expect(gdb.open(gpath), "guide: a fresh DB opens");
        // A: has a guide link. Two feeds of one channel, where channel number, insertion order and
        // name disagree about which comes first (channel number decides — channelsByPlaylist's
        // order); a film carrying a guide id; a channel the guide has nothing for; one with no id.
        const long long pa = gdb.addPlaylist(L"A", L"http://a", true, 1000, L"http://a/epg");
        gdb.bulkInsertChannels(pa, {ch(L"CNN HD", L"CNN.us@HD", L"http://s/a1", 9),
                                    ch(L"CNN SD", L"cnn.us@SD", L"http://s/a2", 5),
                                    ch(L"A Film", L"movie.xx", L"http://s/a3", -1, Channel::Kind::Movie),
                                    ch(L"BBC", L"BBC.uk", L"http://s/a4"),
                                    ch(L"Quiet", L"none.xx", L"http://s/a5"),
                                    ch(L"Plain", L"", L"http://s/a6")},
                               1000);
        // B: no guide link; one of its ids is on A's guide. C: disabled, with a guide of its own.
        const long long pb = gdb.addPlaylist(L"B", L"http://b", true, 1000);
        gdb.bulkInsertChannels(pb, {ch(L"Local", L"local.xx", L"http://s/b1"),
                                    ch(L"Zed", L"zzz.xx", L"http://s/b2")},
                               1000);
        const long long pc = gdb.addPlaylist(L"C", L"http://c", true, 1000, L"http://c/epg");
        gdb.bulkInsertChannels(pc, {ch(L"Hidden", L"dis.xx", L"http://s/c1")}, 1000);
        expect(gdb.bulkInsertProgrammes(pa, {pr(L"cnn.us", now + 3600, now + 7200, L"Late"),
                                             pr(L"cnn.us", now - 600, now + 3600, L"Early"),
                                             pr(L"cnn.us", now - 90000, now - 86400, L"Yesterday"),  // out of the window
                                             pr(L"bbc.uk", now, now + 1800, L"Football"),
                                             pr(L"movie.xx", now, now + 1800, L"Film Guide"),
                                             pr(L"zzz.xx", now, now + 1800, L"Zed Show"),
                                             pr(L"other.xx", now, now + 1800, L"Nobody's")},
                                        now) == 7,
               "guide: A's guide stored");
        expect(gdb.bulkInsertProgrammes(pc, {pr(L"dis.xx", now, now + 1800, L"Disabled Show")}, now) == 1,
               "guide: C's guide stored");
        gdb.setPlaylistEnabled(pc, false);

        // The join's channel list is channelsByPlaylist's live, id-carrying channels, in its order.
        auto viaList = [&](long long pid) {
            std::vector<std::pair<std::wstring, std::wstring>> v;
            for (const auto& c : gdb.channelsByPlaylist(pid))
                if (!c.tvgId.empty() && c.kind == Channel::Kind::Live) v.emplace_back(c.name, c.tvgId);
            return v;
        };
        std::map<long long, std::vector<std::pair<std::wstring, std::wstring>>> viaQuery;
        long long lastPid = -1;
        bool grouped = true;  // each playlist's channels arrive together, playlists in id order
        for (const auto& c : gdb.liveGuideChannels()) {
            if (c.playlistId < lastPid) grouped = false;
            lastPid = c.playlistId;
            viaQuery[c.playlistId].emplace_back(c.name, c.tvgId);
        }
        expect(grouped && viaQuery[pa] == viaList(pa) && viaQuery[pb] == viaList(pb) &&
                   viaQuery[pc] == viaList(pc) && viaQuery[pa].size() == 4,
               "guide: liveGuideChannels = channelsByPlaylist's live channels with an id, same order");

        const GuideModel m = buildGuideModel(gdb, now);
        std::wstring got;
        for (const auto& r : m.rows) {
            got += (got.empty() ? L"" : L" | ") + r.channelName + L" [" + r.channelId + L"]:";
            for (const auto& p : r.programmes) got += L" " + p.title;
        }
        expect(got == L"BBC [BBC.uk]: Football | CNN SD [cnn.us@SD]: Early Late",
               "guide: rows by name; the lower channel number names a shared id; films, the disabled "
               "playlist and the out-of-window show left out (got " + utf8FromWide(got) + ")");
        expect(!m.rows.empty() && m.rows[0].programmes[0].descr == L"about Football",
               "guide: a programme's description reaches its block");
        const GuideCoverage& cv = m.coverage;
        expect(cv.valid && cv.withId == 5 && cv.shown == 2 && cv.noProgrammes == 1 && cv.inNoLinkPlaylists == 2 &&
                   cv.guideUnmatched == 2,
               "guide: coverage — 5 ids, 2 shown, 1 without programmes, 2 in the unlinked playlist, "
               "2 guide channels matching none (the film's and other.xx; zzz.xx is B's) (got " +
                   std::to_string(cv.withId) + "/" + std::to_string(cv.shown) + "/" +
                   std::to_string(cv.noProgrammes) + "/" + std::to_string(cv.inNoLinkPlaylists) + "/" +
                   std::to_string(cv.guideUnmatched) + ")");
    }

    out("== Guide stored on another connection (Win32's store worker) ==\n");
    {
        using State = Database::ProgrammeSearchState;
        const std::wstring rpath = dir + L"\\store2_selftest.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((rpath + sfx).c_str());
        const long long now = 1'800'000'000;
        auto pr = [](const wchar_t* cid, long long s, const wchar_t* t) {
            Programme p;
            p.channelId = cid;
            p.startUtc = s;
            p.stopUtc = s + 600;
            p.title = t;
            return p;
        };
        auto titles = [](const std::vector<Database::ProgrammeHit>& hs) {
            std::wstring s;
            for (const auto& h : hs) s += (s.empty() ? L"" : L"|") + h.programme.title;
            return s;
        };
        auto chan = [](const wchar_t* name, const wchar_t* tvg, const wchar_t* url) {
            ParsedChannel c;
            c.name = name;
            c.tvgId = tvg;
            c.streamUrl = url;
            return c;
        };
        Database ui;  // the app's connection: it searches, and remembers what it learnt about the index
        expect(ui.open(rpath), "store2: the app's connection opens");
        const long long p1 = ui.addPlaylist(L"P1", L"http://r1", true, 1000, L"http://r1/epg");
        const long long p2 = ui.addPlaylist(L"P2", L"http://r2", true, 1000, L"http://r2/epg");
        ui.bulkInsertChannels(p1, {chan(L"One", L"one.xx", L"http://r/1")}, 1000);
        ui.bulkInsertChannels(p2, {chan(L"Two", L"two.xx", L"http://r/2")}, 1000);
        expect(ui.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Alpha Show")}, now) == 1 &&
                   ui.rebuildProgrammeIndex() && ui.refreshProgrammeSearchChannels() &&
                   titles(ui.searchProgrammes(L"alpha", now, 50)) == L"Alpha Show" &&
                   ui.programmeSearchState() == State::Ready,
               "store2: the app's connection has searched, and remembers Ready");

        Database worker;  // the store worker's connection
        expect(worker.open(rpath, nullptr, /*upgradeSchema=*/false), "store2: a worker connection opens");
        // The worker stores; its rebuild has not run yet. The new first row takes alpha's freed id, so
        // the old index would answer "alpha" with Beta Show — through the app's connection, which was
        // never told. It must notice the other connection's commit by itself.
        expect(worker.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Beta Show"),
                                                pr(L"one.xx", now + 900, L"Gamma Show")}, now) == 2,
               "store2: the worker stores a new guide");
        expect(ui.programmeSearchState() == State::NeedsRebuild,
               "store2: the app's connection sees the index went stale (another connection committed)");
        expect(ui.searchProgrammes(L"alpha", now, 50).empty() &&
                   titles(ui.searchProgrammes(L"beta", now, 50)) == L"Beta Show",
               "store2: meanwhile its search reads the new guide, not the stale index (LIKE)");
        expect(worker.rebuildProgrammeIndex() && ui.programmeSearchState() == State::Ready &&
                   titles(ui.searchProgrammes(L"show", now, 50)) == L"Beta Show|Gamma Show",
               "store2: after the worker's rebuild, Ready again, and the index answers");

        // An error that ends the whole transaction (here a trigger's RAISE(ROLLBACK); for real, a full
        // disk) must stop the store: nothing after it may commit on its own in autocommit.
        expect(worker.bulkInsertProgrammes(p2, {pr(L"two.xx", now + 200, L"Delta Show")}, now) == 1,
               "store2: P2's guide stored");
        {
            sqlite3* raw = nullptr;
            sqlite3_open(utf8FromWide(rpath).c_str(), &raw);
            const bool made = raw && sqlite3_exec(raw,
                                                  "CREATE TRIGGER boom BEFORE INSERT ON epg_programmes"
                                                  " WHEN NEW.title='BOOM' BEGIN SELECT RAISE(ROLLBACK,'boom'); END",
                                                  nullptr, nullptr, nullptr) == SQLITE_OK;
            sqlite3_close(raw);
            expect(made, "store2: (fixture) a trigger that rolls the transaction back");
        }
        const std::wstring refreshedBefore = worker.getSetting(L"epg_refreshed_" + std::to_wstring(p1)).value_or(L"");
        const int boom = worker.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Zeta Show"),
                                                          pr(L"one.xx", now + 200, L"BOOM"),
                                                          pr(L"one.xx", now + 300, L"Eta Show")}, now + 5);
        std::wstring p1Titles;
        for (const auto& p : worker.programmesInWindow(p1, 0, now + 100000))
            p1Titles += (p1Titles.empty() ? L"" : L"|") + p.title;
        expect(boom == 0 && p1Titles == L"Beta Show|Gamma Show" &&
                   worker.getSetting(L"epg_refreshed_" + std::to_wstring(p1)).value_or(L"") == refreshedBefore,
               "store2: a rolled-back store leaves the old guide whole — no rows after it committed alone (got " +
                   utf8FromWide(p1Titles) + ")");
        expect(worker.lastError().find(L"boom") != std::wstring::npos,
               "store2: and says why (lastError)");
        expect(worker.bulkInsertProgrammes(p2, {pr(L"two.xx", now + 400, L"Theta Show")}, now) == 1,
               "store2: the connection is not left inside a transaction — the next store works");

        // Failures that end only their STATEMENT must still roll the whole guide back: the old guide's
        // DELETE, and the refresh-time write (a stamp left unchanged could match the old index's).
        auto rawExec = [&](const char* sql) {
            sqlite3* raw = nullptr;
            sqlite3_open(utf8FromWide(rpath).c_str(), &raw);
            const bool ok = raw && sqlite3_exec(raw, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
            sqlite3_close(raw);
            return ok;
        };
        auto p1Now = [&]() {
            std::wstring t;
            for (const auto& p : worker.programmesInWindow(p1, 0, now + 100000)) t += (t.empty() ? L"" : L"|") + p.title;
            return t;
        };
        expect(rawExec("CREATE TRIGGER nodel BEFORE DELETE ON epg_programmes WHEN OLD.title='Gamma Show'"
                       " BEGIN SELECT RAISE(ABORT,'nodel'); END"),
               "store2: (fixture) a DELETE that fails on its own");
        expect(worker.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Kappa Show")}, now + 6) == 0 &&
                   p1Now() == L"Beta Show|Gamma Show" && worker.lastError().find(L"nodel") != std::wstring::npos,
               "store2: a failed DELETE stores nothing — no new rows on top of the old guide (got " +
                   utf8FromWide(p1Now()) + ")");
        expect(rawExec("DROP TRIGGER nodel") &&
                   rawExec("CREATE TRIGGER noset BEFORE UPDATE ON settings WHEN NEW.key LIKE 'epg_refreshed_%'"
                           " BEGIN SELECT RAISE(ABORT,'noset'); END"),
               "store2: (fixture) a refresh-time write that fails on its own");
        expect(worker.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Kappa Show")}, now + 7) == 0 &&
                   p1Now() == L"Beta Show|Gamma Show" &&
                   worker.getSetting(L"epg_refreshed_" + std::to_wstring(p1)).value_or(L"") == refreshedBefore &&
                   worker.lastError().find(L"noset") != std::wstring::npos,
               "store2: a failed refresh-time write stores nothing, and says why (got " + utf8FromWide(p1Now()) + ")");
        expect(rawExec("DROP TRIGGER noset") &&
                   rawExec("CREATE TRIGGER nomu BEFORE INSERT ON epg_programmes WHEN NEW.title='Mu Show'"
                           " BEGIN SELECT RAISE(ABORT,'nomu'); END"),
               "store2: (fixture) rows that fail on their own");
        // Every row failing keeps what there was; SOME failing stores the rest and says why.
        expect(worker.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Mu Show"),
                                                pr(L"one.xx", now + 200, L"Mu Show")}, now + 8) == 0 &&
                   p1Now() == L"Beta Show|Gamma Show" && worker.lastError().find(L"nomu") != std::wstring::npos,
               "store2: a batch whose every row fails stores nothing — the old guide stays (got " +
                   utf8FromWide(p1Now()) + ")");
        const int partial = worker.bulkInsertProgrammes(p1, {pr(L"one.xx", now + 100, L"Mu Show"),
                                                             pr(L"one.xx", now + 200, L"Nu Show")}, now + 9);
        const std::wstring afterPartial = p1Now();  // (read first: expect's arguments have no set order)
        expect(partial == 1 && afterPartial == L"Nu Show" && worker.lastError().find(L"nomu") != std::wstring::npos,
               "store2: a row failing on its own is skipped, the rest stored, the failure named (got " +
                   utf8FromWide(afterPartial) + ")");
        expect(rawExec("DROP TRIGGER nomu"), "store2: (fixture) dropped");
        // A playlist deleted while its guide downloaded: nothing lands — not even a refresh time.
        const long long gone = 987654;
        expect(worker.bulkInsertProgrammes(gone, {pr(L"one.xx", now + 100, L"Lambda Show")}, now) == 0 &&
                   worker.bulkInsertProgrammes(gone, {}, now) == 0 &&
                   !worker.getSetting(L"epg_refreshed_" + std::to_wstring(gone)).has_value() &&
                   !worker.lastError().empty(),
               "store2: a store for a deleted playlist lands nothing — not even a refresh time, even when empty");
        // An empty feed for a real playlist IS stored — the old guide replaced by nothing — with no error.
        expect(worker.bulkInsertProgrammes(p2, {}, now + 10) == 0 && worker.lastError().empty() &&
                   worker.programmesInWindow(p2, 0, now + 100000).empty(),
               "store2: an empty guide is stored (0, no error), as before");
    }

    out("== Catch-up (Xtream archives: stream ids, timeshift URLs, channel_archive, past results) ==\n");
    {
        // Stream ids: live forms only — a film's or an episode's id is another namespace.
        expect(xtreamLiveStreamId(L"http://h:80/u/p/12345") == 12345 &&
                   xtreamLiveStreamId(L"http://h/live/u/p/678.ts") == 678 &&
                   xtreamLiveStreamId(L"http://h/live/u/p/42.m3u8?token=x") == 42,
               "catchup: live stream ids — /u/p/ID, /live/u/p/ID.ext, a query ignored");
        expect(xtreamLiveStreamId(L"http://h/movie/u/p/99.mp4") == 0 &&
                   xtreamLiveStreamId(L"http://h/series/u/p/5.mkv") == 0 &&
                   xtreamLiveStreamId(L"http://h/timeshift/u/p/60/2026-09-24:10-00/123.ts") == 0 &&
                   xtreamLiveStreamId(L"http://h/u/p/abc") == 0 && xtreamLiveStreamId(L"http://h/a/b/c/d") == 0 &&
                   xtreamLiveStreamId(L"http://h/u/p/1234567890123456") == 0 &&  // 16 digits: no overflow
                   xtreamLiveStreamId(L"not a url") == 0,
               "catchup: not live stream ids — movie, series, timeshift, non-numeric, too long, other shapes");
        {
            XtreamCreds mine;
            mine.origin = L"http://h";
            mine.username = L"movie";  // a username that is also a path word
            mine.password = L"p+w";
            expect(xtreamLiveStreamId(L"http://h/movie/p+w/77") == 77 &&
                       xtreamLiveStreamId(L"http://h/movie/p%2Bw/77", &mine) == 77 &&
                       xtreamLiveStreamId(L"http://h/live/movie/p+w/78.ts", &mine) == 78 &&
                       xtreamLiveStreamId(L"http://h/other/p+w/77", &mine) == 0 &&
                       xtreamLiveStreamId(L"http://h/movie/nope/77", &mine) == 0,
                   "catchup: stream ids — a user named \"movie\"; with a login, only URLs carrying it (decoded)");
        }
        // Timeshift URLs: the start on the SERVER's clock, the login encoded for a path.
        XtreamCreds cr;
        cr.origin = L"http://h:8080";
        cr.username = L"us+er";
        cr.password = L"p@ss";
        expect(xtreamTimeshiftUrl(cr, 891260, 1790325000, 55, 7200) ==
                   L"http://h:8080/timeshift/us%2Ber/p%40ss/55/2026-09-25:10-30/891260.ts",
               "catchup: timeshift URL — server-local start (+2 h), login path-encoded");
        expect(xtreamTimeshiftUrl(cr, 7, 1798759800, 30, 3600).find(L"/2027-01-01:00-30/") != std::wstring::npos &&
                   xtreamTimeshiftUrl(cr, 7, 1798759800, 30, -18000).find(L"/2026-12-31:18-30/") != std::wstring::npos,
               "catchup: timeshift URL — across midnight and the year, both directions");
        expect(xtreamTimeshiftUrl(cr, 0, 1798759800, 30, 0).empty() && xtreamTimeshiftUrl(cr, 7, 1798759800, 0, 0).empty() &&
                   xtreamTimeshiftUrl(XtreamCreds{}, 7, 1798759800, 30, 0).empty(),
               "catchup: timeshift URL — empty without an id, a duration or a login");
        // The server's clock from the account probe.
        XtreamAccount acct;
        expect(parseXtreamAccount(R"({"user_info":{"auth":1,"status":"Active"},"server_info":{"timezone":)"
                                  R"("Europe/Amsterdam","time_now":"2026-07-27 14:39:34","timestamp_now":1785155974}})",
                                  acct) &&
                   acct.timezone == L"Europe/Amsterdam" && acct.serverLocalTime == 1785163174,
               "catchup: account — the server's time zone and wall clock");
        auto offsetOf = [](long long local, long long utc) {
            XtreamAccount a;
            a.serverLocalTime = local;
            a.serverTime = utc;
            int o = 99999;
            return xtreamServerUtcOffset(a, &o) ? o : 99999;
        };
        const long long T = 1785155974;
        expect(offsetOf(T + 7200, T) == 7200 && offsetOf(T + 7201, T) == 7200 && offsetOf(T + 7199, T) == 7200 &&
                   offsetOf(T - 12600, T) == -12600 && offsetOf(T + 20700, T) == 20700 && offsetOf(T, T) == 0,
               "catchup: offset — rounded to the quarter hour: CEST, a second either side, Newfoundland -3:30, "
               "Nepal +5:45, UTC");
        expect(offsetOf(T + 20 * 3600, T) == 99999 && offsetOf(T - 13 * 3600, T) == 99999 &&
                   offsetOf(0, T) == 99999 && offsetOf(T, 0) == 99999,
               "catchup: offset — none past -12 h / +14 h, or without both readings (the stored one is kept)");
        XtreamAccount noClock;
        expect(parseXtreamAccount(R"({"user_info":{"auth":1},"server_info":{"time_now":"yesterday",)"
                                  R"("timestamp_now":1785155974}})", noClock) &&
                   noClock.serverLocalTime == 0 && offsetOf(noClock.serverLocalTime, noClock.serverTime) == 99999,
               "catchup: account — an unreadable time_now gives no offset, not garbage");
        XtreamAccount feb31;
        expect(parseXtreamAccount(R"({"user_info":{"auth":1},"server_info":{"time_now":"2026-02-31 10:00:00"}})",
                                  feb31) &&
                   feb31.serverLocalTime == 0,
               "catchup: account — a date that does not exist (31 February) is refused");
        XtreamAccount feb29, leap29;
        expect(parseXtreamAccount(R"({"user_info":{"auth":1},"server_info":{"time_now":"2026-02-29 10:00:00"}})",
                                  feb29) &&
                   parseXtreamAccount(R"({"user_info":{"auth":1},"server_info":{"time_now":"2028-02-29 10:00:00"}})",
                                      leap29) &&
                   feb29.serverLocalTime == 0 && leap29.serverLocalTime == 1835431200,
               "catchup: account — 29 February only in a leap year (2026 refused, 2028 read)");
        // Which streams keep an archive — every spelling the panels use.
        std::vector<XtreamArchive> arch;
        size_t total = 0;
        expect(parseXtreamLiveArchive(R"([{"stream_id":1,"tv_archive":1,"tv_archive_duration":"3"},)"
                                      R"({"stream_id":"2","tv_archive":"1","tv_archive_duration":2},)"
                                      R"({"stream_id":3,"tv_archive":0,"tv_archive_duration":"3"},)"
                                      R"({"stream_id":4,"tv_archive":1,"tv_archive_duration":0},)"
                                      R"({"stream_id":0,"tv_archive":1,"tv_archive_duration":2},)"
                                      R"({"stream_id":5,"tv_archive":true,"tv_archive_duration":"1"}])",
                                      arch, &total) &&
                   total == 6 && arch.size() == 3 && arch[0].streamId == 1 && arch[0].days == 3 &&
                   arch[1].streamId == 2 && arch[1].days == 2 && arch[2].streamId == 5 && arch[2].days == 1,
               "catchup: get_live_streams — archived streams by any spelling; no archive, 0 days or no id skipped");
        expect(!parseXtreamLiveArchive("<html>502</html>", arch) && !parseXtreamLiveArchive(R"({"a":1})", arch),
               "catchup: get_live_streams — an error page or an object FAILS (not \"no archives\")");
        // The server's zone on the PROGRAMME's day (Win32/platform/TimeZone, the C++20 tz database).
        int summer = 0, winter = 0, ny = 0, sydney = 0, unknown = 12345;
        const bool tzOk = utcOffsetAt(L"Europe/Amsterdam", 1790325000, &summer) &&  // 2026-09-25
                          utcOffsetAt(L"Europe/Amsterdam", 1796083200, &winter) &&  // 2026-12-01
                          utcOffsetAt(L"America/New_York", 1796083200, &ny) &&
                          utcOffsetAt(L"Australia/Sydney", 1796083200, &sydney);
        expect(tzOk && summer == 7200 && winter == 3600 && ny == -18000 && sydney == 39600,
               "catchup: time zones — CEST/CET, New York winter, Sydney summer (got " + std::to_string(summer) + "/" +
                   std::to_string(winter) + "/" + std::to_string(ny) + "/" + std::to_string(sydney) + ")");
        expect(!utcOffsetAt(L"Mars/Olympus_Mons", 1796083200, &unknown) && !utcOffsetAt(L"", 0, &unknown) &&
                   !utcOffsetAt(L"Europe/Zürich", 0, &unknown) && unknown == 12345,
               "catchup: time zones — an unknown, empty or non-ASCII name is refused, the offset untouched");
        // The zone the sync keeps (M2): one that agrees with the clock the probe measured.
        const int cest = 7200, cet = 3600;
        const long long summerT = 1790325000, winterT = 1796083200, dstEnd = 1792890000;  // 2026-10-25 01:00Z
        expect(serverZoneAgrees(L"Europe/Amsterdam", summerT, cest) && serverZoneAgrees(L"Europe/Amsterdam", winterT, cet) &&
                   !serverZoneAgrees(L"Europe/Amsterdam", summerT, cet) &&
                   !serverZoneAgrees(L"America/New_York", summerT, cest) &&
                   !serverZoneAgrees(L"Mars/Olympus_Mons", summerT, cest) && !serverZoneAgrees(L"", summerT, 0),
               "catchup: server zone — agrees at CEST and CET, not with another offset, zone, an unknown or no name");
        expect(serverZoneAgrees(L"Europe/Amsterdam", dstEnd, cest) && serverZoneAgrees(L"Europe/Amsterdam", dstEnd, cet) &&
                   serverZoneAgrees(L"Europe/Amsterdam", dstEnd - 60, cet) &&
                   !serverZoneAgrees(L"Europe/Amsterdam", dstEnd + 3600, cest),
               "catchup: server zone — at the daylight-saving change either offset agrees (two minutes' grace), "
               "an hour on only the new one");
        using Zone = std::optional<std::wstring>;
        const Zone never;  // nothing stored yet
        expect(serverZoneToStore(L"Europe/Amsterdam", never, summerT, &cest) == Zone(L"Europe/Amsterdam") &&
                   serverZoneToStore(L"America/New_York", never, summerT, &cest) == Zone(L"") &&
                   serverZoneToStore(L"America/New_York", Zone(L"Asia/Tokyo"), summerT, &cest) == Zone(L"") &&
                   serverZoneToStore(L"Mars/Olympus_Mons", never, summerT, &cest) == Zone(L""),
               "catchup: zone to store, measured — the probe's zone if it agrees; \"\" (the offset decides) if it "
               "disagrees or is unknown here, and no stored one agrees");
        expect(serverZoneToStore(L"America/New_York", Zone(L"Europe/Amsterdam"), summerT, &cest) ==
                       Zone(L"Europe/Amsterdam") &&
                   serverZoneToStore(L"Mars/Olympus_Mons", Zone(L"Europe/Amsterdam"), summerT, &cest) ==
                       Zone(L"Europe/Amsterdam"),
               "catchup: zone to store, measured — a probe naming a wrong zone keeps the stored one the clock agrees with");
        expect(serverZoneToStore(L"Europe/Amsterdam", Zone(L"Europe/Paris"), summerT, &cest) == Zone(L"Europe/Amsterdam") &&
                   serverZoneToStore(L"", Zone(L"Mars/Olympus_Mons"), summerT, &cest) == Zone(L""),
               "catchup: zone to store, measured — an agreeing probe wins over another stored zone; a stored name "
               "unknown here is refused");
        expect(serverZoneToStore(L"Europe/Amsterdam", Zone(L"Mars/Olympus_Mons"), summerT, nullptr) ==
                   Zone(L"Europe/Amsterdam"),
               "catchup: zone to store, nothing measured — a stored name unknown here counts as none (replaced)");
        // (Without a measurement a name is judged "known here" at the current time, not at the probe's
        // unchecked timestamp — defensive only: MSVC's tz database answers even at a microsecond stamp,
        // so no test here can tell the two apart.)
        expect(serverZoneToStore(L"Mars/Olympus_Mons", Zone(L"Mars/Olympus_Mons"), summerT, nullptr) == Zone(L"") &&
                   serverZoneToStore(L"", Zone(L"Mars/Olympus_Mons"), summerT, nullptr) == never,
               "catchup: zone to store, nothing measured — an unknown probed name stores \"\", nothing probed "
               "leaves an unknown stored one");
        expect(serverZoneToStore(L"", Zone(L"Europe/Amsterdam"), summerT, &cest) == Zone(L"Europe/Amsterdam") &&
                   serverZoneToStore(L"", Zone(L"America/New_York"), summerT, &cest) == Zone(L"") &&
                   serverZoneToStore(L"", Zone(L""), summerT, &cest) == never && serverZoneToStore(L"", never, summerT, &cest) == never,
               "catchup: zone to store, measured, the probe naming none — the STORED zone is checked again");
        expect(serverZoneToStore(L"Europe/Amsterdam", never, summerT, nullptr) == Zone(L"Europe/Amsterdam") &&
                   serverZoneToStore(L"Mars/Olympus_Mons", never, summerT, nullptr) == Zone(L"") &&
                   serverZoneToStore(L"America/New_York", Zone(L""), summerT, nullptr) == never &&
                   serverZoneToStore(L"America/New_York", Zone(L"Europe/Amsterdam"), summerT, nullptr) == never &&
                   serverZoneToStore(L"", never, summerT, nullptr) == never,
               "catchup: zone to store, nothing measured — a name only where none was stored, never over a kept "
               "or refused one");

        // channel_archive, the guide rows and past search results.
        const std::wstring cpath = dir + L"\\catchup_selftest.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((cpath + sfx).c_str());
        const long long now = 1'800'000'000;
        auto ch = [](const wchar_t* name, const wchar_t* tvg, const wchar_t* url, int chno = -1,
                     Channel::Kind kind = Channel::Kind::Live) {
            ParsedChannel c;
            c.name = name;
            c.tvgId = tvg;
            c.streamUrl = url;
            c.chno = chno;
            c.kind = kind;
            return c;
        };
        auto pr = [](const wchar_t* cid, long long s, long long e, const wchar_t* t) {
            Programme p;
            p.channelId = cid;
            p.startUtc = s;
            p.stopUtc = e;
            p.title = t;
            return p;
        };
        Database cdb;
        expect(cdb.open(cpath) && cdb.channelArchiveReady(), "catchup: channel_archive exists on a fresh DB");
        const long long p1 = cdb.addPlaylist(L"P1", L"http://h/get.php?username=u&password=p", true, 1000,
                                             L"http://h/xmltv.php");
        const long long p2 = cdb.addPlaylist(L"P2", L"http://h2/pl", true, 1000);
        cdb.bulkInsertChannels(p1, {ch(L"CNN HD", L"CNN.us@HD", L"http://h/u/p/101", 1),
                                    ch(L"CNN", L"cnn.us", L"http://h/u/p/102", 2),
                                    ch(L"BBC", L"bbc.uk", L"http://h/live/u/p/103.ts", 3),
                                    ch(L"A Film", L"", L"http://h/movie/u/p/101.mp4", -1, Channel::Kind::Movie)},
                               1000);
        cdb.bulkInsertChannels(p2, {ch(L"Other", L"oth.xx", L"http://h2/u/p/201")}, 1000);
        long long cnnHd = 0, cnn = 0, bbc = 0, other = 0;
        const auto urls = cdb.liveChannelUrls(p1);
        for (const auto& [id, url] : urls) {
            const long long sid = xtreamLiveStreamId(url);
            if (sid == 101) cnnHd = id;
            if (sid == 102) cnn = id;
            if (sid == 103) bbc = id;
        }
        for (const auto& row : cdb.liveChannelUrls(p2)) other = row.first;
        expect(urls.size() == 3 && cnnHd && cnn && bbc && other,
               "catchup: liveChannelUrls — the playlist's live channels (not its film), found by stream id");
        {
            // Series episodes and films filed as live (an Xtream playlist's episodes are kind 0) are left
            // out by the first path segment, case-sensitively — a login that is itself "Movie" or
            // "series" keeps its live URLs, which have one segment fewer.
            const long long p3 = cdb.addPlaylist(L"P3", L"http://h3/get.php?username=series&password=p", true, 1000);
            cdb.bulkInsertChannels(p3, {ch(L"Short Movie", L"", L"http://h3/Movie/p/301"),
                                        ch(L"Short series", L"", L"http://h3/series/p/302"),
                                        ch(L"Long movie", L"", L"http://h3/live/movie/p/303.ts"),
                                        ch(L"Trailing slash", L"", L"http://h3/series/p/304/"),
                                        ch(L"Slash in the query", L"", L"http://h3/series/p/305?t=a/b"),
                                        ch(L"An episode", L"", L"http://h3/series/u/p/5.mkv"),
                                        ch(L"A film as live", L"", L"http://h3/movie/u/p/9.mp4")},
                                   1000);
            auto sidsOf = [&](const std::wstring& user) {
                std::set<long long> sids;
                for (const auto& [id, url] : cdb.liveChannelUrls(p3, user)) sids.insert(xtreamLiveStreamId(url));
                return sids;
            };
            const std::set<long long> anyone = sidsOf(L""), named = sidsOf(L"series");
            expect(anyone == std::set<long long>{301, 302, 303},
                   "catchup: liveChannelUrls — series/…/…/… and movie/…/…/… left out; a login \"Movie\" or "
                   "\"series\" keeps its short live URLs (the old NOT LIKE dropped them) (got " +
                       std::to_string(anyone.size()) + ")");
            expect(named == std::set<long long>{0, 301, 302, 303, 304, 305},
                   "catchup: liveChannelUrls — told the user is \"series\", its trailing-slash and query URLs "
                   "are kept (its word's filter off: the episodes come back for the parser to refuse, as 0; "
                   "the films stay out) (got " + std::to_string(named.size()) + ")");
            cdb.deletePlaylist(p3);
        }
        {
            // Matching the list to the playlist (matchArchiveFlags): its own login only. The list's answer
            // stands when it names no archive at all, or when the playlist's URLs read as that login's
            // (L4); only a list naming archives while NONE of the URLs reads keeps the stored flags.
            XtreamCreds mine;
            expect(parseXtreamPlaylistUrl(L"http://h/get.php?username=u&password=p", mine), "catchup: (fixture) login");
            auto sorted = [](std::vector<std::pair<long long, int>> v) {
                std::sort(v.begin(), v.end());
                return v;
            };
            const ArchiveMatch some = matchArchiveFlags(urls, {{101, 1}, {102, 3}, {999, 2}}, mine);
            std::vector<std::pair<long long, int>> want{{cnnHd, 1}, {cnn, 3}};
            expect(some.usable && sorted(some.flags) == sorted(want),
                   "catchup: archive match — the playlist's channels by stream id, an unknown stream ignored");
            const ArchiveMatch none = matchArchiveFlags(urls, {{999, 2}, {998, 1}}, mine);
            expect(none.usable && none.flags.empty(),
                   "catchup: archive match — archives only elsewhere on the line, URLs that read: the answer "
                   "\"none here\" stands (every flag cleared)");
            const ArchiveMatch empty = matchArchiveFlags(urls, {}, mine);
            expect(empty.usable && empty.flags.empty(),
                   "catchup: archive match — a list with no archive at all IS an answer (every flag cleared)");
            XtreamCreds theirs = mine;
            theirs.username = L"someone";
            const ArchiveMatch foreign = matchArchiveFlags(urls, {{101, 1}, {102, 3}}, theirs);
            expect(!foreign.usable && foreign.flags.empty(),
                   "catchup: archive match — no URL reads as this login's: NOT usable (the stored flags are kept)");
            const ArchiveMatch foreignNone = matchArchiveFlags(urls, {}, theirs);
            expect(foreignNone.usable && foreignNone.flags.empty(),
                   "catchup: archive match — a list naming no archive at all is an answer, whatever the URLs");
            // The login crosses from the playlist URL's QUERY ('+' = space) to the stream URLs' PATH
            // ('+' is a '+'): "%20" there is the same user; "+" is not (a panel that writes it so keeps
            // its old flags, by the rule above).
            XtreamCreds enc;
            expect(parseXtreamPlaylistUrl(L"http://h/get.php?username=a+b&password=p%2Fq", enc),
                   "catchup: (fixture) an encoded login");
            const ArchiveMatch spelt = matchArchiveFlags(
                {{1, L"http://h/a%20b/p%2Fq/77"}, {2, L"http://h/a+b/p%2Fq/78"}}, {{77, 1}, {78, 2}}, enc);
            expect(spelt.usable && spelt.flags == std::vector<std::pair<long long, int>>{{1, 1}},
                   "catchup: archive match — the login decoded as a path: %20 matches a query's '+', a path '+' does not");
            expect(!matchArchiveFlags({{2, L"http://h/a+b/p%2Fq/78"}}, {{78, 2}}, enc).usable,
                   "catchup: archive match — a playlist spelling the login only with '+': NOT usable (flags kept)");
        }
        expect(cdb.replaceChannelArchive(p1, {{cnn, 3}, {other, 2}, {bbc, 0}}) &&
                   cdb.channelArchiveDays() == std::unordered_map<long long, int>{{cnn, 3}},
               "catchup: replaceChannelArchive — this playlist's channels only, 0 days skipped");
        bool cnnHdNone = false, cnnThree = false;
        for (const auto& g : cdb.liveGuideChannels()) {
            if (g.id == cnnHd && g.archiveDays == 0) cnnHdNone = true;
            if (g.id == cnn && g.archiveDays == 3) cnnThree = true;
        }
        expect(cnnHdNone && cnnThree, "catchup: liveGuideChannels carries each channel's archive days");

        expect(cdb.bulkInsertProgrammes(p1, {pr(L"cnn.us", now - 3 * 3600, now - 2 * 3600, L"Morning Show"),
                                             pr(L"cnn.us", now - 26 * 3600, now - 25 * 3600, L"Yesterday Show"),
                                             pr(L"cnn.us", now - 5 * 3600, now - 4 * 3600, L"Noon Show"),
                                             pr(L"cnn.us", now - 5 * 86400, now - 5 * 86400 + 3600, L"Old Show"),
                                             pr(L"cnn.us", now - 600, now + 1200, L"Airing Show"),
                                             pr(L"cnn.us", now + 3600, now + 7200, L"Later Show"),
                                             pr(L"bbc.uk", now - 3 * 3600, now - 2 * 3600, L"Past Bbc Show")},
                                        now) == 7,
               "catchup: fixture guide stored");
        const GuideModel gm = buildGuideModel(cdb, now);
        bool rowOk = false;
        for (const auto& r : gm.rows)
            if (r.channelName == L"CNN HD" && r.archiveChannel == cnn && r.archiveDays == 3) rowOk = true;
        expect(rowOk, "catchup: the guide row is named after CNN HD and plays catch-up from its sibling CNN");

        auto titles = [](const std::vector<Database::ProgrammeHit>& hs) {
            std::wstring s;
            for (const auto& h : hs) s += (s.empty() ? L"" : L"|") + h.programme.title;
            return s;
        };
        expect(cdb.rebuildProgrammeIndex() && cdb.refreshProgrammeSearchChannels(), "catchup: search ready");
        const auto plain = cdb.searchProgrammes(L"show", now, 50);
        expect(titles(plain) == L"Airing Show|Later Show",
               "catchup: without archive, search keeps hiding what has ended (got " + utf8FromWide(titles(plain)) + ")");
        const auto withPast = cdb.searchProgrammes(L"show", now, 50, nullptr, true);
        expect(titles(withPast) == L"Airing Show|Later Show|Morning Show|Noon Show|Yesterday Show",
               "catchup: with archive — upcoming first, then ended ones inside the archive, most recent "
               "first; not past it, not on a channel without one (got " + utf8FromWide(titles(withPast)) + ")");
        expect(!withPast.empty() && withPast[0].archiveChannelId == cnn && withPast[0].archiveDays == 3,
               "catchup: a hit names the channel whose archive plays it");
        const auto likePath = cdb.searchProgrammes(L"Sh", now, 50, nullptr, true);  // 2 characters: LIKE
        expect(titles(likePath) == L"Airing Show|Later Show|Morning Show|Noon Show|Yesterday Show",
               "catchup: the LIKE path orders and filters the same way (got " + utf8FromWide(titles(likePath)) + ")");

        // Each block of results has its own limit (L6): a word common among upcoming programmes still
        // shows aired ones.
        {
            bool trunc = false, truncLike = false;
            const auto one = cdb.searchProgrammes(L"show", now, 1, &trunc, true);
            const auto oneLike = cdb.searchProgrammes(L"Sh", now, 1, &truncLike, true);
            expect(titles(one) == L"Airing Show|Morning Show" && trunc && titles(oneLike) == L"Airing Show|Morning Show" &&
                       truncLike,
                   "catchup: a limit per block — the first upcoming AND the latest aired, 'more' said (got " +
                       utf8FromWide(titles(one)) + " / " + utf8FromWide(titles(oneLike)) + ")");
            bool truncNo = true;
            const auto plainOne = cdb.searchProgrammes(L"show", now, 1, &truncNo);
            expect(titles(plainOne) == L"Airing Show" && truncNo,
                   "catchup: without archive, one block and one limit, as before");
            bool upMore = true, pastMore = false, upMoreLike = true, pastMoreLike = false;
            const auto two = cdb.searchProgrammes(L"show", now, 2, &upMore, true, &pastMore);
            const auto twoLike = cdb.searchProgrammes(L"Sh", now, 2, &upMoreLike, true, &pastMoreLike);
            expect(titles(two) == L"Airing Show|Later Show|Morning Show|Noon Show" && !upMore && pastMore &&
                       titles(twoLike) == titles(two) && !upMoreLike && pastMoreLike,
                   "catchup: each block says 'more' of itself — all upcoming shown, the aired cut (got " +
                       utf8FromWide(titles(two)) + ")");
            bool eitherMore = false, eitherMoreLike = false;
            cdb.searchProgrammes(L"show", now, 2, &eitherMore, true);
            cdb.searchProgrammes(L"Sh", now, 2, &eitherMoreLike, true);
            expect(eitherMore && eitherMoreLike,
                   "catchup: without truncatedPast, 'truncated' says so of the aired block too (both paths)");
        }

        // Two siblings keep an archive: the one keeping the LONGEST plays (CNN, 3 days, beside CNN HD's
        // 1 — L5), in the guide's row and in search alike; on a tie, the first in channel order (CNN HD).
        auto rowPick = [&]() {
            GuideArchivePick p;
            long long pid = 0;
            for (const auto& r : buildGuideModel(cdb, now).rows)
                if (r.channelName == L"CNN HD") {
                    p = {r.archiveChannel, r.archiveDays};
                    pid = r.playlistId;
                }
            return std::make_pair(p, pid);
        };
        expect(cdb.replaceChannelArchive(p1, {{cnn, 3}, {cnnHd, 1}}) && cdb.refreshProgrammeSearchChannels(),
               "catchup: both CNN feeds keep an archive");
        const auto [longest, rowPlaylist] = rowPick();
        const auto both = cdb.searchProgrammes(L"morning", now, 50, nullptr, true);
        expect(longest.channel == cnn && longest.days == 3 && rowPlaylist == p1 && both.size() == 1 &&
                   both[0].archiveChannelId == cnn && both[0].archiveDays == 3,
               "catchup: of two archived siblings, the longest archive plays — guide row and search agree");
        expect(cdb.replaceChannelArchive(p1, {{cnn, 2}, {cnnHd, 2}}) && cdb.refreshProgrammeSearchChannels(),
               "catchup: both CNN feeds keep two days");
        const GuideArchivePick tie = rowPick().first;
        const auto tieHits = cdb.searchProgrammes(L"morning", now, 50, nullptr, true);
        expect(tie.channel == cnnHd && tie.days == 2 && tieHits.size() == 1 && tieHits[0].archiveChannelId == cnnHd,
               "catchup: on a tie, the first in channel order plays — guide row and search agree");
        // An open guide takes new flags in place (M1): the picks re-read from the database are the ones a
        // rebuilt guide would make — by the row's or the result's FULL tvg-id, per playlist.
        expect(cdb.replaceChannelArchive(p1, {{cnn, 3}, {cnnHd, 1}}), "catchup: the flags change under an open guide");
        {
            const GuideArchivePicks picks(cdb);
            const GuideArchivePick byRow = picks.pick(p1, L"CNN.us@HD"), byBase = picks.pick(p1, L"cnn.us");
            const GuideArchivePick rebuilt = rowPick().first;
            expect(byRow.channel == rebuilt.channel && byRow.days == rebuilt.days && byRow.channel == cnn &&
                       byBase.channel == cnn && picks.pick(p2, L"CNN.us@HD").channel == 0 &&
                       picks.pick(p1, L"bbc.uk").channel == 0,
                   "catchup: GuideArchivePicks — what a rebuild would pick, by full or base id; none elsewhere");
            // …and what a new search session would: by the hit's own playlist and channel id.
            expect(cdb.refreshProgrammeSearchChannels(), "catchup: (fixture) a new search session");
            const auto hit = cdb.searchProgrammes(L"morning", now, 50, nullptr, true);
            const GuideArchivePick byHit =
                hit.size() == 1 ? picks.pick(hit[0].playlistId, hit[0].channelTvgId) : GuideArchivePick{};
            expect(hit.size() == 1 && byHit.channel == hit[0].archiveChannelId && byHit.days == hit[0].archiveDays &&
                       byHit.channel == cnn,
                   "catchup: GuideArchivePicks — a search result's pick, by its playlist and tvg-id, is the search's");
        }
        expect(cdb.replaceChannelArchive(p1, {{cnn, 2}, {cnnHd, 2}}) &&
                   GuideArchivePicks(cdb).pick(p1, L"cnn.us").channel == cnnHd,
               "catchup: GuideArchivePicks — on a tie, the first in channel order, as a rebuild picks");
        expect(cdb.replaceChannelArchive(p1, {}) && cdb.channelArchiveDays().empty(),
               "catchup: an empty replacement clears the playlist's flags");
        {
            bool more = true, morePast = true;
            const auto none = cdb.refreshProgrammeSearchChannels()
                                  ? cdb.searchProgrammes(L"show", now, 50, &more, true, &morePast)
                                  : std::vector<Database::ProgrammeHit>{};
            expect(titles(none) == L"Airing Show|Later Show" && !more && !morePast,
                   "catchup: no channel keeps an archive — with catch-up, the search as without (got " +
                       utf8FromWide(titles(none)) + ")");
        }
        expect(cdb.replaceChannelArchive(p1, {{cnn, 2}}) && cdb.channelArchiveDays().size() == 1, "catchup: set again");
        cdb.deletePlaylist(p1);
        expect(cdb.channelArchiveDays().empty(), "catchup: a deleted playlist's flags go with its channels (cascade)");
    }

    out("== Channel search (schema v11, FTS5 + triggers) ==\n");
    {
        const std::wstring cpath = dir + L"\\chsearch.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((cpath + sfx).c_str());
        auto ch = [](const wchar_t* name, const wchar_t* group, const wchar_t* url,
                     Channel::Kind kind = Channel::Kind::Live) {
            ParsedChannel c;
            c.name = name;
            c.groupTitle = group;
            c.streamUrl = url;
            c.kind = kind;
            return c;
        };
        auto names = [](const std::vector<Channel>& v) {
            std::wstring s;
            for (const auto& c : v) s += (s.empty() ? L"" : L"|") + c.name;
            return s;
        };
        // A raw connection for what Database does not expose (it runs beside an open Database: WAL).
        auto rawQuery = [&](const char* sql) {
            sqlite3* r = nullptr;
            long long v = -1;
            if (sqlite3_open16(cpath.c_str(), &r) == SQLITE_OK) {
                sqlite3_stmt* q = nullptr;
                if (sqlite3_prepare_v2(r, sql, -1, &q, nullptr) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW)
                    v = sqlite3_column_int64(q, 0);
                if (q) sqlite3_finalize(q);
            }
            if (r) sqlite3_close(r);
            return v;
        };
        auto rawExec = [&](const char* sql) {
            sqlite3* r = nullptr;
            bool ok = false;
            if (sqlite3_open16(cpath.c_str(), &r) == SQLITE_OK)
                ok = sqlite3_exec(r, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
            if (r) sqlite3_close(r);
            return ok;
        };
        // FTS5's own check of an external-content index against its content table: an index out of
        // step with `channels` (a missed insert, delete or rename) fails it.
        auto indexInStep = [&] {
            return rawExec("INSERT INTO channels_fts(channels_fts, rank) VALUES('integrity-check', 1)");
        };
        const std::vector<ParsedChannel> base = {ch(L"TVA QUÉBEC HD", L"CA French", L"http://c/1"),
                                                 ch(L"CBC Toronto", L"CA English", L"http://c/2"),
                                                 ch(L"Sky Sport 1", L"DE Sport", L"http://c/3"),
                                                 ch(L"100% Hits", L"Music", L"http://c/4")};
        long long p1 = 0;
        {
            Database cdb;
            expect(cdb.open(cpath), "chsearch: a fresh DB opens");
            expect(cdb.channelSearchIndexed() && rawQuery("PRAGMA user_version") == 11,
                   "chsearch: a fresh DB reaches v11 (the channel index exists)");
            p1 = cdb.addPlaylist(L"C1", L"http://c1", true, 1000);
            expect(cdb.bulkInsertChannels(p1, base, 1000) == 4, "chsearch: 4 channels stored");
            expect(names(cdb.searchChannels(L"quebec")) == L"TVA QUÉBEC HD",
                   "chsearch: case- and accent-blind through the index ('quebec' finds 'TVA QUÉBEC HD')");
            expect(names(cdb.searchChannels(L"ky spo")) == L"Sky Sport 1", "chsearch: a substring, across a space");
            expect(cdb.searchChannels(L"french").empty(),
                   "chsearch: NAMES only — a group title no longer matches (owner, 2026-09-25)");
            expect(names(cdb.searchChannels(L"To")) == L"CBC Toronto",
                   "chsearch: 2 characters take the LIKE path, names only");
            expect(names(cdb.searchChannels(L"%")) == L"100% Hits" && cdb.searchChannels(L"_").empty(),
                   "chsearch: the LIKE path takes a typed % and _ literally");
            expect(names(cdb.searchChannels(L"0% H")) == L"100% Hits", "chsearch: ...and so does the index path");
            expect(cdb.countUncoveredChannelNames(L"toronto", {}, 100) == 1 &&
                       cdb.countUncoveredChannelNames(L"to", {}, 100) == -1,
                   "chsearch: countUncoveredChannelNames by name; -1 under 3 characters");
            // A refresh renaming a channel keeps its stream URL: the upsert's UPDATE path.
            std::vector<ParsedChannel> renamed = base;
            renamed[0].name = L"TVA Montréal HD";
            expect(cdb.bulkInsertChannels(p1, renamed, 2000) == 4, "chsearch: refreshed with one channel renamed");
            expect(cdb.searchChannels(L"quebec").empty() && names(cdb.searchChannels(L"montreal")) == L"TVA Montréal HD",
                   "chsearch: a rename reaches the index (the update trigger)");
            // Movies: searched, but not counted as channels; retired by a VOD sync; gone with their playlist.
            const long long p2 = cdb.addPlaylist(L"C2", L"http://c2", true, 1000);
            expect(cdb.bulkInsertChannels(p2, {ch(L"Toronto Story", L"Drama", L"http://c/m1", Channel::Kind::Movie),
                                               ch(L"Toronto Nights", L"Drama", L"http://c/m2", Channel::Kind::Movie)},
                                          1000) == 2,
                   "chsearch: two movies stored");
            expect(cdb.searchChannels(L"toronto").size() == 3 && cdb.countUncoveredChannelNames(L"toronto", {}, 100) == 1,
                   "chsearch: movies are searched, but not counted as live channel names");
            // Asked of the INDEX itself: searchChannels joins back to `channels`, so a stale entry for a
            // deleted row would stay invisible there — and wrong the day its rowid is reused.
            expect(cdb.retireMissingChannels(p2, static_cast<int>(Channel::Kind::Movie), {L"http://c/m1"}) == 1 &&
                       rawQuery("SELECT COUNT(*) FROM channels_fts WHERE channels_fts MATCH '\"nights\"'") == 0,
                   "chsearch: a retired movie leaves the index (the delete trigger)");
            cdb.setPlaylistEnabled(p1, false);
            expect(cdb.searchChannels(L"sky sport").empty(), "chsearch: a disabled playlist's channels are not found");
            cdb.setPlaylistEnabled(p1, true);
            cdb.deletePlaylist(p2);
            expect(rawQuery("SELECT COUNT(*) FROM channels_fts WHERE channels_fts MATCH '\"story\"'") == 0,
                   "chsearch: a deleted playlist's channels leave the index (the cascade fires the trigger)");
            // The guide note's count: a name is "not in the guide" only when none of its channels carries
            // a guide row's id — another feed of a channel the guide shows (an FHD beside the HD) is in it.
            const long long p4 = cdb.addPlaylist(L"C4", L"http://c4", true, 1000);
            auto idd = [&](const wchar_t* name, const wchar_t* tvg, const wchar_t* url) {
                ParsedChannel c = ch(name, L"CA", url);
                c.tvgId = tvg;
                return c;
            };
            expect(cdb.bulkInsertChannels(p4, {idd(L"CBC Toronto HD", L"CBC.ca@HD", L"http://c/41"),
                                               idd(L"CBC Toronto FHD", L"cbc.ca@FHD", L"http://c/42"),
                                               idd(L"Toronto One", L"one.ca", L"http://c/43"),
                                               idd(L"Toronto Radio", L"", L"http://c/44")},
                                          1000) == 4,
                   "chsearch: an id-carrying fixture stored");
            // A same-named channel elsewhere with NO id does not uncover a name the guide has (the rule
            // is "none of its channels covered", not whichever channel is read last — this one is).
            const long long p5 = cdb.addPlaylist(L"C5", L"http://c5", true, 1000);
            expect(cdb.bulkInsertChannels(p5, {ch(L"CBC Toronto HD", L"CA", L"http://c/51")}, 1000) == 1,
                   "chsearch: a same-named, id-less channel in another playlist stored");
            const std::unordered_set<std::wstring> guideRows{L"cbc.ca"};
            expect(cdb.countUncoveredChannelNames(L"toronto", guideRows, 100) == 3,
                   "chsearch: countUncoveredChannelNames skips both feeds of the guide's cbc.ca (3 = CBC Toronto, "
                   "Toronto One, Toronto Radio)");
            expect(cdb.countUncoveredChannelNames(L"toronto", guideRows, 5) == -1,
                   "chsearch: ...and gives up (-1) past maxRows matching channels (6 here)");
            // A guide row plays by tvg-id: a movie carrying the same id, listed FIRST, must not win.
            const long long p6 = cdb.addPlaylist(L"C6", L"http://c6", true, 1000);
            ParsedChannel film = idd(L"Dup Film", L"dup.xx", L"http://c/61");
            film.kind = Channel::Kind::Movie;
            expect(cdb.bulkInsertChannels(p6, {film, idd(L"Dup Live", L"dup.xx", L"http://c/62")}, 1000) == 2,
                   "chsearch: a movie and a live channel sharing a tvg-id stored (the movie first)");
            const auto byId = cdb.channelByTvgId(L"dup.xx");
            expect(byId && byId->name == L"Dup Live", "channelByTvgId: the live channel wins over a movie sorted first");
            expect(indexInStep(), "chsearch: the index is in step with channels after inserts, a rename, a "
                                  "retirement and a playlist delete (FTS5 integrity-check)");
        }
        // v10 -> v11 on an existing library: the build fills the index from the rows already there.
        expect(rawExec("BEGIN; DROP TRIGGER channels_fts_ai; DROP TRIGGER channels_fts_ad;"
                       " DROP TRIGGER channels_fts_au; DROP TABLE channels_fts; PRAGMA user_version=10; COMMIT;"),
               "chsearch: fixture turned back into a v10 DB");
        {
            Database cdb;
            expect(cdb.open(cpath) && cdb.channelSearchIndexed(), "chsearch: a v10 DB lands v11 on open");
            expect(names(cdb.searchChannels(L"montreal")) == L"TVA Montréal HD" && indexInStep(),
                   "chsearch: ...with the existing channels indexed");
        }
        // A failed v11 (an ordinary table squats the name) leaves v10 with NO triggers — channel writes
        // keep working — and search on LIKE; the next open, squatter gone, lands v11.
        expect(rawExec("BEGIN; DROP TRIGGER channels_fts_ai; DROP TRIGGER channels_fts_ad;"
                       " DROP TRIGGER channels_fts_au; DROP TABLE channels_fts; CREATE TABLE channels_fts(x);"
                       " PRAGMA user_version=10; COMMIT;"),
               "chsearch: fixture turned into a v10 DB with a squatter table");
        {
            Database cdb;
            expect(cdb.open(cpath) && !cdb.channelSearchIndexed() && rawQuery("PRAGMA user_version") == 10,
                   "chsearch: v11 failed -> stays v10, no crash");
            expect(rawQuery("SELECT COUNT(*) FROM sqlite_master WHERE type='trigger' AND name LIKE 'channels_fts%'") == 0,
                   "chsearch: ...and left no trigger behind");
            expect(cdb.bulkInsertChannels(p1, {ch(L"Late Arrival", L"X", L"http://c/9")}, 3000) == 1,
                   "chsearch: ...so channel writes still work");
            expect(names(cdb.searchChannels(L"sky sport")) == L"Sky Sport 1", "chsearch: ...and search answers by LIKE");
        }
        expect(rawExec("DROP TABLE channels_fts;"), "chsearch: squatter removed");
        {
            Database cdb;
            expect(cdb.open(cpath) && cdb.channelSearchIndexed(), "chsearch: the retried v11 lands on the next open");
            expect(names(cdb.searchChannels(L"arrival")) == L"Late Arrival" && indexInStep(),
                   "chsearch: ...indexing the channel written while it was at v10");
        }
    }

    out("== Scheduled recordings ==\n");
    {
        ScheduledRecording s;
        s.channelId = L"cnn.us";
        s.channelName = L"CNN";
        s.streamUrl = L"http://s/cnn";
        s.userAgent = L"UA/1";
        s.title = L"News";
        s.startUtc = 5000;
        s.stopUtc = 8000;
        s.mux = L"mkv";
        s.createdAt = 1000;
        const long long sid = db.addSchedule(s);
        expect(sid > 0, "addSchedule returns id");

        auto list = db.listSchedules();
        expect(list.size() == 1 && list[0].channelName == L"CNN" &&
                   list[0].streamUrl == L"http://s/cnn" && list[0].startUtc == 5000 &&
                   list[0].stopUtc == 8000 && list[0].mux == L"mkv" &&
                   list[0].status == ScheduleStatus::Pending,
               "listSchedules round-trips the row");

        db.updateScheduleStatus(sid, ScheduleStatus::Recording, L"C:\\rec\\news.mkv");
        auto rec = db.listSchedules();
        expect(rec.size() == 1 && rec[0].status == ScheduleStatus::Recording &&
                   rec[0].filePath == L"C:\\rec\\news.mkv",
               "updateScheduleStatus sets status + file path");

        db.updateScheduleStatus(sid, ScheduleStatus::Done);  // empty path must not clobber
        auto done = db.listSchedules();
        expect(done.size() == 1 && done[0].status == ScheduleStatus::Done &&
                   done[0].filePath == L"C:\\rec\\news.mkv",
               "status update with no path preserves the recorded file");

        db.deleteSchedule(sid);
        expect(db.listSchedules().empty(), "deleteSchedule removes the row");
    }

    out("== Recording rules (DAO) ==\n");
    {
        RecordingRule r;
        r.channelId = L"cnn.us";
        r.channelName = L"CNN";
        r.titleMatch = L"News";
        r.match = RuleMatch::Contains;
        r.leadSec = 60;
        r.trailSec = 120;
        r.mux = L"mkv";
        r.createdAt = 5000;
        const long long rid = db.addRule(r);
        expect(rid > 0, "addRule returns id");

        auto rules = db.listRules();
        expect(rules.size() == 1 && rules[0].channelId == L"cnn.us" && rules[0].titleMatch == L"News" &&
                   rules[0].match == RuleMatch::Contains && rules[0].enabled &&
                   rules[0].leadSec == 60 && rules[0].trailSec == 120 && rules[0].mux == L"mkv",
               "listRules round-trips every field");

        db.setRuleEnabled(rid, false);
        expect(!db.listRules()[0].enabled, "setRuleEnabled(false) persists");
        db.setRuleEnabled(rid, true);

        // deleteRule drops the rule's still-Pending rows but KEEPS its history (Done etc.).
        auto mkRuleSched = [&](long long ruleId, long long start, ScheduleStatus st) {
            ScheduledRecording s;
            s.channelName = L"CNN";
            s.streamUrl = L"http://c";
            s.startUtc = start;
            s.stopUtc = start + 100;
            s.status = st;
            s.ruleId = ruleId;
            s.createdAt = 5000;
            return db.addSchedule(s);
        };
        const long long pendId = mkRuleSched(rid, 10000, ScheduleStatus::Pending);
        const long long doneId = mkRuleSched(rid, 20000, ScheduleStatus::Done);
        const long long otherId = mkRuleSched(0, 30000, ScheduleStatus::Pending);  // one-off
        expect(pendId > 0 && doneId > 0 && otherId > 0, "rule-tagged schedules insert");
        expect(db.listSchedules().size() == 3, "3 schedules queued");
        {
            auto all = db.listSchedules();
            const auto it = std::find_if(all.begin(), all.end(),
                                         [&](const ScheduledRecording& s) { return s.id == pendId; });
            expect(it != all.end() && it->ruleId == rid, "rule_id round-trips on a schedule");
        }

        expect(db.deleteRule(rid), "deleteRule reports that it landed");
        auto left = db.listSchedules();
        expect(db.listRules().empty(), "deleteRule removes the rule");
        expect(left.size() == 2, "deleteRule drops only the rule's PENDING rows (got " +
                                     std::to_string(left.size()) + ")");
        const bool keptDone = std::any_of(left.begin(), left.end(), [&](const ScheduledRecording& s) {
            return s.id == doneId && s.status == ScheduleStatus::Done;
        });
        const bool keptOneOff =
            std::any_of(left.begin(), left.end(), [&](const ScheduledRecording& s) { return s.id == otherId; });
        expect(keptDone, "a Done recording survives its rule's deletion (history)");
        expect(keptOneOff, "an unrelated one-off schedule is untouched");
        for (const auto& s : left) db.deleteSchedule(s.id);  // leave the DB clean for later blocks
    }

    out("== Scheduler planning ==\n");
    {
        auto mk = [](long long id, long long start, long long stop, ScheduleStatus st) {
            ScheduledRecording s;
            s.id = id;
            s.startUtc = start;
            s.stopUtc = stop;
            s.status = st;
            return s;
        };
        using S = ScheduleStatus;
        {  // airing + recorder free -> start
            auto p = planScheduler({mk(1, 100, 200, S::Pending)}, 150, false);
            expect(p.start.size() == 1 && p.start[0] == 1 && p.stop.empty() && p.miss.empty(),
                   "airing + free -> start");
        }
        {  // airing + a manual recording holds the recorder -> stay pending (retry)
            auto p = planScheduler({mk(1, 100, 200, S::Pending)}, 150, true);
            expect(p.start.empty() && p.miss.empty(), "airing + recorder busy -> no start (retry)");
        }
        {  // window fully passed while still pending -> miss
            auto p = planScheduler({mk(1, 100, 200, S::Pending)}, 250, false);
            expect(p.miss.size() == 1 && p.miss[0] == 1 && p.start.empty(), "window passed -> miss");
        }
        {  // recording and now >= stop -> stop
            auto p = planScheduler({mk(1, 100, 200, S::Recording)}, 200, false);
            expect(p.stop.size() == 1 && p.stop[0] == 1 && p.start.empty(), "recording, now>=stop -> stop");
        }
        {  // recording mid-window -> no action
            auto p = planScheduler({mk(1, 100, 200, S::Recording)}, 150, false);
            expect(p.stop.empty() && p.start.empty() && p.miss.empty(), "recording mid-window -> no-op");
        }
        {  // two airing + free -> only ONE starts (single recorder)
            auto p = planScheduler({mk(1, 100, 200, S::Pending), mk(2, 100, 200, S::Pending)}, 150, false);
            expect(p.start.size() == 1, "two airing + free -> only one starts");
        }
        {  // an active recording blocks a second pending from starting
            auto p =
                planScheduler({mk(1, 100, 300, S::Recording), mk(2, 100, 200, S::Pending)}, 150, false);
            expect(p.start.empty() && p.stop.empty(), "busy with a schedule -> no second start");
        }
        {  // future schedule -> nothing yet
            auto p = planScheduler({mk(1, 500, 600, S::Pending)}, 100, false);
            expect(p.start.empty() && p.miss.empty() && p.stop.empty(), "future schedule -> no action");
        }
        {  // Done/Cancelled are inert
            auto p = planScheduler({mk(1, 100, 200, S::Done), mk(2, 100, 200, S::Cancelled)}, 150, false);
            expect(p.start.empty() && p.stop.empty() && p.miss.empty(), "terminal statuses are inert");
        }
    }

    // The macOS team's 2026-08-09 finding (Win32/BACKLOG.md): updateScheduleStatus was void, so a
    // status write LOST under contention was invisible — and planScheduler learns that a SCHEDULE
    // holds the recorder only from the status column. A lost Recording write left the row Pending
    // while the recorder ran; the next tick re-started it over the file in progress. The contended
    // assertions below drive the REAL failure (a second connection holding the writer lock) through
    // the REAL beginScheduledStart the Win32 scheduler calls — not a copy of its logic.
    out("== Schedule status writes that can be LOST ==\n");
    {
        using S = ScheduleStatus;
        ScheduledRecording s;
        s.channelId = L"cnn.us";
        s.channelName = L"CNN";
        s.streamUrl = L"http://s/cnn";
        s.title = L"News";
        s.startUtc = 5000;
        s.stopUtc = 8000;
        s.mux = L"ts";
        s.createdAt = 1000;
        const long long sid = db.addSchedule(s);
        expect(sid > 0, "lost-write fixture: schedule added");
        auto rowOf = [&](long long id) {
            for (const ScheduledRecording& r : db.listSchedules())
                if (r.id == id) return r;
            return ScheduledRecording{};
        };

        expect(db.updateScheduleStatus(sid, S::Pending), "a status write that lands reports true");
        expect(!db.updateScheduleStatus(sid + 100000, S::Done),
               "a status write that matches no row reports false (nothing landed)");

        {  // Pure ordering pin — cheap, no contention: a lost persist must never reach the recorder.
            bool recorderCalled = false;
            const ScheduledStart r = beginScheduledStart([] { return false; },
                                                         [&] { recorderCalled = true; return true; });
            expect(r == ScheduledStart::NotPersisted && !recorderCalled,
                   "beginScheduledStart: persist fails -> the recorder is never started");
        }

        // ---- The genuine failure: another connection holds BEGIN IMMEDIATE (the WAL writer lock),
        // exactly what a VOD sync's bulk transaction does. busy_timeout=5000, so this waits ~5 s.
        sqlite3* locker = nullptr;
        const bool lockOpened = sqlite3_open16(dbPath.c_str(), &locker) == SQLITE_OK;
        const bool locked =
            lockOpened && sqlite3_exec(locker, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK;
        expect(locked, "lost-write fixture: a second connection holds the writer lock");
        if (locked) {
            bool recorderStarted = false;
            const ULONGLONG t0 = GetTickCount64();
            const ScheduledStart r = beginScheduledStart(
                [&] { return db.updateScheduleStatus(sid, S::Recording, L"C:\\rec\\lost.ts"); },
                [&] { recorderStarted = true; return true; });
            const ULONGLONG waited = GetTickCount64() - t0;
            // Proves the false came from WAITING ON THE LOCK and giving up — not from some other,
            // instant failure that would also return false and make this test pass for the wrong
            // reason. (busy_timeout is 5000 ms; allow scheduler slack below it.)
            expect(waited >= 4000,
                   "the contended write genuinely waited out busy_timeout (" + std::to_string(waited) +
                       " ms) before reporting the loss");
            expect(r == ScheduledStart::NotPersisted,
                   "beginScheduledStart reports NotPersisted when the Recording write is lost");
            expect(!recorderStarted,
                   "...and did NOT start the recorder (no un-owned recording to be truncated later)");
            sqlite3_exec(locker, "ROLLBACK", nullptr, nullptr, nullptr);
        }
        if (locker) sqlite3_close(locker);

        const ScheduledRecording after = rowOf(sid);
        expect(after.status == S::Pending && after.filePath.empty(),
               "the lost write left the row Pending with no file path — nothing half-written");
        {
            const SchedulerPlan p = planScheduler({after}, 6000, false);
            expect(p.start.size() == 1 && p.start[0] == sid,
                   "...so the next tick re-emits the start: the retry is clean");
        }

        {  // Uncontended, the same call starts normally and the row records ownership + path.
            bool recorderStarted = false;
            const ScheduledStart r = beginScheduledStart(
                [&] { return db.updateScheduleStatus(sid, S::Recording, L"C:\\rec\\ok.ts"); },
                [&] { recorderStarted = true; return true; });
            const ScheduledRecording row = rowOf(sid);
            expect(r == ScheduledStart::Started && recorderStarted && row.status == S::Recording &&
                       row.filePath == L"C:\\rec\\ok.ts",
                   "uncontended: Started, recorder running, row Recording with its path");
        }
        {  // Recorder refuses AFTER the row says Recording: the caller is told so it can write Failed.
            const ScheduledStart r = beginScheduledStart(
                [&] { return db.updateScheduleStatus(sid, S::Recording, L"C:\\rec\\ok.ts"); },
                [] { return false; });
            expect(r == ScheduledStart::RecorderFailed && rowOf(sid).status == S::Recording,
                   "recorder refuses -> RecorderFailed, and the row still reads Recording (caller "
                   "must write Failed)");
            expect(db.updateScheduleStatus(sid, S::Failed) && rowOf(sid).status == S::Failed,
                   "...which it can: Failed lands and the row is inert");
        }
        expect(db.deleteSchedule(sid), "deleteSchedule reports a DELETE that landed");
    }

    // The write-behind for lost TERMINAL statuses — and the defect adversarial review found in its
    // first draft: scheduled_recordings.id is a plain INTEGER PRIMARY KEY, so SQLite hands a deleted
    // top id to the next insert, and a decision keyed by id alone stamped itself onto that unrelated
    // new schedule. These run the real overlay/flush functions the Win32 tick calls, against REAL
    // rowid reuse in this schema, with the real updateScheduleStatus as the writer.
    out("== Lost-status write-behind vs rowid reuse ==\n");
    {
        using S = ScheduleStatus;
        auto mkRow = [](long long start, const wchar_t* url) {
            ScheduledRecording s;
            s.channelName = L"CNN";
            s.streamUrl = url;
            s.title = L"News";
            s.startUtc = start;
            s.stopUtc = start + 1000;
            s.mux = L"ts";
            s.createdAt = 4242;
            return s;
        };
        const long long idA = db.addSchedule(mkRow(10000, L"http://s/a"));
        const long long idB = db.addSchedule(mkRow(20000, L"http://s/b"));  // the TOP id
        expect(idA > 0 && idB > idA, "write-behind fixture: two schedules, B holds the top id");
        // A MISSING row must not look like a real one: a default ScheduledRecording reads Pending,
        // which is exactly what several assertions below expect — they would pass on a vanished row.
        auto findRow = [](const std::vector<ScheduledRecording>& rows, long long id) {
            for (const ScheduledRecording& r : rows)
                if (r.id == id) return r;
            ScheduledRecording none;
            none.id = -1;
            none.status = ScheduleStatus::Failed;  // no assertion in this block expects Failed
            return none;
        };
        int writes = 0;
        auto writer = [&](long long id, S s) { ++writes; return db.updateScheduleStatus(id, s); };

        // As if the user's Cancel of B had been LOST: the decision is pinned to B's identity.
        PendingStatusWrites pending;
        pending[idB] = pendingWriteFor(findRow(db.listSchedules(), idB), S::Cancelled);
        expect(pendingWriteTarget(db.listSchedules(), idB, pending[idB]) == PendingWriteTarget::SameRow,
               "a remembered decision targets its own row while that row exists");
        {
            auto view = db.listSchedules();
            overlayPendingWrites(view, pending);
            expect(findRow(view, idB).status == S::Cancelled && findRow(view, idA).status == S::Pending,
                   "the overlay shows the planner the decision, and ONLY on its own row");
        }

        // The user deletes B (the manager's Remove). The decision's row is gone.
        expect(db.deleteSchedule(idB), "write-behind fixture: B deleted");
        expect(pendingWriteTarget(db.listSchedules(), idB, pending[idB]) == PendingWriteTarget::Absent,
               "...its decision now has no target (Absent)");
        writes = 0;
        expect(flushPendingWrites(db.listSchedules(), pending, writer) == 0 && writes == 0 &&
                   pending.count(idB) == 1,
               "an Absent decision is never written (no UPDATE to wait on the lock) and is kept");

        // A NEW, unrelated schedule is inserted — and SQLite gives it B's old id. This is the premise
        // of the whole defect; if it ever stops holding, the assertions after it test nothing.
        const long long idC = db.addSchedule(mkRow(30000, L"http://s/c"));
        expect(idC == idB, "premise: SQLite reuses the deleted top rowid for the next insert (got " +
                               std::to_string(idC) + ", B was " + std::to_string(idB) + ")");
        expect(pendingWriteTarget(db.listSchedules(), idC, pending[idB]) == PendingWriteTarget::Reused,
               "the reused id is recognised as a DIFFERENT row (Reused)");
        {
            auto view = db.listSchedules();
            overlayPendingWrites(view, pending);
            // Backed by the planner, not just the status field: inside C's window (30000..31000) it
            // must actually be STARTED. This is the regression the block exists to catch — an overlay
            // that dropped or relabelled the reused row would leave C silently never recording.
            const SchedulerPlan p = planScheduler(view, 30500, false);
            expect(findRow(view, idC).status == S::Pending &&
                       std::find(p.start.begin(), p.start.end(), idC) != p.start.end(),
                   "the new schedule does NOT inherit the dead row's Cancelled — the planner starts it");
        }
        writes = 0;
        expect(flushPendingWrites(db.listSchedules(), pending, writer) == 0 && writes == 0 &&
                   pending.empty(),
               "the stale decision is discarded unwritten");
        expect(findRow(db.listSchedules(), idC).status == S::Pending,
               "...and the new schedule is still Pending in the DB — nothing was stamped onto it");

        {  // One writer lock: after the first lost write, a flush must stop writing (each further
           // attempt would be another busy_timeout stall on the UI thread) — but keep every entry.
            PendingStatusWrites two;
            two[idA] = pendingWriteFor(findRow(db.listSchedules(), idA), S::Missed);
            two[idC] = pendingWriteFor(findRow(db.listSchedules(), idC), S::Missed);
            int attempts = 0;
            const int landed = flushPendingWrites(db.listSchedules(), two,
                                                  [&](long long, S) { ++attempts; return false; });
            expect(landed == 0 && attempts == 1 && two.size() == 2,
                   "a flush stops writing after the first loss, and keeps every entry for next time");
        }

        // The ordinary retry: a decision for a row that still exists lands and is removed.
        pending[idA] = pendingWriteFor(findRow(db.listSchedules(), idA), S::Missed);
        writes = 0;
        expect(flushPendingWrites(db.listSchedules(), pending, writer) == 1 && writes == 1 &&
                   pending.empty() && findRow(db.listSchedules(), idA).status == S::Missed,
               "a SameRow decision is written, lands, and leaves the queue");

        expect(db.deleteSchedule(idA) && db.deleteSchedule(idC),
               "write-behind fixture: cleaned up for later blocks");
    }

    out("== Wake-timer policy (preflight) ==\n");
    {
        using W = WakeTimerSetting;
        // (hasBattery, onBattery, ac, dc) — rtcWakeCapable defaults true; overridden where tested.
        auto decide = [](bool hasBat, bool onBat, W ac, W dc) {
            WakePolicyInputs in;
            in.hasBattery = hasBat;
            in.onBattery = onBat;
            in.ac = ac;
            in.dc = dc;
            return decideWakePolicy(in);
        };
        {  // desktop, wake timers on -> nothing to say
            auto v = decide(false, false, W::Enable, W::Enable);
            expect(v.willWake && v.reason == WakeBlock::None && !v.otherSourceBlocked,
                   "desktop + wake timers enabled -> wakes, silent");
        }
        {  // the two blocking settings, on the source in use
            auto v = decide(false, false, W::Disable, W::Enable);
            expect(!v.willWake && v.reason == WakeBlock::TimersDisabled,
                   "AC wake timers disabled -> blocked (TimersDisabled)");
            auto i = decide(false, false, W::ImportantOnly, W::Enable);
            expect(!i.willWake && i.reason == WakeBlock::ImportantOnly,
                   "AC important-timers-only -> blocked (an app task is not 'important')");
        }
        {  // the source in use selects the index — DC only counts while discharging
            expect(decide(true, true, W::Disable, W::Enable).willWake,
                   "on battery reads DC (enabled), ignoring a disabled AC");
            expect(!decide(true, true, W::Enable, W::Disable).willWake,
                   "on battery + DC disabled -> blocked even though AC is enabled");
            expect(decide(true, false, W::Enable, W::Disable).willWake,
                   "plugged in reads AC (enabled), ignoring a disabled DC");
        }
        {  // the real-world laptop default: AC=Enable, DC=Disable. Records tonight, misses
           // tomorrow's airing if unplugged first — warn softly rather than stay silent.
            auto v = decide(true, false, W::Enable, W::Disable);
            expect(v.willWake && v.reason == WakeBlock::None && v.otherSourceBlocked,
                   "plugged-in laptop with DC disabled -> wakes now, flags the other source");
            auto b = decide(true, true, W::Disable, W::Enable);
            expect(b.willWake && b.otherSourceBlocked,
                   "on battery with AC disabled -> wakes now, flags the other source");
        }
        {  // a desktop has no DC state to switch to, so its DC index must never raise the flag
            auto v = decide(false, false, W::Enable, W::Disable);
            expect(v.willWake && !v.otherSourceBlocked,
                   "desktop (no battery) ignores the DC index entirely");
        }
        {  // An unreadable battery gauge (BatteryFlag 0xFF) reports hasBattery=false while the
           // machine really is discharging. Trusting it would read AC and promise a wake that the
           // DC policy refuses — the one false POSITIVE this feature must never emit.
            auto v = decide(false, true, W::Enable, W::Disable);
            expect(!v.willWake && v.reason == WakeBlock::TimersDisabled,
                   "onBattery implies a battery: reads DC even when hasBattery is misreported");
            auto o = decide(false, true, W::Disable, W::Enable);
            expect(o.willWake && o.otherSourceBlocked,
                   "onBattery without hasBattery still flags the blocked other source");
        }
        {  // hardware trumps policy, and beats a perfectly enabled plan
            WakePolicyInputs in;
            in.rtcWakeCapable = false;
            auto v = decideWakePolicy(in);
            expect(!v.willWake && v.reason == WakeBlock::NoRtcCapability,
                   "no RTC wake capability -> blocked, regardless of the power plan");
        }
        {  // an unreadable/newer index must fail OPEN — never nag on a policy we can't read
            auto v = decide(false, false, W::Unknown, W::Unknown);
            expect(v.willWake && v.reason == WakeBlock::None, "unknown AC index -> fail open");
            auto o = decide(true, false, W::Enable, W::Unknown);
            expect(o.willWake && !o.otherSourceBlocked, "unknown DC index -> no mismatch warning");
        }
    }

    out("== Recording rules (EPG expansion) ==\n");
    {
        expect(normaliseTvgId(L"CNN.us@SD") == L"cnn.us", "normaliseTvgId strips @feed + lowercases");


        expect(normaliseTvgId(L"") == L"", "normaliseTvgId tolerates empty");

        auto prog = [](const wchar_t* chan, const wchar_t* title, long long a, long long b) {
            Programme p;
            p.channelId = chan;
            p.title = title;
            p.startUtc = a;
            p.stopUtc = b;
            return p;
        };
        auto rule = [](long long id, const wchar_t* chan, const wchar_t* title, RuleMatch m) {
            RecordingRule r;
            r.id = id;
            r.channelId = chan;
            r.channelName = L"CNN";
            r.titleMatch = title;
            r.match = m;
            return r;
        };
        // now=1000, horizon=100000. Two airings of "News" + one "Movie" on the same channel.
        const std::vector<Programme> progs = {
            prog(L"CNN.us", L"News", 2000, 3000),
            prog(L"CNN.us", L"Movie", 3000, 4000),
            prog(L"CNN.us", L"News", 90000, 91000),
            prog(L"BBC.uk", L"News", 2000, 3000),  // different channel
        };
        {  // exact title + channel -> both News airings on CNN only
        // Locale-independent case folding. The app never calls setlocale(), so the old bare
        // towlower() folded only A-Z: a Contains rule for "cafe"-with-an-accent silently missed the
        // uppercase airing. Asserted through the public expander, since both sides of a match fold.
        {
            auto foldHit = [&](const wchar_t* progTitle, const wchar_t* ruleTitle) {
                std::vector<Programme> ps{prog(L"cnn.us", progTitle, 2000, 3000)};
                return expandRules({rule(9, L"cnn.us", ruleTitle, RuleMatch::Contains)}, ps, {},
                                   1000, 100000)
                    .size();
            };
            expect(foldHit(L"CAFÉ MUSIC", L"café") == 1, "fold: Latin-1 accents");
            expect(foldHit(L"ТВ Новости", L"тв") == 1,
                   "fold: Cyrillic");
            expect(foldHit(L"ΕΡΤ ΝΕΑ", L"ερτ") == 1,
                   "fold: Greek");
            expect(foldHit(L"ΉΛΙΟΣ ΚΑΙ ΘΑΛΑΣΣΑ", L"ήλιο") == 1,
                   "fold: Greek capital with a tonos (Ή = ή)");
            expect(foldHit(L"Ο ΚΟΣΜΟΣ ΣΗΜΕΡΑ", L"κοσμος") == 1,
                   "fold: Greek final sigma (ς = Σ)");
            expect(foldHit(L"ΆΡΗΣ", L"άρης") == 1 && foldHit(L"ΈΛΛΗΝΕΣ ΣΤΟ ΠΑΓΚΟΣΜΙΟ", L"έλληνες") == 1 &&
                       foldHit(L"ΌΛΥΜΠΟΣ", L"όλυμπος") == 1 && foldHit(L"ΏΡΑ ΓΙΑ ΝΈΑ", L"ώρα") == 1 &&
                       foldHit(L"ΠΡΟΪΟΝ", L"προϊον") == 1,
                   "fold: Greek tonos capitals + final sigma together (Ά Έ Ό Ώ Ϊ)");
            expect(foldHit(L"Ίδρυμα Ωνάση", L"ίδρυμα") == 1 && foldHit(L"Ύπνος και όνειρα", L"ύπνος") == 1 &&
                       foldHit(L"ΠΡΩΤΕΫΟΥΣΑ", L"πρωτεϋουσα") == 1,
                   "fold: Greek title case too (Ί Ύ), and Ϋ");
            expect(foldHit(L"ȘTIRI ȚĂRII", L"știri") == 1 && foldHit(L"ȘTIRI ȚĂRII", L"țării") == 1,
                   "fold: Romanian comma-below capitals (Ș Ț)");
            expect(foldHit(L"ȘTIRI", L"stiri") == 0, "fold: ...still case-only: ș is not s");
            {  // the owner-facing case: an EXACT rule typed in lower case, the airing in capitals
                std::vector<Programme> ps{prog(L"cnn.us", L"ΆΡΗΣ", 2000, 3000)};
                expect(expandRules({rule(9, L"cnn.us", L"άρης", RuleMatch::Exact)}, ps, {}, 1000, 100000).size() == 1,
                       "fold: an Exact rule 'άρης' matches the airing 'ΆΡΗΣ'");
            }
            expect(foldHit(L"ΑΡΗΣ", L"άρης") == 0,
                   "fold: still CASE-only — a tonos is not stripped (ΑΡΗΣ does not match άρης)");
            expect(foldHit(L"ŽIVOT", L"život") == 1, "fold: Latin Extended-A");
            expect(foldHit(L"NEWS AT TEN", L"news") == 1, "fold: plain ASCII still works");
            expect(foldHit(L"ニュース", L"ニュース") == 1,
                   "fold: caseless scripts pass through");
            expect(foldHit(L"Sport", L"news") == 0, "fold: a non-match is still a non-match");
        }
            auto v = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {}, 1000, 100000);
            expect(v.size() == 2, "exact rule matches both airings (got " + std::to_string(v.size()) + ")");
            expect(v.size() == 2 && v[0].ruleId == 5 && v[0].title == L"News" &&
                       v[0].status == ScheduleStatus::Pending,
                   "generated rows carry ruleId + title + Pending");
        }
        {  // the rule's channel id is matched on the normalised base id (@feed / case)
            auto v = expandRules({rule(5, L"CNN.us@HD", L"news", RuleMatch::Exact)}, progs, {}, 1000, 100000);
            expect(v.size() == 2, "channel + title match are case/@feed insensitive");
        }
        {  // empty channelId == any channel
            RecordingRule any = rule(6, L"", L"News", RuleMatch::Exact);
            auto v = expandRules({any}, progs, {}, 1000, 100000);
            expect(v.size() == 3, "empty channelId matches any channel (got " + std::to_string(v.size()) + ")");
        }
        {  // Contains
            auto v = expandRules({rule(7, L"cnn.us", L"ov", RuleMatch::Contains)}, progs, {}, 1000, 100000);
            expect(v.size() == 1 && v[0].title == L"Movie", "contains match");
        }
        {  // disabled rule yields nothing; empty title pattern is refused (would match all)
            RecordingRule off = rule(8, L"cnn.us", L"News", RuleMatch::Exact);
            off.enabled = false;
            expect(expandRules({off}, progs, {}, 1000, 100000).empty(), "disabled rule expands to nothing");
            expect(expandRules({rule(9, L"cnn.us", L"", RuleMatch::Contains)}, progs, {}, 1000, 100000).empty(),
                   "empty title pattern never matches");
        }
        {  // horizon + already-finished programmes are skipped
            auto v = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {}, 1000, 50000);
            expect(v.size() == 1 && v[0].startUtc == 2000, "horizon excludes the far airing");
            auto w = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {}, 3500, 100000);
            expect(w.size() == 1 && w[0].startUtc == 90000, "a finished programme is not scheduled");
        }
        {  // lead/trail padding
            RecordingRule pad = rule(5, L"cnn.us", L"Movie", RuleMatch::Exact);
            pad.leadSec = 60;
            pad.trailSec = 120;
            auto v = expandRules({pad}, progs, {}, 1000, 100000);
            expect(v.size() == 1 && v[0].startUtc == 2940 && v[0].stopUtc == 4120,
                   "lead/trail padding applied");
        }
        {  // dedup vs existing rows — ANY status, so a cancelled slot never comes back
            ScheduledRecording done;
            done.channelId = L"CNN.us@SD";  // normalised on both sides
            done.startUtc = 2000;
            done.status = ScheduleStatus::Cancelled;
            auto v = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {done}, 1000, 100000);
            expect(v.size() == 1 && v[0].startUtc == 90000,
                   "a cancelled airing is not recreated (dedup on channel+start)");
        }
        {  // two rules matching the same airing collapse to ONE recording
            auto v = expandRules({rule(1, L"cnn.us", L"News", RuleMatch::Exact),
                                  rule(2, L"cnn.us", L"New", RuleMatch::Contains)},
                                 progs, {}, 1000, 100000);
            expect(v.size() == 2, "overlapping rules dedup onto one row per airing");
        }
        {  // Tombstones are LOAD-BEARING: every terminal status must block re-creation, which is
           // why the schedules manager cancels (rather than deletes) a rule's pending airing.
            auto blocks = [&](ScheduleStatus stt) {
                ScheduledRecording t;
                t.channelId = L"CNN.us";
                t.startUtc = 2000;
                t.status = stt;
                auto v = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {t}, 1000,
                                     100000);
                return v.size() == 1 && v[0].startUtc == 90000;  // only the far airing remains
            };
            expect(blocks(ScheduleStatus::Cancelled) && blocks(ScheduleStatus::Done) &&
                       blocks(ScheduleStatus::Missed) && blocks(ScheduleStatus::Failed) &&
                       blocks(ScheduleStatus::Pending) && blocks(ScheduleStatus::Recording),
                   "an existing row of ANY status blocks re-creating that airing");
            // Skipped is the whole point of the status: the rule must NOT re-queue this airing,
            // while still queuing every other episode (the far airing at 90000 survives).
            expect(blocks(ScheduleStatus::Skipped),
                   "a Skipped airing is a tombstone — the rule does not re-queue it");
        }
        {  // --- Padding-proof dedup (v7): a rule row owns its airing across lead/trail edits ---
           // The slot key is the PADDED start, so editing a rule's lead used to orphan the
           // existing row: a mid-recording lead edit spawned a duplicate Pending row that could
           // never start (recorder busy) and rotted into a phantom Missed, and a Cancelled
           // future airing's tombstone was resurrected. The stable identity is the programme's
           // unpadded start, persisted as progStartUtc (schema v7); pre-v7 rows fall back to
           // title-scoped window containment. Manual rows (ruleId 0) keep slot-only dedup.
            ScheduledRecording rec;  // created when the rule had leadSec=60 / trailSec=120
            rec.channelId = L"CNN.us";
            rec.title = L"News";
            rec.startUtc = 1940;  // 2000 - 60 (the OLD lead)
            rec.stopUtc = 3120;   // 3000 + 120
            rec.status = ScheduleStatus::Recording;
            rec.ruleId = 5;
            rec.progStartUtc = 2000;  // the airing's unpadded start (v7)
            RecordingRule edited = rule(5, L"cnn.us", L"News", RuleMatch::Exact);  // lead now 0
            auto v = expandRules({edited}, progs, {rec}, 2500 /*mid-airing*/, 100000);
            expect(v.size() == 1 && v[0].startUtc == 90000,
                   "a lead edit mid-recording does not duplicate the in-progress airing");
            expect(v.size() == 1 && v[0].progStartUtc == 90000,
                   "new rows persist the unpadded programme start");

            rec.status = ScheduleStatus::Cancelled;  // future tombstone, padding since edited
            auto w = expandRules({edited}, progs, {rec}, 1000, 100000);
            expect(w.size() == 1 && w[0].startUtc == 90000,
                   "a cancelled airing stays cancelled after a lead edit");

            // Pre-v7 row (progStartUtc 0): the title-scoped containment fallback still owns it.
            rec.status = ScheduleStatus::Recording;
            rec.progStartUtc = 0;
            auto lg = expandRules({edited}, progs, {rec}, 2500, 100000);
            expect(lg.size() == 1 && lg[0].startUtc == 90000,
                   "legacy (pre-v7) row: containment fallback prevents the duplicate");
            // ...but the fallback is title-scoped: a DIFFERENT programme nested inside a rule
            // row's padding window is NOT swallowed (its recording would be silently lost when
            // the containing row is Cancelled/Failed).
            ScheduledRecording game;  // legacy row [1000, 20000] spans the Movie airing
            game.channelId = L"CNN.us";
            game.title = L"Football";
            game.startUtc = 1000;
            game.stopUtc = 20000;
            game.status = ScheduleStatus::Failed;
            game.ruleId = 9;
            auto nest = expandRules({rule(5, L"cnn.us", L"Movie", RuleMatch::Exact)}, progs,
                                    {game}, 1000, 100000);
            expect(nest.size() == 1 && nest[0].startUtc == 3000,
                   "a different programme nested in a legacy row's window is still scheduled");

            ScheduledRecording manual;  // ruleId 0: spans both near airings, suppresses neither
            manual.channelId = L"CNN.us";
            manual.startUtc = 1000;
            manual.stopUtc = 20000;
            manual.status = ScheduleStatus::Pending;
            auto m = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {manual},
                                 1000, 100000);
            expect(m.size() == 2, "a spanning manual row does not suppress rule airings");

            // Two rules with DIFFERENT padding matching the same airing still collapse to one
            // row (the "two rules -> one recording" promise, previously defeated by padding).
            RecordingRule a = rule(1, L"cnn.us", L"News", RuleMatch::Exact);
            a.leadSec = 60;
            auto t = expandRules({a, rule(2, L"cnn.us", L"New", RuleMatch::Contains)}, progs, {},
                                 1000, 100000);
            expect(t.size() == 2, "different-padding rules still collapse onto one row per airing");

            // The other direction: lead INCREASED, so the new padded start lands EARLIER than
            // the stored one — the slot key differs either way; the airing identity still owns it.
            ScheduledRecording bare;  // created with lead 0
            bare.channelId = L"CNN.us";
            bare.title = L"News";
            bare.startUtc = 2000;
            bare.stopUtc = 3000;
            bare.status = ScheduleStatus::Recording;
            bare.ruleId = 5;
            bare.progStartUtc = 2000;
            RecordingRule wider = rule(5, L"cnn.us", L"News", RuleMatch::Exact);
            wider.leadSec = 300;
            auto u = expandRules({wider}, progs, {bare}, 2500, 100000);
            expect(u.size() == 1 && u[0].startUtc == 89700,  // 90000 - lead 300
                   "a lead increase mid-recording does not duplicate the in-progress airing");

            // Back-to-back SAME-TITLE bulletins with trail >= the next airing's duration: the
            // unpadded identity keeps them distinct (window containment alone would swallow
            // every second bulletin — no row, no Missed, silent loss).
            std::vector<Programme> bulletins = {prog(L"CNN.us", L"News", 2000, 3000),
                                                prog(L"CNN.us", L"News", 3000, 4000)};
            RecordingRule longTrail = rule(4, L"cnn.us", L"News", RuleMatch::Exact);
            longTrail.trailSec = 3000;  // >= the 1000-second bulletin length
            auto bb = expandRules({longTrail}, bulletins, {}, 1000, 100000);
            expect(bb.size() == 2, "back-to-back same-title airings each keep their own row");

            // Edit flow with a big trail: the surviving in-progress row must not suppress the
            // rule's NEXT airing (whose Pending row the edit just cleared for re-creation).
            ScheduledRecording live;  // recording News [2000,3000], trail spans far beyond
            live.channelId = L"CNN.us";
            live.title = L"News";
            live.startUtc = 2000;
            live.stopUtc = 95000;  // huge trail: window covers the 90000 airing entirely
            live.status = ScheduleStatus::Recording;
            live.ruleId = 5;
            live.progStartUtc = 2000;
            auto fut = expandRules({rule(5, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {live},
                                   2500, 100000);
            expect(fut.size() == 1 && fut[0].startUtc == 90000 && fut[0].progStartUtc == 90000,
                   "a big-trail in-progress row does not suppress the rule's next airing");
        }
        {  // --- Episode dedup: skip a REPEAT airing of an already-scheduled episode ---
            auto ep = [](const wchar_t* chan, const wchar_t* title, long long a, long long b,
                         const wchar_t* epnum, const wchar_t* sub) {
                Programme p;
                p.channelId = chan;
                p.title = title;
                p.startUtc = a;
                p.stopUtc = b;
                p.episodeNum = epnum;
                p.subTitle = sub;
                return p;
            };
            {  // same show + same episode-num on two airings -> record ONCE
                std::vector<Programme> ps = {ep(L"CNN.us", L"Doctor Who", 2000, 3000, L"1.1.0/1", L""),
                                             ep(L"CNN.us", L"Doctor Who", 90000, 91000, L"1.1.0/1", L"")};
                auto v = expandRules({rule(5, L"cnn.us", L"Doctor Who", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 1, "repeat of the same episode-num is skipped (got " + std::to_string(v.size()) + ")");
                expect(v.size() == 1 && !v[0].episodeKey.empty(), "scheduled row carries an episode key");
            }
            {  // distinct episode-nums -> both recorded
                std::vector<Programme> ps = {ep(L"CNN.us", L"Doctor Who", 2000, 3000, L"1.1.0/1", L""),
                                             ep(L"CNN.us", L"Doctor Who", 90000, 91000, L"1.2.0/1", L"")};
                auto v = expandRules({rule(5, L"cnn.us", L"Doctor Who", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 2, "distinct episodes are both scheduled");
            }
            {  // no episode-num -> sub-title is the identity
                std::vector<Programme> ps = {ep(L"CNN.us", L"Nova", 2000, 3000, L"", L"The Deep"),
                                             ep(L"CNN.us", L"Nova", 90000, 91000, L"", L"The Deep")};
                auto v = expandRules({rule(5, L"cnn.us", L"Nova", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 1, "sub-title dedups a repeat when episode-num is absent");
            }
            {  // neither field -> no episode identity -> slot dedup only (both distinct airings kept)
                std::vector<Programme> ps = {ep(L"CNN.us", L"Live", 2000, 3000, L"", L""),
                                             ep(L"CNN.us", L"Live", 90000, 91000, L"", L"")};
                auto v = expandRules({rule(5, L"cnn.us", L"Live", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 2, "no episode identity -> distinct airings both scheduled");
            }
            {  // persisted across runs: feed a produced row back as `existing` -> a later airing skips
                std::vector<Programme> first = {ep(L"CNN.us", L"Doctor Who", 2000, 3000, L"1.1.0/1", L"")};
                auto made = expandRules({rule(5, L"cnn.us", L"Doctor Who", RuleMatch::Exact)}, first, {}, 1000, 100000);
                std::vector<Programme> later = {ep(L"CNN.us", L"Doctor Who", 90000, 91000, L"1.1.0/1", L"")};
                auto v = expandRules({rule(5, L"cnn.us", L"Doctor Who", RuleMatch::Exact)}, later, made, 1000, 100000);
                expect(made.size() == 1 && v.empty(),
                       "a later airing of an already-scheduled episode is not re-created");
            }
            {  // a key stored by an OLDER fold still dedups: before final sigma folded, the sub-title
               // "Ο κόσμος" was keyed "οκόσμος"; today it is "οκόσμοσ" — the stored one is re-folded
                std::vector<Programme> first = {ep(L"ERT.gr", L"Ειδήσεις", 2000, 3000, L"", L"Ο κόσμος")};
                auto made = expandRules({rule(5, L"ert.gr", L"Ειδήσεις", RuleMatch::Exact)}, first, {}, 1000, 100000);
                expect(made.size() == 1 && made[0].episodeKey == L"n:|s:οκόσμοσ",
                       "episode key folds final sigma (got " +
                           (made.empty() ? std::string("none") : utf8FromWide(made[0].episodeKey)) + ")");
                if (!made.empty()) made[0].episodeKey = L"n:|s:οκόσμος";  // as the older build stored it
                std::vector<Programme> later = {ep(L"ERT.gr", L"Ειδήσεις", 90000, 91000, L"", L"Ο κόσμος")};
                auto v = expandRules({rule(5, L"ert.gr", L"Ειδήσεις", RuleMatch::Exact)}, later, made, 1000, 100000);
                expect(made.size() == 1 && v.empty(),
                       "a row keyed by the older fold (ς kept) still claims its episode — no repeat recording");
            }
            {  // the stored key is re-folded, so the fold must be idempotent: kra (ĸ, no capital) once
               // paired with Ĺ, and a re-folded "ĺ" never matched the fresh "Ĺ" — every repeat recorded
                std::vector<Programme> first = {ep(L"KNR.gl", L"Qanorooq", 2000, 3000, L"", L"Qaĸa")};
                auto made = expandRules({rule(5, L"knr.gl", L"Qanorooq", RuleMatch::Exact)}, first, {}, 1000, 100000);
                std::vector<Programme> later = {ep(L"KNR.gl", L"Qanorooq", 90000, 91000, L"", L"Qaĸa")};
                auto v = expandRules({rule(5, L"knr.gl", L"Qanorooq", RuleMatch::Exact)}, later, made, 1000, 100000);
                expect(made.size() == 1 && v.empty(), "an episode key with ĸ (kra) still dedups its repeat");
            }
            {  // title-scoped: a Contains rule over two series does NOT cross-dedup on a shared num
                std::vector<Programme> ps = {ep(L"CNN.us", L"Star Trek: TNG", 2000, 3000, L"1.1.0/1", L""),
                                             ep(L"CNN.us", L"Star Trek: Voyager", 90000, 91000, L"1.1.0/1", L"")};
                auto v = expandRules({rule(7, L"cnn.us", L"Star Trek", RuleMatch::Contains)}, ps, {}, 1000, 100000);
                expect(v.size() == 2, "same episode-num on two different shows is not cross-deduped");
            }
            {  // a partial/blank xmltv_ns episode-num ("0 . . ") must NOT collapse distinct episodes:
               // the sub-title still separates them (regression guard for the combined num|sub-title key)
                std::vector<Programme> ps = {ep(L"CNN.us", L"Nova", 2000, 3000, L"0 . . ", L"The Deep"),
                                             ep(L"CNN.us", L"Nova", 90000, 91000, L"0 . . ", L"The Sky")};
                auto v = expandRules({rule(5, L"cnn.us", L"Nova", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 2, "blank-component episode-num defers to sub-title (distinct episodes kept)");
            }
            {  // whitespace-only episode-num likewise must not collapse -> the sub-title separates them
                std::vector<Programme> ps = {ep(L"CNN.us", L"Frontline", 2000, 3000, L"   ", L"Part 1"),
                                             ep(L"CNN.us", L"Frontline", 90000, 91000, L"   ", L"Part 2")};
                auto v = expandRules({rule(5, L"cnn.us", L"Frontline", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 2, "whitespace-only episode-num defers to sub-title");
            }
            {  // same partial num AND same sub-title == a real repeat -> still deduped to one
                std::vector<Programme> ps = {ep(L"CNN.us", L"Nova", 2000, 3000, L"0 . . ", L"The Deep"),
                                             ep(L"CNN.us", L"Nova", 90000, 91000, L"0 . . ", L"The Deep")};
                auto v = expandRules({rule(5, L"cnn.us", L"Nova", RuleMatch::Exact)}, ps, {}, 1000, 100000);
                expect(v.size() == 1, "same partial num + same sub-title still dedups a repeat");
            }
        }
        {  // degenerate inputs
            expect(expandRules({}, progs, {}, 1000, 100000).empty(), "no rules -> nothing");
            expect(expandRules({rule(1, L"cnn.us", L"News", RuleMatch::Exact)}, {}, {}, 1000, 100000).empty(),
                   "no programmes -> nothing");
            expect(expandRules({rule(1, L"cnn.us", L"News", RuleMatch::Exact)}, progs, {}, 100000, 1000).empty(),
                   "horizon before now -> nothing");
        }
    }

    out("\n== By country (tvg-id suffix) ==\n");
    {
        const std::string ccSample = "#EXTM3U\n"
                                     "#EXTINF:-1 tvg-id=\"CNN.us\",CNN\nhttp://s/cnn\n"
                                     "#EXTINF:-1 tvg-id=\"Fox.us\",Fox\nhttp://s/fox\n"
                                     "#EXTINF:-1 tvg-id=\"BBC.uk\",BBC\nhttp://s/bbc\n"
                                     "#EXTINF:-1 tvg-id=\"NoCountry.longid\",NoCC\nhttp://s/nocc\n";
        const M3uDocument ccDoc = parseM3u(ccSample);
        const long long pid2 = db.addPlaylist(L"CC", L"http://cc", true, 3000);
        db.bulkInsertChannels(pid2, ccDoc.channels, 3000);
        auto countries = db.listCountries();
        expect(hasGroup(countries, L"us") && hasGroup(countries, L"uk"),
               "listCountries derives us + uk from tvg-id");
        expect(!hasGroup(countries, L"longid"), "listCountries ignores non-2-letter suffixes");
        expect(db.channelsByCountry(L"us").size() == 2, "channelsByCountry('us') -> 2 (CNN, Fox)");
        expect(db.channelsByCountry(L"uk").size() == 1, "channelsByCountry('uk') -> 1 (BBC)");
        expect(db.channelsByCountry(L"de").empty(), "channelsByCountry('de') -> 0");

        // --- Xtream fallback: country from the group-title prefix when the tvg-id has none ---
        const std::string xSample =
            "#EXTM3U\n"
            "#EXTINF:-1 group-title=\"US| NEWS\",XNews\nhttp://x/us1\n"
            "#EXTINF:-1 group-title=\"US | ENTERTAINMENT\",XEnt\nhttp://x/us2\n"
            "#EXTINF:-1 group-title=\"[UK] SPORTS\",XSport\nhttp://x/uk1\n"
            "#EXTINF:-1 group-title=\"FR - CINEMA\",XCine\nhttp://x/fr1\n"
            "#EXTINF:-1 group-title=\"es:CINE\",XEs\nhttp://x/es1\n"
            "#EXTINF:-1 group-title=\"|IT| CALCIO\",XIt\nhttp://x/it1\n"
            "#EXTINF:-1 group-title=\"HD| MOVIES\",XHd\nhttp://x/hd1\n"
            "#EXTINF:-1 group-title=\"TV | SHOWS\",XTv\nhttp://x/tv1\n"
            "#EXTINF:-1 group-title=\"4K| SPORT\",X4k\nhttp://x/4k1\n"
            "#EXTINF:-1 group-title=\"USA| NEWS\",XUsa\nhttp://x/usa1\n"
            "#EXTINF:-1 group-title=\"DOCUMENTARIES\",XDoc\nhttp://x/doc1\n"
            "#EXTINF:-1 group-title=\"(PL) NEWS\",XPl\nhttp://x/pl1\n"
            "#EXTINF:-1 group-title=\"SD| CINE\",XSd\nhttp://x/sd1\n"
            "#EXTINF:-1 group-title=\"EN| SERIES\",XEn\nhttp://x/en1\n"
            "#EXTINF:-1 group-title=\"XX| ADULT\",XXx\nhttp://x/xx1\n"
            "#EXTINF:-1 group-title=\"EX-YU| SPORT\",XExyu\nhttp://x/ex1\n"
            "#EXTINF:-1 group-title=\"ON - DEMAND\",XOn\nhttp://x/on1\n"
            "#EXTINF:-1 group-title=\"DE\",XBare\nhttp://x/de1\n"
            "#EXTINF:-1 tvg-id=\"12345\" group-title=\"PT| CANAIS\",XOpq\nhttp://x/pt1\n"
            "#EXTINF:-1 tvg-id=\"BBC.uk\" group-title=\"US| MIX\",XPrec\nhttp://x/prec1\n";
        const long long pid3 = db.addPlaylist(L"Xtream", L"http://xt", true, 4000);
        db.bulkInsertChannels(pid3, parseM3u(xSample).channels, 4000);
        countries = db.listCountries();
        expect(hasGroup(countries, L"fr") && hasGroup(countries, L"es") && hasGroup(countries, L"it"),
               "listCountries derives fr/es/it from Xtream group-title prefixes");
        expect(!hasGroup(countries, L"hd") && !hasGroup(countries, L"tv"),
               "deny-listed tech prefixes (HD/TV) are not countries");
        expect(!hasGroup(countries, L"do") && hasGroup(countries, L"us"),
               "no delimiter -> no country (DOCUMENTARIES); us still present");
        expect(db.channelsByCountry(L"us").size() == 4,
               "channelsByCountry('us') -> CNN+Fox + 2 Xtream ('USA|' rejected; tvg-id wins over 'US| MIX')");
        expect(db.channelsByCountry(L"uk").size() == 3,
               "channelsByCountry('uk') -> BBC + [UK] SPORTS + BBC.uk-in-US-group (tvg-id authoritative)");
        expect(db.channelsByCountry(L"fr").size() == 1 && db.channelsByCountry(L"es").size() == 1,
               "group-title-only channels are filterable by country");
        expect(db.channelsByCountry(L"US").size() == 4, "country query is case-insensitive");
        expect(hasGroup(countries, L"pl"), "parenthesised prefix '(PL)' derives pl");
        expect(!hasGroup(countries, L"sd") && !hasGroup(countries, L"en") &&
                   !hasGroup(countries, L"xx") && !hasGroup(countries, L"ex") &&
                   !hasGroup(countries, L"on"),
               "deny-listed SD/EN/XX/EX/ON prefixes are not countries");
        expect(!hasGroup(countries, L"de") && db.channelsByCountry(L"de").empty(),
               "a bare 2-letter group name ('DE') claims no country");
        expect(db.channelsByCountry(L"pt").size() == 1,
               "opaque numeric tvg-id + country group (the canonical Xtream shape) -> pt");
        db.deletePlaylist(pid3);  // restore the shared fixture state for the sections below
        expect(db.channelsByCountry(L"fr").empty(), "Xtream playlist removed (cascade) -> fr gone");
    }

    out("\n== Dock layout ==\n");
    {
        DockLayout def = DockLayout::makeDefault();
        const std::wstring s = def.serialize();
        expect(s == L"|0.220(N,-0.600(V,G))", "default layout serializes canonically");
        expect(DockLayout::parse(s).serialize() == s, "serialize -> parse round-trips");
        expect(DockLayout::parse(L"garbage(((").serialize() == s, "malformed layout -> default");
        expect(DockLayout::parse(L"|0.5(N,G)").serialize() == s, "layout missing a panel -> default");

        const RECT content{0, 0, 1000, 800};
        RECT r[kPanelCount];
        std::vector<DockLayout::Gutter> g;
        def.computeRects(content, 5, 60, r, g);
        expect(r[(int)Panel::Nav].left == 0 && r[(int)Panel::Nav].right < r[(int)Panel::Video].left,
               "default: nav is the left column");
        expect(r[(int)Panel::Video].left == r[(int)Panel::Grid].left &&
                   r[(int)Panel::Video].bottom <= r[(int)Panel::Grid].top,
               "default: video sits above grid in the right column");
        expect(g.size() == 2, "default has two draggable gutters");

        DockLayout d2 = DockLayout::makeDefault();
        d2.dock(Panel::Grid, DockSide::Left, Panel::Nav);
        RECT r2[kPanelCount];
        std::vector<DockLayout::Gutter> g2;
        d2.computeRects(content, 5, 60, r2, g2);
        expect(r2[(int)Panel::Grid].left == 0 &&
                   r2[(int)Panel::Grid].right <= r2[(int)Panel::Nav].left,
               "after dock Grid->left-of-Nav, grid is leftmost");
        bool allPresent = true;
        for (int k = 0; k < kPanelCount; ++k)
            allPresent &= (r2[k].right > r2[k].left && r2[k].bottom > r2[k].top);
        expect(allPresent, "re-dock keeps all three panels laid out");
    }

    out("\n== Video grid (multi-pane) ==\n");
    {
        VideoGridOpts opts;  // gaps/insets 0 so the tiling arithmetic is exact to assert
        // Single: one pane fills the region.
        auto s1 = computeVideoPanes(ViewMode::Single, 1, 10, 20, 100, 80, opts);
        expect(s1.size() == 1 && s1[0].x == 10 && s1[0].y == 20 && s1[0].w == 100 && s1[0].h == 80,
               "Single: one pane fills the region");
        // Split 2 -> side-by-side halves tiling the width exactly.
        auto s2 = computeVideoPanes(ViewMode::Split, 2, 0, 0, 100, 80, opts);
        expect(s2.size() == 2 && s2[0].x == 0 && s2[0].w == 50 && s2[1].x == 50 && s2[1].w == 50 &&
                   s2[0].h == 80 && s2[1].h == 80,
               "Split 2 -> side-by-side halves");
        // Split 4 -> 2x2 quadrants; the far row/column lands exactly on the content edge.
        auto s4 = computeVideoPanes(ViewMode::Split, 4, 0, 0, 100, 100, opts);
        const bool quad = s4.size() == 4 && s4[0].x == 0 && s4[0].y == 0 && s4[0].w == 50 &&
                          s4[0].h == 50 && s4[3].x == 50 && s4[3].y == 50 &&
                          s4[3].x + s4[3].w == 100 && s4[3].y + s4[3].h == 100;
        expect(quad, "Split 4 -> 2x2 quadrants tiling exactly");
        // Split honours the inter-pane gap while still bounding the far edge.
        VideoGridOpts g{};
        g.gap = 10;
        auto sg = computeVideoPanes(ViewMode::Split, 2, 0, 0, 100, 50, g);
        expect(sg[0].w == 45 && sg[1].x == 55 && sg[1].x + sg[1].w == 100,
               "Split honours the inter-pane gap");
        // Pip: pane 0 fills; pane 1 is the bottom-right inset inside the region.
        VideoGridOpts p{};
        p.pipW = 30;
        p.pipH = 20;
        p.pipMargin = 5;
        auto sp = computeVideoPanes(ViewMode::Pip, 2, 0, 0, 200, 100, p);
        expect(sp.size() == 2 && sp[0].w == 200 && sp[0].h == 100, "Pip: pane 0 fills the region");
        expect(sp[1].w == 30 && sp[1].h == 20 && sp[1].x == 165 && sp[1].y == 75,
               "Pip: inset sits in the bottom-right corner");
    }

    out("\n== Dead-link check (beta) ==\n");
    {
        // The ONLY thing that matters here: a network failure must never look like a dead channel.
        expect(classifyProbe(ProbeTransport::NoConnect, 0) == ProbeOutcome::Inconclusive,
               "no connection is INCONCLUSIVE, never dead (offline laptop != dead library)");
        expect(classifyProbe(ProbeTransport::Timeout, 0) == ProbeOutcome::Inconclusive,
               "a timeout is inconclusive");
        expect(classifyProbe(ProbeTransport::Ok, 200) == ProbeOutcome::Alive, "200 -> alive");
        expect(classifyProbe(ProbeTransport::Ok, 206) == ProbeOutcome::Alive, "206 partial -> alive");
        expect(classifyProbe(ProbeTransport::Ok, 302) == ProbeOutcome::Alive,
               "a redirect is alive (CDN edge hand-off)");
        expect(classifyProbe(ProbeTransport::Ok, 404) == ProbeOutcome::Dead, "404 -> dead");
        expect(classifyProbe(ProbeTransport::Ok, 410) == ProbeOutcome::Dead, "410 gone -> dead");
        expect(classifyProbe(ProbeTransport::Ok, 403) == ProbeOutcome::Dead,
               "403 forbidden -> dead (geo-blocked is unusable from here)");
        expect(classifyProbe(ProbeTransport::Ok, 500) == ProbeOutcome::Inconclusive,
               "5xx is INCONCLUSIVE — an overloaded provider recovers");
        expect(classifyProbe(ProbeTransport::Ok, 599) == ProbeOutcome::Inconclusive,
               "an unrecognised status is inconclusive");

        // The whole-sweep guard: the thing standing between a dropped wifi link and a wiped library.
        expect(!sweepIsTrustworthy(0, 0, 50),
               "a sweep where NOTHING responded is discarded (the network was down)");
        expect(!sweepIsTrustworthy(1, 1, 50), "a sweep that barely responded is discarded");
        expect(sweepIsTrustworthy(40, 10, 50), "a sweep with a healthy response share is trusted");
        expect(!sweepIsTrustworthy(2, 0, 0), "too few probes to conclude anything");
        expect(sweepIsTrustworthy(5, 0, 0), "a small but fully-responding sweep is trusted");

        // TTL / resume.
        expect(needsProbe(0, 1000), "never-checked always needs a probe");
        expect(!needsProbe(1000, 1000 + kDeadLinkTtlSeconds - 1), "inside the TTL, skip");
        expect(needsProbe(1000, 1000 + kDeadLinkTtlSeconds), "past the TTL, re-probe");
        expect(needsProbe(5000, 1000), "a timestamp from the future is re-probed, not trusted");
    }
    out("\n== Glass mask (meter overlay) ==\n");
    {
        std::vector<uint8_t> add, mul;
        // Off must be a TRUE no-op — the renderer skips the pass entirely on these values.
        buildGlassMask(40, 20, GlassParams{0.0f}, add, mul);
        expect(add.size() == 800 && mul.size() == 800, "glass mask sized w*h");
        bool neutral = true;
        for (size_t i = 0; i < add.size(); ++i) neutral = neutral && add[i] == 0 && mul[i] == 255;
        expect(neutral, "strength 0 -> add=0 / mul=255 everywhere (no-op)");
        expect(glassIsNoop(GlassParams{0.0f}) && !glassIsNoop(GlassParams{0.5f}),
               "glassIsNoop tracks strength");

        buildGlassMask(40, 20, GlassParams{1.0f}, add, mul);
        // The framed-pane model: band 0 is the theme's border (untouched), band 1 is an opaque
        // bezel (lit top/left, dark bottom/right, one corner pip), band 2 is the dial with only
        // the bezel's cast shadow on it — and NO additive term anywhere.
        //
        // This REPLACES `expect(add[0] > 0, "top-left lip is lit")`: the outermost pixel is the
        // theme's FrameRect and the glass no longer touches it. That is the point — `add` is
        // achromatic, so brightening it would wash a brass or blue themed border toward neutral
        // and the meter would read as "the border got fatter and hotter".
        expect(add[0] == 0 && mul[0] == 255,
               "band 0 — the theme's own border pixel — is left bit-identical");
        bool band0Clean = true;
        for (int yy = 0; yy < 20; ++yy)
            for (int xx = 0; xx < 40; ++xx) {
                const int ring = std::min(std::min(yy, 19 - yy), std::min(xx, 39 - xx));
                if (ring != 0) continue;
                const size_t i = static_cast<size_t>(yy) * 40 + xx;
                band0Clean = band0Clean && add[i] == 0 && mul[i] == 255;
            }
        expect(band0Clean, "the whole outer ring is the theme's, all the way round");
        // ...and this REPLACES the old bottom-right lip check — the shading moved one ring inward.
        expect(mul[static_cast<size_t>(18) * 40 + 38] <= 30 &&
                   add[static_cast<size_t>(18) * 40 + 38] < 10,
               "bottom-right of the bezel is opaque and dark");
        const size_t mid = static_cast<size_t>(10) * 40 + 20;
        expect(add[mid] == 0 && mul[mid] == 255,
               "the centre of the pane is untouched (you read the dial through it)");
        // Crispness, stated as the property that actually matters: a clear central band survives.
        // (Counting "touched pixels" is the wrong test — on a 30px-tall meter a rim taken from both
        // edges legitimately covers much of the height; what must NOT happen is the two sides
        // meeting in the middle.)
        bool centreClear = true;
        for (int yy = 8; yy <= 11; ++yy)
            for (int xx = 8; xx <= 31; ++xx) {
                const size_t i = static_cast<size_t>(yy) * 40 + xx;
                centreClear = centreClear && add[i] == 0 && mul[i] == 255;
            }
        expect(centreClear, "a clear central band survives — the rim never meets in the middle");

        // The invariant that forecloses the "bright smear" failure mode for good.
        bool noAddOnDial = true;
        for (int yy = 0; yy < 20; ++yy)
            for (int xx = 0; xx < 40; ++xx) {
                const int ring = std::min(std::min(yy, 19 - yy), std::min(xx, 39 - xx));
                if (ring < 2) continue;                       // band 0 + band 1
                noAddOnDial = noAddOnDial && add[static_cast<size_t>(yy) * 40 + xx] == 0;
            }
        expect(noAddOnDial, "nothing brightens the dial — every additive term lives in the bezel");

        // The bezel is an OPAQUE, CLOSED ring exactly one band wide.
        bool ringClosed = true;
        for (int yy = 0; yy < 20; ++yy)
            for (int xx = 0; xx < 40; ++xx) {
                const int ring = std::min(std::min(yy, 19 - yy), std::min(xx, 39 - xx));
                if (ring != 1) continue;
                ringClosed = ringClosed && mul[static_cast<size_t>(yy) * 40 + xx] <= 30;
            }
        expect(ringClosed, "the bezel occludes — a frame in front, not a wash — on all four sides");

        // A thin BRIGHT top edge over a DARK bottom edge, one pixel each.
        expect(add[1 * 40 + 20] > 90 && add[18 * 40 + 20] < 10, "bright top lip, dark bottom lip");
        expect(add[10 * 40 + 1] > 40 && add[10 * 40 + 1] < add[1 * 40 + 20],
               "the left lip is lit but subordinate to the top — one light, from above-left");
        // One tight corner pip, and exactly ONE lit corner.
        expect(add[1 * 40 + 1] > add[1 * 40 + 20] + 10, "a pip where the two chamfers meet");
        expect(add[1 * 40 + 38] < 10 && add[18 * 40 + 1] < 10,
               "the other three corners are 1px mitres — the light has one direction");
        // The cast shadow, and only on the dial.
        expect(mul[2 * 40 + 20] < 200 && mul[2 * 40 + 20] > mul[1 * 40 + 20],
               "the bezel casts a shadow onto the dial, lighter than the bezel itself");
        expect(mul[2 * 40 + 20] < mul[17 * 40 + 20], "the shadow is deepest under the top rail");
        // No pixel is blown to white (the previous model's top-left computed 1.06 and clipped).
        uint8_t hiAdd = 0;
        for (uint8_t v : add) hiAdd = v > hiAdd ? v : hiAdd;
        expect(hiAdd < 200, "nothing clips to pure white — the corner blow-out is gone");

        // The frame is a machined part of ONE thickness, not a fraction of each axis. This is the
        // assertion that would have caught the aspect bug in the previous mask.
        buildGlassMask(200, 20, GlassParams{1.0f, 2}, add, mul);
        expect(mul[1 * 200 + 100] <= 30 && mul[2 * 200 + 100] > 150,
               "wide panel: a 1px bezel band on the SHORT axis");
        expect(mul[10 * 200 + 1] <= 30 && mul[10 * 200 + 2] > 150,
               "wide panel: the SAME 1px band on the LONG axis");
        buildGlassMask(20, 200, GlassParams{1.0f, 2}, add, mul);
        expect(mul[1 * 20 + 10] <= 30 && mul[10 * 20 + 1] <= 30,
               "tall panel: identical — no geometry is derived from an axis");

        // chromePx is honoured, so the frame lands on reserved chrome at every DPI.
        expect(glassChromePx(112, 30, 2) == 2 && glassChromePx(224, 60, 4) == 4 &&
                   glassChromePx(150, 86, 2) == 2,
               "the frame is exactly the chrome the renderer reserved — tray AND dialog preview");
        expect(glassChromePx(40, 20, 0) == 2 && glassChromePx(8, 8, 0) == 2,
               "with nothing reserved, the fallback still leaves room for a border + a bezel");
        expect(glassChromePx(3, 3, 2) == 0 && glassChromePx(4, 4, 2) == 1,
               "a pane too small for a frame drops the frame rather than eating itself");
        buildGlassMask(3, 3, GlassParams{1.0f, 2}, add, mul);
        bool tinyNeutral = true;
        for (size_t i = 0; i < add.size(); ++i)
            tinyNeutral = tinyNeutral && add[i] == 0 && mul[i] == 255;
        expect(add.size() == 9 && tinyNeutral, "3x3 -> no frame, no crash, no dial eaten");

        // The settings preview must show what the tray will ship.
        std::vector<uint8_t> addP, mulP;
        buildGlassMask(112, 30, GlassParams{1.0f, 2}, add, mul);
        buildGlassMask(150, 86, GlassParams{1.0f, 2}, addP, mulP);
        bool previewMatches = true;
        for (int yy = 0; yy < 6; ++yy)
            previewMatches =
                previewMatches &&
                add[static_cast<size_t>(yy) * 112 + 56] == addP[static_cast<size_t>(yy) * 150 + 75] &&
                mul[static_cast<size_t>(yy) * 112 + 56] == mulP[static_cast<size_t>(yy) * 150 + 75];
        expect(previewMatches,
               "the dp(86) Settings preview gets the same edge as the dp(30) tray meter");

        // The ring rides the one global knob, and 0 is still bit-exact off.
        buildGlassMask(112, 30, GlassParams{0.5f, 2}, add, mul);
        expect(add[1 * 112 + 56] > 0 && add[1 * 112 + 56] < 90 && mul[0] == 255,
               "half strength = a half-drawn frame, and band 0 is STILL the theme's");

        buildGlassMask(0, 0, GlassParams{1.0f}, add, mul);
        expect(add.empty() && mul.empty(), "degenerate size -> empty tables");
        buildGlassMask(8, 8, GlassParams{5.0f}, add, mul);
        expect(add.size() == 64 && mul.size() == 64, "out-of-range strength clamped, not fatal");
    }

    out("\n== VU lamp (dial illumination) ==\n");
    {
        auto luma = [](const VuLampRgb& c) { return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b; };
        // Exactly what drawVu does: clamp the ENDPOINT, then lerp toward the clamped value.
        auto faceAt = [&](const VuDial& d, int m) {
            const float t = m / 255.0f;
            auto ch = [&](float lo, float hi) { return lo + (std::min(255.0f, hi) - lo) * t; };
            return VuLampRgb{ch(d.faceDim.r, d.faceHot.r), ch(d.faceDim.g, d.faceHot.g),
                             ch(d.faceDim.b, d.faceHot.b)};
        };
        std::vector<uint8_t> m;

        // ---- the field is geometry: where the bulb is, and that it is a bulb ----
        buildVuLampMask(108, 26, m);
        expect(m.size() == 108u * 26u, "lamp mask sized w*h");
        buildVuLampMask(0, 26, m);
        expect(m.empty(), "a degenerate size yields an empty mask, not a crash");

        buildVuLampMask(108, 26, m);
        auto at = [&](int x, int y) { return static_cast<int>(m[static_cast<size_t>(y) * 108 + x]); };
        expect(at(45, 25) > at(45, 0),
               "the dial is lit from BELOW — the old face was brighter on top, which is a lamp "
               "ABOVE the dial and the single biggest reason it read as flat paper");
        int hottest = 0, hx = 0, hy = 0;
        for (int y = 0; y < 26; ++y)
            for (int x = 0; x < 108; ++x)
                if (at(x, y) > hottest) { hottest = at(x, y); hx = x; hy = y; }
        expect(hy == 25, "the brightest row is the bottom one — the bulb is behind the bottom rim");
        expect(hx > 35 && hx < 55, "...and left of centre, so the pool has a findable source");
        expect(at(2, 25) - at(105, 25) > 20,
               "the bottom edge varies ACROSS the dial — the term a vertical gradient cannot have, "
               "and the one that makes this read as a lamp rather than as a ramp");
        bool mono = true;
        for (int y = 0; y < 25; ++y) mono = mono && at(hx, y) <= at(hx, y + 1);
        expect(mono, "no ring or band: the lamp column rises monotonically to the bulb");
        // Same shape at every tray width AND in the settings preview — which is what lets the
        // preview be trusted for the LIGHTING (it still lies about pen widths, which have floors).
        std::vector<uint8_t> mn, mp;
        buildVuLampMask(54, 26, mn);
        buildVuLampMask(146, 82, mp);
        expect(std::abs(at(107, 0) - static_cast<int>(mn[53])) < 24 &&
                   std::abs(at(107, 0) - static_cast<int>(mp[145])) < 24,
               "the falloff is the same shape on 54px, 108px and the 146px settings preview");

        // ---- the guard on the lamp colour ----
        expect(vuLampIsUnset(22, 22, 24) && vuLampIsUnset(9, 11, 18) && vuLampIsUnset(26, 21, 16),
               "every dark skin's window background is rejected as a lamp");
        expect(vuLampIsUnset(0, 0, 0),
               "black means 'stock bulb' — the only way back once a colour picker has written a "
               "real RGB over the CLR_INVALID sentinel");
        expect(!vuLampIsUnset(60, 150, 255) && !vuLampIsUnset(255, 255, 255),
               "a real lamp colour is accepted");

        // ---- pigment x light ----
        const VuDial warm = vuDialColours(vuStockLamp());
        const VuDial blue = vuDialColours(vuLampFrom(60, 150, 255));
        const VuDial fallback = vuDialColours(vuLampFrom(22, 22, 24));
        expect(luma(faceAt(warm, 252)) > 228.0f && luma(faceAt(warm, 252)) < 234.0f,
               "the stock dial's hotspot still lands on the old flat face's brightest (229.8) — "
               "this reads as 'lit', not as 'the meters got turned down'");
        expect(luma(warm.faceHot) - luma(warm.faceDim) > 45.0f,
               "...over about twice the old face's 25 luma of modelling");
        expect(warm.faceDim.r > warm.faceDim.g && warm.faceDim.g > warm.faceDim.b,
               "the stock dial is still cream: R > G > B all the way down to the far rim");
        expect(luma(fallback.faceHot) == luma(warm.faceHot),
               "a background colour picked by mistake falls back to the stock bulb");
        expect(blue.faceHot.b > blue.faceHot.g && blue.faceHot.g > blue.faceHot.r,
               "a blue lamp makes a BLUE dial, not a blue tint smeared over cream");
        expect(blue.ink.b < 64.0f && luma(blue.ink) < luma(faceAt(blue, 77)) * 0.35f,
               "...with dark markings on it, as on the reference meter");
        // The property that makes the blue option legible with no second knob: ink and ground are
        // the same pigment under the same lamp, so their ratio is fixed by kInkFrac alone. It also
        // survives the glass overlay, which is a pure multiply on the dial.
        auto ratio = [&](const VuDial& d) { return luma(faceAt(d, 77)) / luma(d.ink); };
        expect(std::abs(ratio(warm) - ratio(blue)) < 0.1f &&
                   std::abs(ratio(warm) - ratio(vuDialColours(vuLampFrom(255, 255, 255)))) < 0.1f,
               "tick contrast is a ratio invariant — identical under warm, blue and white lamps");
        expect(ratio(warm) > 3.8f, "...and at least as punchy as the old hard-coded brown's 3.83:1");
        expect(std::abs(luma(vuDialColours(vuLampFrom(20, 50, 85)).faceHot) -
                        luma(vuDialColours(vuLampFrom(60, 150, 255)).faceHot)) < 3.0f,
               "a lamp's brightness is the model's business — only its hue comes from the swatch");

        // ---- the band the user actually READS ----
        // The hotspot assertion above is necessary but SELF-FLATTERING: mask 252 occurs only in the
        // bottom rows near x=0.42w — simultaneously the row furthest from every marking and the one
        // the glass bezel's shadow attacks. Pinning only that would let the dial go dull everywhere
        // that matters while the test stayed green. The arc and all seven ticks live between 0.14h
        // and 0.333h from the top, so this pins THAT band: the old flat gradient carried 224 there,
        // this model 188. That 16% is the price of the modelling, paid deliberately and in the open
        // — and it is the number to re-measure if kFaceLo is ever turned.
        buildVuLampMask(108, 26, m);
        double bandSum = 0.0;
        int bandN = 0;
        for (int y = static_cast<int>(0.14f * 26); y <= static_cast<int>(0.333f * 26); ++y)
            for (int x = 0; x < 108; ++x) {
                bandSum += luma(faceAt(warm, at(x, y)));
                ++bandN;
            }
        const float bandLuma = static_cast<float>(bandSum / bandN);
        expect(bandLuma > 180.0f && bandLuma < 196.0f,
               "the scale band — where the ticks actually are — sits near luma 188; the modelling "
               "is paid for HERE, not at the hotspot the assertions above pin");
    }

    out("\n== Skin model ==\n");
    {
        // Stage C: each built-in skin is made of its own material; an unknown id falls back to Dark's.
        expect(skinById("dark").material == SkinMaterial::Anodised && skinById("light").material == SkinMaterial::Satin &&
                   skinById("cyberpunk").material == SkinMaterial::NeonGlass &&
                   skinById("steampunk").material == SkinMaterial::Brass &&
                   skinById("no-such-skin").material == SkinMaterial::Anodised && Skin{}.material == SkinMaterial::Flat,
               "skins' materials: Dark anodised, Light satin, Cyberpunk neon glass, Steampunk brass; a bare Skin flat");
        // Color codec: RRGGBB round-trip, inherit sentinel, alpha, bad-input fallback.
        expect(skinColorToString(SkinColor{200, 30, 20}) == "C81E14", "color -> RRGGBB hex");
        expect(skinColorFromString("C81E14", {}) == SkinColor{200, 30, 20}, "RRGGBB -> color round-trip");
        SkinColor inh{};
        inh.inherit = true;
        expect(skinColorToString(inh) == "inherit", "inherit color -> 'inherit'");
        expect(skinColorFromString("inherit", {}).inherit, "'inherit' -> inherit color");
        expect(skinColorFromString("nothex", SkinColor{1, 2, 3}) == SkinColor{1, 2, 3},
               "bad hex -> fallback");
        const SkinColor alpha{10, 20, 30, 128};
        expect(skinColorFromString(skinColorToString(alpha), {}) == alpha, "RRGGBBAA alpha round-trips");

        // Palette codec: full round-trip (first/mid/last roles), exact-arity + per-field fallback.
        const Skin& dark = skinById("dark");
        const SkinPalette& lp = skinById("light").palette;
        const std::string ps = skinPaletteToString(dark.palette);
        const SkinPalette rt = skinPaletteFromString(ps, lp);
        expect(rt.windowBg == dark.palette.windowBg && rt.accent == dark.palette.accent &&
                   rt.dangerHover == dark.palette.dangerHover,
               "palette round-trip preserves windowBg/accent/dangerHover (order intact)");
        expect(skinPaletteFromString("a,b,c", lp).accent == lp.accent,
               "wrong token count -> whole fallback");
        const SkinPalette pf = skinPaletteFromString("ZZZZZZ" + ps.substr(6), lp);
        expect(pf.windowBg == lp.windowBg && pf.accent == dark.palette.accent,
               "per-field fallback: bad field 0 falls back, good fields still parse");

        // Registry: lookup, unknown-id fallback, count.
        expect(skinById("dark").id == "dark" && skinById("light").id == "light",
               "skinById resolves dark + light");
        expect(skinById("cyberpunk").id == "cyberpunk" &&
                   skinById("cyberpunk").palette.accent == SkinColor{244, 55, 148},
               "cyberpunk skin registered with a neon-magenta accent");
        expect(skinById("steampunk").id == "steampunk" &&
                   skinById("steampunk").palette.accent == SkinColor{201, 148, 66} &&
                   skinById("steampunk").title.family == "Georgia",
               "steampunk skin registered (brass accent + serif title)");
        expect(skinById("bogus").id == "dark", "skinById unknown -> dark fallback");
        expect(builtinSkins().size() >= 4 && std::string(defaultSkinId()) == "dark",
               "four built-in skins; default is dark");
        expect(skinById("dark").glyph.symbol && !skinById("dark").body.symbol,
               "glyph is a symbol font; body is not");
        expect(std::string(skinSettingKey()) == "skin", "shared skin settings key");

        // GPU-effect manifest: per-skin glow + heat-haze strengths -> the HLSL shader.
        expect(SkinGpu{}.stripGlow == 1.0f && SkinGpu{}.edgeGlow == 0.9f && SkinGpu{}.heatHaze == 0.0f,
               "default SkinGpu reproduces the pre-manifest strengths (heat-haze off)");
        expect(skinById("dark").gpu.stripGlow == 1.0f && skinById("dark").gpu.edgeGlow == 0.9f &&
                   skinById("dark").gpu.heatHaze == 0.0f,
               "dark keeps the approved glow, heat-haze off");
        expect(skinById("cyberpunk").gpu.edgeGlow == 1.0f, "cyberpunk pushes the gutter neon to full");
        expect(skinById("steampunk").gpu.stripGlow < skinById("dark").gpu.stripGlow &&
                   skinById("steampunk").gpu.edgeGlow < skinById("dark").gpu.edgeGlow,
               "steampunk softens the glow vs dark (brass embers, not neon)");
        expect(skinById("steampunk").gpu.heatHaze > 0.0f, "steampunk enables the heat-haze shimmer");
        expect(skinById("dark").gpu.heatHaze == 0.0f && skinById("light").gpu.heatHaze == 0.0f &&
                   skinById("cyberpunk").gpu.heatHaze == 0.0f,
               "heat-haze is Steampunk-only (dark/light/cyberpunk = 0)");
        expect(skinById("light").gpu.stripGlow < 0.5f,
               "light dials the glow down (neon reads wrong on a light theme)");
        expect(skinGpuFromString(skinGpuToString(SkinGpu{0.5f, 0.25f, 0.75f}), {}).heatHaze == 0.75f,
               "gpu codec round-trips heatHaze (exact for 0.75)");
        expect(skinGpuFromString("1.0,0.9", SkinGpu{0.7f, 0.7f, 0.1f}).stripGlow == 0.7f,
               "gpu codec wrong arity (2 tokens) -> whole fallback");
        expect(skinGpuFromString("2.0,-1.0,3.0", {}).stripGlow == 1.0f &&
                   skinGpuFromString("2.0,-1.0,3.0", {}).edgeGlow == 0.0f &&
                   skinGpuFromString("2.0,-1.0,3.0", {}).heatHaze == 1.0f,
               "gpu codec clamps all three to 0..1");
        expect(skinGpuFromString("0.5,nan,0.5", SkinGpu{0.3f, 0.4f, 0.2f}).edgeGlow == 0.4f,
               "gpu codec rejects non-finite -> whole fallback");
    }

    out("== schema migration (v2 -> v4) ==\n");
    {
        // Hand-build a pre-EPG (v2) database, then let Database::open() upgrade it —
        // proving an existing 0.1.9 DB gains EPG + scheduler tables without losing data.
        const std::wstring mpath = std::wstring(tmp) + L"rabbitears_migrate.db";
        DeleteFileW(mpath.c_str());
        DeleteFileW((mpath + L"-wal").c_str());
        DeleteFileW((mpath + L"-shm").c_str());
        {
            sqlite3* raw = nullptr;
            sqlite3_open(utf8FromWide(mpath).c_str(), &raw);
            sqlite3_exec(
                raw,
                "CREATE TABLE playlists(id INTEGER PRIMARY KEY, name TEXT NOT NULL, source_url TEXT,"
                " source_path TEXT, is_url INTEGER NOT NULL DEFAULT 1, added_at INTEGER NOT NULL,"
                " last_refreshed_at INTEGER, channel_count INTEGER NOT NULL DEFAULT 0,"
                " enabled INTEGER NOT NULL DEFAULT 1);"
                "CREATE TABLE channels(id INTEGER PRIMARY KEY, playlist_id INTEGER NOT NULL"
                " REFERENCES playlists(id) ON DELETE CASCADE, name TEXT NOT NULL,"
                " stream_url TEXT NOT NULL, logo_url TEXT, group_title TEXT, tvg_id TEXT,"
                " tvg_name TEXT, lcn INTEGER, is_favourite INTEGER NOT NULL DEFAULT 0,"
                " dead_status INTEGER NOT NULL DEFAULT 0, last_checked_at INTEGER NOT NULL DEFAULT 0,"
                " sort_order INTEGER NOT NULL DEFAULT 0, user_agent TEXT, referrer TEXT);"
                "CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT);"
                "INSERT INTO playlists(id,name,added_at,enabled) VALUES(7,'Legacy',1000,1);"
                "INSERT INTO channels(playlist_id,name,stream_url,tvg_id) VALUES(7,'Old','http://o','o.uk');"
                "PRAGMA user_version=2;",
                nullptr, nullptr, nullptr);
            sqlite3_close(raw);
        }
        Database mdb;
        std::wstring merr;
        expect(mdb.open(mpath, &merr),
               "v2 DB opens + migrates" + (merr.empty() ? "" : " (" + utf8FromWide(merr) + ")"));
        expect(mdb.channelsByPlaylist(7).size() == 1, "existing channel survives the v2->v3 upgrade");
        {   // v8 (VOD): the columns must land, and — the part that matters for 442 existing
            // users — a row written long before v8 must come back as an ordinary LIVE channel.
            // If kind ever defaulted to anything else, every channel in the library would
            // become a movie the moment the app was updated.
            const auto legacy = mdb.channelsByPlaylist(7);
            expect(!legacy.empty() && legacy[0].kind == Channel::Kind::Live,
                   "v8: a pre-v8 channel row migrates to kind=Live, not VOD");
            expect(!legacy.empty() && legacy[0].durationSec == 0 && legacy[0].resumeSec == 0 &&
                       !legacy[0].watched && legacy[0].addedAt == 0,
                   "v8: pre-v8 rows carry neutral VOD defaults");
            expect(!legacy.empty() && !legacy[0].isVod(), "v8: isVod() is false for a live row");
            sqlite3* rawv = nullptr;
            long long ver = 0;
            if (sqlite3_open16(mpath.c_str(), &rawv) == SQLITE_OK) {
                sqlite3_stmt* q = nullptr;
                if (sqlite3_prepare_v2(rawv, "PRAGMA user_version", -1, &q, nullptr) == SQLITE_OK &&
                    sqlite3_step(q) == SQLITE_ROW)
                    ver = sqlite3_column_int64(q, 0);
                if (q) sqlite3_finalize(q);
                sqlite3_close(rawv);
            }
            // 11: a v2 DB opened by a current build walks the whole chain. v10 (the programme-
            // search tables) runs only when v9 (the stream_url canonicalisation) landed in the same
            // open, and v11 (the channel index) only when v10 did, so reaching 11 is also the proof
            // that canonicalizeStreamUrls() actually COMMITTED — it is the one migration step that
            // reports failure rather than being probed for structurally.
            expect(ver == 11, "v9..v11: user_version advances to 11 after the v2 DB is migrated");
        }
        {   // --- VOD sync retirement. This DELETES rows, so it is pinned hard: the failure
            // mode is wiping somebody's library, and the live-TV list must be untouchable
            // by a VOD sync no matter what the provider returned.
            ParsedChannel live;  // a live channel in the same playlist, which must survive
            live.name = L"BBC One";
            live.streamUrl = L"http://o/live/1.ts";
            ParsedChannel m1, m2;
            m1.name = L"Film A"; m1.streamUrl = L"http://o/movie/u/p/1.mp4";
            m1.kind = Channel::Kind::Movie; m1.addedAt = 1742736240LL;
            m2.name = L"Film B"; m2.streamUrl = L"http://o/movie/u/p/2.mkv";
            m2.kind = Channel::Kind::Movie;
            expect(mdb.bulkInsertChannels(7, {live, m1, m2}, 4000) == 3,
                   "vod sync: live + 2 movies inserted");
            auto after = mdb.channelsByPlaylist(7);
            int movies = 0, lives = 0;
            long long addedSeen = 0;
            for (const auto& ch : after) {
                if (ch.kind == Channel::Kind::Movie) { ++movies; if (ch.name == L"Film A") addedSeen = ch.addedAt; }
                if (ch.kind == Channel::Kind::Live) ++lives;
            }
            expect(movies == 2, "vod sync: kind=Movie round-trips through the DAO");
            expect(addedSeen == 1742736240LL, "vod sync: added_at round-trips");

            // The provider dropped Film B. Only it should go.
            const int removed = mdb.retireMissingChannels(7, static_cast<int>(Channel::Kind::Movie),
                                                          {m1.streamUrl});
            expect(removed == 1, "vod sync: exactly the vanished movie is retired");
            after = mdb.channelsByPlaylist(7);
            bool haveA = false, haveB = false, haveLive = false, haveLegacy = false;
            for (const auto& ch : after) {
                if (ch.name == L"Film A") haveA = true;
                if (ch.name == L"Film B") haveB = true;
                if (ch.name == L"BBC One") haveLive = true;
                if (ch.name == L"Old") haveLegacy = true;  // the pre-v8 row from above
            }
            expect(haveA && !haveB, "vod sync: the surviving movie stays, the dropped one goes");
            expect(haveLive && haveLegacy,
                   "vod sync: LIVE channels are untouched — a VOD sync can never wipe the TV list");

            // *** The disaster guard. A failed or empty fetch must delete NOTHING; the
            // dead-link checker learned the same lesson (discard a sweep that reached no
            // server) after a bad verdict could make a library vanish. ***
            expect(mdb.retireMissingChannels(7, static_cast<int>(Channel::Kind::Movie), {}) == 0,
                   "vod sync: an EMPTY keep-set retires nothing (a failed fetch cannot wipe a library)");
            // 0 and -1 mean DIFFERENT things, and the difference is the whole safety story: 0 is
            // "the provider dropped nothing", -1 is "the retirement failed and rolled back". A
            // caller that cannot tell them apart reports a clean sync over a library that will
            // never converge — the "looks like it worked" failure Database.h warns about.
            {
                Database closed;  // never opened
                expect(closed.retireMissingChannels(7, static_cast<int>(Channel::Kind::Movie),
                                                    {L"http://o/movie/1.mp4"}) == -1,
                       "vod sync: a FAILED retirement returns -1, not a plausible 0");
            }
            after = mdb.channelsByPlaylist(7);
            int stillMovies = 0;
            for (const auto& ch : after)
                if (ch.kind == Channel::Kind::Movie) ++stillMovies;
            expect(stillMovies == 1, "vod sync: ...and the movie really is still there");
            // Retiring the OTHER kind must not touch movies. Assert the EXACT count, not
            // ">= 0" — sqlite3_changes is never negative, so that form could not fail. This
            // retires the pre-v8 "Old" row (kind=0, not in the keep set), which is correct
            // and is re-checked below.
            expect(mdb.retireMissingChannels(7, static_cast<int>(Channel::Kind::Live),
                                             {L"http://o/live/1.ts"}) == 1,
                   "vod sync: a live retirement removes exactly the one stale live row");
            after = mdb.channelsByPlaylist(7);
            bool movieSurvived = false, keptLive = false, oldGone = true;
            for (const auto& ch : after) {
                if (ch.name == L"Film A") movieSurvived = true;
                if (ch.name == L"BBC One") keptLive = true;
                if (ch.name == L"Old") oldGone = false;
            }
            expect(movieSurvived, "vod sync: a LIVE retirement leaves movies alone (kind scoping works)");
            expect(keptLive && oldGone, "vod sync: ...and retires exactly the live row not kept");

            // *** A partially-staged keep set must delete NOTHING. The keep-URL inserts are
            // now checked per row: a failure aborts and rolls back, because a URL that failed
            // to stage is indistinguishable from one the provider dropped — and silently
            // deleting the difference is how a library gets wiped. ***
            std::vector<std::wstring> dupes{m1.streamUrl, m1.streamUrl, m1.streamUrl};
            expect(mdb.retireMissingChannels(7, static_cast<int>(Channel::Kind::Movie), dupes) == 0,
                   "vod sync: duplicate keep-URLs stage cleanly (INSERT OR IGNORE) and retire nothing");
            // channel_count must not go stale after a retire — a sync runs insert-then-retire.
            long long counted = 0;
            for (const auto& pl : mdb.listPlaylists())
                if (pl.id == 7) counted = pl.channelCount;
            expect(counted == static_cast<long long>(mdb.channelsByPlaylist(7).size()),
                   "vod sync: playlists.channel_count is recomputed after a retirement");

            // *** An M3U refresh must NOT revert a movie to a live channel. ParsedChannel from
            // the M3U parser cannot express `kind`, so treating "the M3U didn't say" as "it is
            // Live" would zero added_at, hide every film, and leave retireMissingChannels with
            // no kind=1 rows to act on — a permanent no-op, library grows forever. ***
            // *** VOD must be invisible to the COUNTRY views. A category named like a country
            // prefix ("NL - FILMS") would otherwise file every film under the Netherlands and
            // swamp the country tree — a correctness failure, not just a slow query. Pinned
            // here because the deny-list approach can never keep up with category naming. ***
            ParsedChannel trap;
            trap.name = L"Trap Film";
            trap.streamUrl = L"http://o/movie/u/p/999.mp4";
            trap.groupTitle = L"NL - FILMS";  // parses as Netherlands under the group-title rule
            trap.kind = Channel::Kind::Movie;
            ParsedChannel trapLive;  // the same prefix on a LIVE row must still work
            trapLive.name = L"Trap Live";
            trapLive.streamUrl = L"http://o/live/nl.ts";
            trapLive.groupTitle = L"NL - NIEUWS";
            expect(mdb.bulkInsertChannels(7, {trap, trapLive}, 6000) == 2, "vod sync: trap rows inserted");
            bool trapFilmInCountry = false, trapLiveInCountry = false;
            for (const auto& ch : mdb.channelsByCountry(L"nl")) {
                if (ch.name == L"Trap Film") trapFilmInCountry = true;
                if (ch.name == L"Trap Live") trapLiveInCountry = true;
            }
            expect(!trapFilmInCountry,
                   "vod sync: a movie in an 'NL - …' category does NOT appear under Netherlands");
            expect(trapLiveInCountry,
                   "vod sync: ...while a LIVE channel with the same prefix still does");

            // *** The "Movies root" contract: the live tree must not gain VOD categories,
            // and the Movies tree must not gain live groups. Two separate namespaces. ***
            {
                const auto liveGroups = mdb.listGroups();
                const auto vodGroups = mdb.listVodGroups();
                auto has = [](const std::vector<std::wstring>& v, const std::wstring& s) {
                    return std::find(v.begin(), v.end(), s) != v.end();
                };
                expect(!has(liveGroups, L"NL - FILMS"),
                       "movies root: a VOD category does NOT appear in the LIVE group tree");
                expect(has(vodGroups, L"NL - FILMS"),
                       "movies root: ...it appears under Movies instead");
                expect(has(liveGroups, L"NL - NIEUWS") && !has(vodGroups, L"NL - NIEUWS"),
                       "movies root: a LIVE group stays live-only");
                // Same NAME on both sides must not cross-contaminate the row lists.
                expect(mdb.channelsByGroup(L"NL - FILMS").empty(),
                       "movies root: channelsByGroup finds no live rows in a VOD-only category");
                expect(!mdb.moviesByGroup(L"NL - FILMS").empty(),
                       "movies root: moviesByGroup does find them");
                expect(mdb.moviesByGroup(L"NL - NIEUWS").empty(),
                       "movies root: moviesByGroup finds no movies in a live-only group");
                bool allAreMovies = !mdb.allMovies().empty();
                for (const auto& ch : mdb.allMovies())
                    if (ch.kind != Channel::Kind::Movie) allAreMovies = false;
                expect(allAreMovies, "movies root: allMovies() returns only kind=Movie rows");
            }

            // *** v9: the canonicalising WRITE path + the dedupe MERGE. The owner's real library
            // had zero collisions carrying user state, so the merge ships having never met a real
            // conflict — which is exactly why it is pinned here with a fixture where the row that
            // LOSES carries every piece of user data there is. ***
            {
                // ⚠ The fixture must arrive at Database::open() ALREADY AT v8 and already holding
                // the two literal spellings — otherwise canonicalizeStreamUrls() lands on an empty
                // table and the MERGE (the only code here that can destroy user data) is never
                // executed at all. A first attempt at this test built the DB fresh at v9 and then
                // inserted both rows, which exercises the ON CONFLICT upsert instead and passes
                // while the merge is completely uncovered. Hand-build with raw sqlite3, exactly as
                // the v2 migration fixture above does.
                const std::wstring vpath = std::wstring(tmp) + L"rabbitears_v9merge.db";
                for (const wchar_t* sfx : {L"", L"-wal", L"-shm"})
                    DeleteFileW((vpath + sfx).c_str());
                {
                    sqlite3* raw = nullptr;
                    sqlite3_open(utf8FromWide(vpath).c_str(), &raw);
                    sqlite3_exec(
                        raw,
                        "CREATE TABLE playlists(id INTEGER PRIMARY KEY, name TEXT NOT NULL,"
                        " source_url TEXT, source_path TEXT, is_url INTEGER NOT NULL DEFAULT 1,"
                        " added_at INTEGER NOT NULL, last_refreshed_at INTEGER,"
                        " channel_count INTEGER NOT NULL DEFAULT 0, enabled INTEGER NOT NULL DEFAULT 1,"
                        " epg_url TEXT);"
                        // v8 shape up front so the guarded ALTERs are skipped and the DB is a
                        // genuine v8, not a half-migrated one.
                        "CREATE TABLE channels(id INTEGER PRIMARY KEY, playlist_id INTEGER NOT NULL"
                        " REFERENCES playlists(id) ON DELETE CASCADE, name TEXT NOT NULL,"
                        " stream_url TEXT NOT NULL, logo_url TEXT, group_title TEXT, tvg_id TEXT,"
                        " tvg_name TEXT, lcn INTEGER, is_favourite INTEGER NOT NULL DEFAULT 0,"
                        " dead_status INTEGER NOT NULL DEFAULT 0,"
                        " last_checked_at INTEGER NOT NULL DEFAULT 0,"
                        " sort_order INTEGER NOT NULL DEFAULT 0, user_agent TEXT, referrer TEXT,"
                        " kind INTEGER NOT NULL DEFAULT 0, duration_sec INTEGER NOT NULL DEFAULT 0,"
                        " resume_sec INTEGER NOT NULL DEFAULT 0, watched INTEGER NOT NULL DEFAULT 0,"
                        " added_at INTEGER NOT NULL DEFAULT 0);"
                        "CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT);"
                        "CREATE TABLE scheduled_recordings(id INTEGER PRIMARY KEY, channel_id TEXT,"
                        " channel_name TEXT NOT NULL, stream_url TEXT NOT NULL, user_agent TEXT,"
                        " referrer TEXT, title TEXT, start_utc INTEGER NOT NULL,"
                        " stop_utc INTEGER NOT NULL, mux TEXT NOT NULL DEFAULT 'ts',"
                        " status INTEGER NOT NULL DEFAULT 0, file_path TEXT,"
                        " created_at INTEGER NOT NULL, rule_id INTEGER, episode_key TEXT,"
                        " prog_start_utc INTEGER NOT NULL DEFAULT 0);"
                        "CREATE TABLE recording_rules(id INTEGER PRIMARY KEY, channel_id TEXT,"
                        " channel_name TEXT, title_match TEXT NOT NULL, match_kind INTEGER NOT NULL,"
                        " enabled INTEGER NOT NULL DEFAULT 1, lead_sec INTEGER NOT NULL DEFAULT 0,"
                        " trail_sec INTEGER NOT NULL DEFAULT 0, mux TEXT NOT NULL DEFAULT 'ts',"
                        " created_at INTEGER NOT NULL);"
                        "INSERT INTO playlists(id,name,added_at,enabled) VALUES(7,'P',1000,1);"
                        // id 1 = the SYNC row: canonical, kind=Movie, carries the provider's
                        // added_at, and NO user state. It should win (highest kind).
                        "INSERT INTO channels(id,playlist_id,name,stream_url,kind,added_at)"
                        " VALUES(1,7,'Film','http://h/movie/u/p/7.mp4',1,4242);"
                        // id 2 = the M3U row: the :80 spelling, kind=Live, and it carries EVERY
                        // piece of user data. It must LOSE the survivor contest and yet have all
                        // of this survive on the winner. Note last_checked_at is NEWER than the
                        // survivor's 0, so dead_status must travel across with it.
                        "INSERT INTO channels(id,playlist_id,name,stream_url,kind,lcn,is_favourite,"
                        " dead_status,last_checked_at,resume_sec,watched,duration_sec)"
                        " VALUES(2,7,'Film','http://h:80/movie/u/p/7.mp4',0,42,1,2,9999,900,1,5400);"
                        // ...and the persisted last channel points at the row about to be deleted.
                        "INSERT INTO settings(key,value) VALUES('last_channel_id','2');"
                        "PRAGMA user_version=8;",
                        nullptr, nullptr, nullptr);
                    sqlite3_close(raw);
                }

                Database vdb;
                expect(vdb.open(vpath), "v9: v8 fixture with two literal spellings opens");
                const auto merged = vdb.channelsByPlaylist(7);
                expect(merged.size() == 1, "v9 merge: the two rows collapse to ONE");
                const Channel m = merged.empty() ? Channel{} : merged[0];  // by value: no dangle
                expect(m.streamUrl == L"http://h/movie/u/p/7.mp4",
                       "v9 merge: ...stored under the canonical spelling");
                expect(m.id == 1, "v9 merge: the kind=Movie row is the survivor, not the m3u row");
                expect(m.kind == Channel::Kind::Movie, "v9 merge: ...and it stays kind=Movie");
                expect(m.addedAt == 4242, "v9 merge: the provider's added_at survives");
                // The whole point: the LOSER's user data has to end up on the winner.
                expect(m.favourite, "v9 merge: the loser's FAVOURITE is inherited");
                expect(m.lcn.has_value() && *m.lcn == 42, "v9 merge: the loser's custom LCN is inherited");
                expect(m.resumeSec == 900, "v9 merge: the loser's RESUME POSITION is inherited");
                expect(m.watched, "v9 merge: the loser's WATCHED flag is inherited");
                expect(m.durationSec == 5400, "v9 merge: the loser's cached DURATION is inherited");
                expect(m.deadStatus == DeadStatus::Dead && m.lastCheckedAt == 9999,
                       "v9 merge: dead_status travels WITH the fresher last_checked_at");
                // A last_channel_id naming the deleted row must follow the merge, or resume-last
                // silently stops working with nothing to explain it.
                const auto lc = vdb.getSetting(L"last_channel_id");
                expect(lc && *lc == L"1", "v9 merge: last_channel_id is repointed at the survivor");
                // And the housekeeping every other bulk mutator does.
                long long stored = -1;
                for (const auto& pl : vdb.listPlaylists())
                    if (pl.id == 7) stored = pl.channelCount;
                expect(stored == 1, "v9 merge: playlists.channel_count is recomputed after the merge");

                // The retire path must speak the SAME spelling as the stored column. This is the
                // case that would otherwise delete an entire movie library: VodSync builds its
                // keep-set from the RAW constructed URL, which for a :80 origin is not what the
                // DAO stored.
                const int gone = vdb.retireMissingChannels(
                    7, static_cast<int>(Channel::Kind::Movie), {L"http://h:80/movie/u/p/7.mp4"});
                expect(gone == 0,
                       "v9: a keep-set in the :80 spelling still matches the stored canonical row "
                       "(else a sync retires everything it just inserted)");
                expect(vdb.channelsByPlaylist(7).size() == 1, "v9: ...the film is still there");
            }

            // *** GridFilter — the row cap plus the two view filters, now in SQL. These replaced
            // C++ filtering over the returned vector, and the ORDER of composition is the whole
            // point: a cap applied AFTER a filter yields "the matches among the first N" instead
            // of "the first N matches", which can be an empty grid while the same channels show
            // fine under Groups. The last assertion here is the one that pins that. ***
            {
                const std::wstring gpath = std::wstring(tmp) + L"rabbitears_grid.db";
                for (const wchar_t* sfx : {L"", L"-wal", L"-shm"})
                    DeleteFileW((gpath + sfx).c_str());
                Database gdb;
                expect(gdb.open(gpath), "grid: fixture DB opens");
                const long long gp = gdb.addPlaylist(L"G", L"http://g/p.m3u", true, 1000);
                std::vector<ParsedChannel> rows;
                for (int i = 0; i < 40; ++i) {
                    ParsedChannel c;
                    c.name = L"Ch" + std::to_wstring(i);
                    c.streamUrl = L"http://g/" + std::to_wstring(i) + L".ts";
                    // Only the LAST ten rows are in "Sports" — so a Sports filter combined with a
                    // small cap is exactly the "the cap ate the matches" trap if composed wrongly.
                    c.groupTitle = (i >= 30) ? L"Sports" : L"News";
                    rows.push_back(std::move(c));
                }
                expect(gdb.bulkInsertChannels(gp, rows, 1000) == 40, "grid: 40 rows inserted");

                Database::GridFilter none;
                expect(gdb.allChannels(none).size() == 40, "grid: an empty filter returns everything");

                Database::GridFilter cap;
                cap.limit = 10;
                expect(gdb.allChannels(cap).size() == 10, "grid: limit caps the row count");
                Database::GridFilter zero;  // 0 must mean UNLIMITED, not SQLite's "LIMIT 0" = none
                zero.limit = 0;
                expect(gdb.allChannels(zero).size() == 40,
                       "grid: limit 0 means unlimited (SQLite's LIMIT 0 would return NOTHING)");

                // dead_status filtering, server-side.
                const auto all = gdb.allChannels();
                expect(all.size() == 40, "grid: baseline before marking dead");
                gdb.setDeadStatus(all[0].id, DeadStatus::Dead, 5000);
                Database::GridFilter hide;
                hide.hideDead = true;
                expect(gdb.allChannels(hide).size() == 39, "grid: hideDead drops the dead row");

                // Category include-filter, server-side.
                Database::GridFilter cats;
                cats.categories = {L"Sports"};
                expect(gdb.allChannels(cats).size() == 10, "grid: a category filter keeps only that group");

                // *** THE COMPOSITION TEST. Cap of 10 + a filter matching only rows 30..39. If the
                // cap were applied before the filter (the old C++ order) this returns ZERO. ***
                Database::GridFilter both;
                both.categories = {L"Sports"};
                both.limit = 10;
                expect(gdb.allChannels(both).size() == 10,
                       "grid: cap + filter returns the first N MATCHES, not the matches among the "
                       "first N (the empty-grid bug)");

                // The exemptions the Categories dialog cannot express must survive the filter.
                ParsedChannel blank;  // no group at all — unofferable in the dialog
                blank.name = L"NoGroup"; blank.streamUrl = L"http://g/blank.ts";
                ParsedChannel movie;  // VOD — the dialog is built from listGroups(), live-only
                movie.name = L"Film"; movie.streamUrl = L"http://g/film.mp4";
                movie.groupTitle = L"VOD - X"; movie.kind = Channel::Kind::Movie;
                gdb.bulkInsertChannels(gp, {blank, movie}, 1000);
                bool keptBlank = false, keptMovie = false;
                for (const auto& c : gdb.allChannels(cats)) {
                    if (c.name == L"NoGroup") keptBlank = true;
                    if (c.name == L"Film") keptMovie = true;
                }
                expect(keptBlank, "grid: a blank-group channel is exempt from the category filter");
                expect(keptMovie, "grid: a MOVIE is exempt too (the dialog cannot offer VOD groups)");

                // searchChannels is the hot path and does not share runChannelQuery's body — pin
                // that it honours the filter rather than silently ignoring it.
                Database::GridFilter scap;
                scap.limit = 3;
                expect(gdb.searchChannels(L"Ch", scap).size() == 3,
                       "grid: searchChannels honours the cap (its own Stmt would have ignored it)");
                expect(gdb.searchChannels(L"Ch").size() == 40,
                       "grid: ...and is unlimited by default");
                expect(gdb.searchChannels(L"Ch1", scap).size() == 3 && gdb.searchChannels(L"Ch1").size() == 11,
                       "grid: the channel-index path (3+ characters) honours the cap too");
            }

            // *** URL canonicalisation — step 1 of the duplicate-movies fix (BACKLOG). The tests
            // that matter here are the NEGATIVE ones. Stripping a default port is worth one
            // duplicate row if it fails to fire; stripping anything else REPOINTS EVERY STREAM IN
            // THE LIBRARY at a different endpoint, silently, and the user finds out when nothing
            // plays. So every "leave it alone" case below is load-bearing. ***
            {
                auto same = [](const wchar_t* in, const wchar_t* want) {
                    return canonicalStreamUrl(in) == std::wstring(want);
                };
                // The measured real-world case: the owner's m3u writes :80, the VOD sync does not.
                expect(same(L"http://line.example.ru:80/movie/u/p/1218804.mp4",
                            L"http://line.example.ru/movie/u/p/1218804.mp4"),
                       "urlcanon: an explicit :80 on http is stripped");
                expect(canonicalStreamUrl(L"http://line.example.ru:80/movie/u/p/1218804.mp4") ==
                           canonicalStreamUrl(L"http://line.example.ru/movie/u/p/1218804.mp4"),
                       "urlcanon: ...so the m3u and the sync spelling converge on ONE dedupe key");
                expect(same(L"https://h/p", L"https://h/p"), "urlcanon: no port is already canonical");
                expect(same(L"https://h:443/p", L"https://h/p"), "urlcanon: :443 on https is stripped");

                // --- the dangerous half: everything that must survive untouched ---
                expect(same(L"http://h:8080/p", L"http://h:8080/p"),
                       "urlcanon: a NON-default port is preserved (stripping it repoints the stream)");
                expect(same(L"https://h:80/p", L"https://h:80/p"),
                       "urlcanon: :80 is NOT default for https, so it stays");
                expect(same(L"http://h:443/p", L"http://h:443/p"),
                       "urlcanon: :443 is NOT default for http, so it stays");
                expect(same(L"rtsp://h:554/p", L"rtsp://h:554/p"),
                       "urlcanon: a scheme we do not know the default for is never touched");
                expect(same(L"udp://@239.0.0.1:1234", L"udp://@239.0.0.1:1234"),
                       "urlcanon: multicast udp is left exactly as-is");
                expect(same(L"http://h:8/p", L"http://h:8/p") &&
                           same(L"http://h:800/p", L"http://h:800/p"),
                       "urlcanon: a port that merely resembles the default is preserved");
                expect(same(L"http://h:/p", L"http://h:/p"),
                       "urlcanon: an EMPTY port is left alone rather than guessed at");

                // --- authority parsing: the two places a naive 'find the colon' goes wrong ---
                expect(same(L"http://u:pw@h/p", L"http://u:pw@h/p"),
                       "urlcanon: a colon inside USERINFO is not a port");
                expect(same(L"http://u:pw@h:80/p", L"http://u:pw@h/p"),
                       "urlcanon: ...and the real port after it still strips, credentials intact");
                expect(same(L"http://[::1]/p", L"http://[::1]/p"),
                       "urlcanon: the colons in an IPv6 literal are not a port");
                expect(same(L"http://[::1]:80/p", L"http://[::1]/p"),
                       "urlcanon: ...but a port after the closing bracket is");

                // --- shape preservation ---
                expect(same(L"HTTP://h:80/p", L"HTTP://h/p"),
                       "urlcanon: the scheme matches case-insensitively but is not rewritten");
                expect(same(L"http://h:80", L"http://h"), "urlcanon: authority-only URL, no path");
                expect(same(L"http://h:80/p?a=b#f", L"http://h/p?a=b#f"),
                       "urlcanon: query and fragment survive verbatim");
                expect(same(L"http://h:80/PaTh/Mixed.MP4", L"http://h/PaTh/Mixed.MP4"),
                       "urlcanon: path case is NOT normalised (paths are case-sensitive)");
                expect(same(L"", L"") && same(L"not a url", L"not a url") &&
                           same(L"http:///p", L"http:///p"),
                       "urlcanon: empty, scheme-less and authority-less input come back untouched");

                // Idempotent, because the migration will run it over rows that may already be
                // canonical and a second pass must be a no-op.
                for (const wchar_t* u : {L"http://h:80/p", L"http://h:8080/p", L"http://[::1]:80/p",
                                         L"https://h:443/p", L"rtsp://h:554/p"})
                    expect(canonicalStreamUrl(canonicalStreamUrl(u)) == canonicalStreamUrl(u),
                           "urlcanon: canonicalising twice changes nothing");

                // *** The WIDE and UTF-8 overloads must agree byte for byte. They are not the same
                // code path at the type level, and the migration rewrites 410k rows through the
                // UTF-8 one (the SQLite scalar) while every write goes through the wide one — so a
                // divergence would canonicalise the stored column differently from the values
                // compared against it, which is the duplicate-library bug all over again.
                // Non-ASCII is the case that matters: `char` is SIGNED on MSVC, so a UTF-8 byte
                // >= 0x80 is NEGATIVE, and any digit/range test that meets one must not misfire. ***
                {
                    bool agree = true;
                    for (const wchar_t* u : {L"http://h:80/p",
                                             L"http://h:8080/p",
                                             L"https://h:443/p",
                                             L"https://h:80/p",
                                             L"rtsp://h:554/p",
                                             L"http://u:pw@h:80/p",
                                             L"http://[::1]:80/p",
                                             L"http://[::1]/p",
                                             L"HTTP://h:80/p",
                                             L"http://h:/p",
                                             L"http://h:80",
                                             L"",
                                             L"not a url",
                                             // non-ASCII host, path and query — the signed-char case
                                             L"http://\u00e9x\u00e4mple.com:80/f\u00eflm/\u65e5\u672c.mp4?q=\u00fc",
                                             L"http://\u00e9x\u00e4mple.com:8080/f\u00eflm.mp4",
                                             L"http://\u65e5\u672c\u8a9e.example:443/p"}) {
                        const std::wstring w = canonicalStreamUrl(u);
                        const std::string b = canonicalStreamUrlU8(utf8FromWide(u));
                        if (utf8FromWide(w) != b) agree = false;
                    }
                    expect(agree,
                           "urlcanon: the wide and UTF-8 overloads agree, non-ASCII hosts included");
                    // And the UTF-8 one really does strip, rather than bailing out on the first
                    // high byte it meets — an overload that silently never fires would "agree"
                    // with nothing and pass a weaker test.
                    expect(canonicalStreamUrlU8(utf8FromWide(
                               L"http://\u00e9x\u00e4mple.com:80/p")) ==
                               utf8FromWide(L"http://\u00e9x\u00e4mple.com/p"),
                           "urlcanon: ...and the UTF-8 overload still strips :80 past a high byte");
                }
            }

            ParsedChannel refetch;  // exactly what parseM3u would produce for the same URL
            refetch.name = L"Film A";
            refetch.streamUrl = m1.streamUrl;
            expect(mdb.bulkInsertChannels(7, {refetch}, 5000) == 1, "vod sync: m3u refresh applies");
            after = mdb.channelsByPlaylist(7);
            for (const auto& ch : after)
                if (ch.name == L"Film A") {
                    expect(ch.kind == Channel::Kind::Movie,
                           "vod sync: an M3U refresh does NOT revert a movie to kind=Live");
                    expect(ch.addedAt == 1742736240LL,
                           "vod sync: ...nor zero the provider's added_at");
                }
        }
        const long long np = mdb.addPlaylist(L"New", L"http://n", true, 2000, L"http://n/epg");
        std::wstring got;
        for (const auto& pl : mdb.listPlaylists())
            if (pl.id == np) got = pl.epgUrl;
        expect(got == L"http://n/epg", "epg_url column added by migration");
        Programme pr;
        pr.channelId = L"o.uk";
        pr.startUtc = 1000;
        pr.stopUtc = 2000;
        pr.title = L"x";
        expect(mdb.bulkInsertProgrammes(7, {pr}, 3000) == 1, "epg_programmes table added by migration");
        ScheduledRecording ms;
        ms.channelName = L"Ch";
        ms.streamUrl = L"http://c";
        ms.startUtc = 1;
        ms.stopUtc = 2;
        expect(mdb.addSchedule(ms) > 0, "scheduled_recordings table added by migration (v4)");
        RecordingRule mr;
        mr.titleMatch = L"News";
        mr.createdAt = 1000;
        expect(mdb.addRule(mr) > 0, "recording_rules table added by migration (v5)");
        expect(mdb.listSchedules().size() == 1 && mdb.listSchedules()[0].ruleId == 0,
               "rule_id column added by migration; pre-v5 rows read back as 0");
        ScheduledRecording ek;
        ek.channelName = L"Ch";
        ek.streamUrl = L"http://c";
        ek.startUtc = 5;
        ek.stopUtc = 6;
        ek.episodeKey = L"n:1.1.0/1";
        expect(mdb.addSchedule(ek) > 0, "scheduled_recordings.episode_key added by migration (v6)");
        bool ekRoundTrip = false;
        for (const auto& s : mdb.listSchedules())
            if (s.episodeKey == L"n:1.1.0/1") ekRoundTrip = true;
        expect(ekRoundTrip, "episode_key round-trips through the schedule DAO");

        // Rule editor DAO: updateRule overwrites the editable fields (the "Edit…" path).
        auto rules0 = mdb.listRules();
        expect(rules0.size() == 1, "one rule present before edit");
        RecordingRule ur = rules0[0];
        ur.titleMatch = L"Edited";
        ur.match = RuleMatch::Contains;
        ur.channelId = L"bbc.uk";
        ur.channelName = L"BBC";
        ur.leadSec = 120;
        ur.trailSec = 300;
        ur.enabled = false;
        mdb.updateRule(ur);
        auto rules1 = mdb.listRules();
        expect(rules1.size() == 1 && rules1[0].titleMatch == L"Edited" &&
                   rules1[0].match == RuleMatch::Contains && rules1[0].channelId == L"bbc.uk" &&
                   rules1[0].leadSec == 120 && rules1[0].trailSec == 300 && !rules1[0].enabled,
               "updateRule overwrites titleMatch/match/channel/padding/enabled");
        // clearPendingForRule drops a rule's Pending schedule but keeps its history.
        const long long rid = rules1[0].id;
        ScheduledRecording sp;
        sp.channelName = L"c";
        sp.streamUrl = L"u";
        sp.startUtc = 10;
        sp.stopUtc = 20;
        sp.ruleId = rid;
        sp.status = ScheduleStatus::Pending;
        mdb.addSchedule(sp);
        ScheduledRecording sd = sp;
        sd.startUtc = 30;
        sd.stopUtc = 40;
        sd.status = ScheduleStatus::Done;
        mdb.addSchedule(sd);
        mdb.clearPendingForRule(rid);
        int pend = 0, done = 0;
        for (const auto& s : mdb.listSchedules()) {
            if (s.ruleId != rid) continue;
            if (s.status == ScheduleStatus::Pending) ++pend;
            if (s.status == ScheduleStatus::Done) ++done;
        }
        expect(pend == 0 && done == 1, "clearPendingForRule drops Pending rows, keeps history");
    }
    {  // v5 -> v6 specifically: a DB from 0.2.7/0.2.8 (user_version=5, scheduled_recordings WITHOUT
       // episode_key) must still gain the column. Guards the migration early-return bound — a stale
       // `if (v >= 5) return` skipped v6, making every schedule query fail on the missing column.
       // The v2 test above can't catch this (2 < 5 so it never early-returns).
        const std::wstring p5 = std::wstring(tmp) + L"rabbitears_migrate_v5.db";
        for (const wchar_t* sfx : {L"", L"-wal", L"-shm"}) DeleteFileW((p5 + sfx).c_str());
        {
            sqlite3* raw = nullptr;
            sqlite3_open(utf8FromWide(p5).c_str(), &raw);
            sqlite3_exec(
                raw,
                "CREATE TABLE playlists(id INTEGER PRIMARY KEY, name TEXT NOT NULL, source_url TEXT,"
                " source_path TEXT, is_url INTEGER NOT NULL DEFAULT 1, added_at INTEGER NOT NULL,"
                " last_refreshed_at INTEGER, channel_count INTEGER NOT NULL DEFAULT 0,"
                " enabled INTEGER NOT NULL DEFAULT 1, epg_url TEXT);"
                "CREATE TABLE channels(id INTEGER PRIMARY KEY, playlist_id INTEGER NOT NULL"
                " REFERENCES playlists(id) ON DELETE CASCADE, name TEXT NOT NULL,"
                " stream_url TEXT NOT NULL, logo_url TEXT, group_title TEXT, tvg_id TEXT,"
                " tvg_name TEXT, lcn INTEGER, is_favourite INTEGER NOT NULL DEFAULT 0,"
                " dead_status INTEGER NOT NULL DEFAULT 0, last_checked_at INTEGER NOT NULL DEFAULT 0,"
                " sort_order INTEGER NOT NULL DEFAULT 0, user_agent TEXT, referrer TEXT);"
                "CREATE TABLE settings(key TEXT PRIMARY KEY, value TEXT);"
                "CREATE TABLE scheduled_recordings(id INTEGER PRIMARY KEY, channel_id TEXT,"
                " channel_name TEXT NOT NULL, stream_url TEXT NOT NULL, user_agent TEXT, referrer TEXT,"
                " title TEXT, start_utc INTEGER NOT NULL, stop_utc INTEGER NOT NULL,"
                " mux TEXT NOT NULL DEFAULT 'ts', status INTEGER NOT NULL DEFAULT 0, file_path TEXT,"
                " created_at INTEGER NOT NULL, rule_id INTEGER);"  // v5 shape — NO episode_key (that is v6)
                "CREATE TABLE recording_rules(id INTEGER PRIMARY KEY, channel_id TEXT, channel_name TEXT,"
                " title_match TEXT NOT NULL, match_kind INTEGER NOT NULL DEFAULT 0,"
                " enabled INTEGER NOT NULL DEFAULT 1, lead_sec INTEGER NOT NULL DEFAULT 0,"
                " trail_sec INTEGER NOT NULL DEFAULT 0, mux TEXT NOT NULL DEFAULT 'ts',"
                " created_at INTEGER NOT NULL);"
                "PRAGMA user_version=5;",
                nullptr, nullptr, nullptr);
            sqlite3_close(raw);
        }
        Database v5db;
        std::wstring e5;
        expect(v5db.open(p5, &e5),
               "v5 DB opens + migrates" + (e5.empty() ? "" : " (" + utf8FromWide(e5) + ")"));
        ScheduledRecording s6;
        s6.channelName = L"C";
        s6.streamUrl = L"u";
        s6.startUtc = 1;
        s6.stopUtc = 2;
        s6.episodeKey = L"n:1.1|s:x";
        expect(v5db.addSchedule(s6) > 0,
               "v5 DB gains episode_key on upgrade (a stale v>=5 guard would skip the v6 ALTER)");
        bool got6 = false;
        for (const auto& s : v5db.listSchedules())
            if (s.episodeKey == L"n:1.1|s:x") got6 = true;
        expect(got6, "episode_key present + round-trips after a v5->v6 upgrade");
    }

    // ---- Agent control (MCP): common/mcp + the Windows named pipe (twin of mac's selftest block) ----
    out("== Agent control (MCP) ==\n");
    {
        using namespace rabbitears::mcp;

        // JsonWriter — the half core/Json.h leaves out.
        {
            JsonWriter w;
            w.beginObject().key("a").value(1).key("s").value("q\"\\\n\x01\xC3\xA9")
                .key("arr").beginArray().value(true).null().beginObject().endObject().endArray().endObject();
            expect(w.str() == "{\"a\":1,\"s\":\"q\\\"\\\\\\n\\u0001\xC3\xA9\",\"arr\":[true,null,{}]}",
                   "JsonWriter: commas, nesting, and control characters escaped (UTF-8 passes through)");
            JsonValue v;
            expect(parseJson(w.str(), v) && v["s"].asString() == "q\"\\\n\x01\xC3\xA9",
                   "JsonWriter: its output parses back to the same string");
            JsonValue big;
            parseJson(R"({"id":12345678901234567890,"x":[1.50,"y",false]})", big);
            JsonWriter w2;
            w2.value(big);
            expect(w2.str() == R"({"id":12345678901234567890,"x":[1.50,"y",false]})",
                   "JsonWriter: a parsed value re-serializes byte-identical (a number keeps its token)");
        }

        // Time — the tools speak ISO 8601 in the user's local zone. The MSVC CRT reads POSIX-style TZ
        // only ("EST5EDT", US rules), not IANA names; the expected strings are mac's.
        {
            char* oldTz = nullptr;
            size_t oldLen = 0;
            _dupenv_s(&oldTz, &oldLen, "TZ");
            _putenv_s("TZ", "EST5EDT");
            _tzset();
            const long long E = 1797192000;  // 2026-12-13T20:00:00Z
            long long t = 0;
            expect(parseTime("2026-12-13T20:00:00Z", &t) && t == E, "parseTime: Z");
            expect(parseTime("2026-12-13T15:00-05:00", &t) && t == E, "parseTime: an offset, no seconds");
            expect(parseTime(" 2026-12-13T15:00:00.250-0500 ", &t) && t == E,
                   "parseTime: fractional seconds and a colon-less offset, surrounding space trimmed");
            expect(parseTime("2026-12-13 15:00", &t) && t == E, "parseTime: no offset = the user's local time");
            expect(parseTime("1797192000", &t) && t == E, "parseTime: bare unix seconds");
            expect(!parseTime("2026-13-01T00:00Z", &t) && !parseTime("2026-12-13", &t) &&
                       !parseTime("2026-12-13T25:00", &t) && !parseTime("tonight", &t) &&
                       !parseTime("2026-12-13T15:00+05:00x", &t) && !parseTime("", &t),
                   "parseTime: a bad month/hour, a date alone, words, trailing junk and empty all refused");
            expect(formatLocalTime(E) == "2026-12-13T15:00:00-05:00", "formatLocalTime: winter, -05:00");
            expect(formatLocalTime(1783182600) == "2026-07-04T12:30:00-04:00", "formatLocalTime: summer, -04:00");
            expect(parseTime(formatLocalTime(1783182600), &t) && t == 1783182600, "formatLocalTime round-trips");
            _putenv_s("TZ", oldTz ? oldTz : "");  // "" removes it
            free(oldTz);
            _tzset();
        }

        // The protocol layer, with a stub executor.
        {
            int calls = 0;
            Server s(toolSpecs(),
                     [&](const std::string& n, const JsonValue&) { ++calls; return toolResult("{\"tool\":\"" + n + "\"}"); },
                     serverInfo("9.9"));
            JsonValue r;
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"t","version":"1"}}})"), r);
            expect(r["jsonrpc"].asString() == "2.0" && r["id"].asInt() == 1 &&
                       r["result"]["protocolVersion"].asString() == "2025-06-18" &&
                       r["result"]["capabilities"]["tools"].isObject() &&
                       r["result"]["serverInfo"]["version"].asString() == "9.9" &&
                       !r["result"]["instructions"].asString().empty(),
                   "initialize: a supported revision is echoed; tools advertised; instructions given");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":"a-1","method":"initialize","params":{"protocolVersion":"1999-01-01"}})"), r);
            expect(r["id"].isString() && r["id"].asString() == "a-1" &&
                       r["result"]["protocolVersion"].asString() == supportedProtocolVersions().front(),
                   "initialize: an unknown revision gets our newest; a string id echoes as a string");
            expect(s.handle(R"({"jsonrpc":"2.0","method":"notifications/initialized"})").empty() &&
                       s.handle(R"({"jsonrpc":"2.0","id":9,"result":{}})").empty(),
                   "no reply to a notification, or to a response");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":2,"method":"ping"})"), r);
            expect(r["result"].isObject() && r["result"].size() == 0, "ping -> {}");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":3,"method":"tools/list"})"), r);
            const JsonValue& tl = r["result"]["tools"];
            bool listOk = tl.size() == toolSpecs().size() && tl.size() >= 15;
            for (const JsonValue& t : tl.elements())
                listOk = listOk && !t["name"].asString().empty() && !t["description"].asString().empty() &&
                         t["inputSchema"]["type"].asString() == "object" && t["annotations"]["readOnlyHint"].isBool();
            bool schemasParse = true;
            for (const ToolSpec& t : toolSpecs()) {
                JsonValue sv;
                schemasParse = schemasParse && t.inputSchema && parseJson(t.inputSchema, sv) && sv.isObject();
            }
            expect(listOk && schemasParse, "tools/list: every tool, each with an object inputSchema that parses");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_status","arguments":{}}})"), r);
            expect(calls == 1 && r["result"]["content"][0]["type"].asString() == "text" &&
                       r["result"]["content"][0]["text"].asString() == R"({"tool":"get_status"})" &&
                       r["result"]["isError"].isBool() && !r["result"]["isError"].asBool(),
                   "tools/call: reaches the executor; the result comes back wrapped");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"delete_everything"}})"), r);
            expect(r["error"]["code"].asInt() == -32602 && calls == 1,
                   "tools/call: an unknown tool is Invalid params, and never reaches the executor");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"get_status","arguments":[1]}})"), r);
            expect(r["error"]["code"].asInt() == -32602 && calls == 1, "tools/call: non-object arguments refused");
            parseJson(s.handle(R"({"jsonrpc":"2.0","id":7,"method":"resources/list"})"), r);
            expect(r["error"]["code"].asInt() == -32601 && r["id"].asInt() == 7, "an unadvertised method: Method not found");
            parseJson(s.handle("{not json"), r);
            expect(r["error"]["code"].asInt() == -32700 && r["id"].isNull(), "garbage: Parse error, null id");
            parseJson(s.handle("[]"), r);
            expect(r["error"]["code"].asInt() == -32600, "a batch: Invalid Request");
            // Windows' own wording in the shared tool table (the relay serves these without the app).
            std::string sched, rec;
            for (const ToolSpec& t : toolSpecs()) {
                if (std::string(t.name) == "schedule_recording") sched = t.description;
                if (std::string(t.name) == "set_recording") rec = t.description;
            }
            expect(sched.find("Wake this PC to record") != std::string::npos &&
                       rec.find("Videos\\RabbitEars") != std::string::npos && rec.find("~/Movies") == std::string::npos &&
                       serverInfo("t").instructions.find("Wake this PC to record") != std::string::npos,
                   "toolSpecs / serverInfo (Windows): scheduling says Windows can wake the PC; recordings go to Videos\\RabbitEars");
        }

        // The tools, against a real database and a fake app.
        {
            struct FakeApp : AppControl {
                Database* db = nullptr;
                long long fixedNow = 0;
                AppStatus st;
                std::vector<std::string> log;
                int favChanged = 0, schedChanged = 0, rulesExpanded = 0;
                bool wake = false;          // canWakeToRecord (Windows' wake-to-record on)
                std::string layoutRefusal;  // what layoutBlocked says ("" = go ahead)
                FakeApp() { setLayout(ViewLayout::Single); st.volume = 50; }
                Database* database() override { return db; }
                long long now() override { return fixedNow; }
                AppStatus status() override { return st; }
                std::string playChannel(const Channel& c, int pane) override {
                    log.push_back("play " + std::to_string(c.id) + " @" + std::to_string(pane));
                    st.panes[(size_t)pane].channelId = c.id;
                    st.panes[(size_t)pane].title = c.name;
                    st.panes[(size_t)pane].state = PaneState::Opening;
                    return {};
                }
                std::string stopPane(int pane) override {
                    log.push_back("stop @" + std::to_string(pane));
                    st.panes[(size_t)pane].channelId = 0;
                    st.panes[(size_t)pane].state = PaneState::Idle;
                    return {};
                }
                void setVolume(int v) override { st.volume = v; }
                void setMuted(bool m) override { st.muted = m; }
                std::string layoutBlocked(ViewLayout) override { return layoutRefusal; }
                void setLayout(ViewLayout l) override {
                    st.layout = l;
                    const size_t n = l == ViewLayout::Split ? 4 : l == ViewLayout::Pip ? 2 : 1;
                    st.panes.resize(n);
                    for (size_t i = 0; i < n; ++i) { st.panes[i].index = (int)i; st.panes[i].active = i == 0; }
                }
                void setFullscreen(bool on) override { st.fullscreen = on; }
                std::string setRecording(int pane, bool on) override {
                    PaneInfo& p = st.panes[(size_t)pane];
                    if (on && !p.channelId) return "Nothing is playing in that pane.";
                    p.recording = on;
                    p.recordingFile = on ? L"C:\\Users\\x\\Videos\\RabbitEars\\BBC.mp4" : L"";
                    return {};
                }
                std::wstring recordingFormat() override { return L"mp4"; }
                bool canWakeToRecord() override { return wake; }
                void favouritesChanged() override { ++favChanged; }
                void schedulesChanged() override { ++schedChanged; }
                int rulesChanged() override { ++rulesExpanded; return 3; }
            };

            const std::filesystem::path mdir = std::filesystem::temp_directory_path() / "rabbitears_selftest_mcp";
            std::error_code mec;
            std::filesystem::remove_all(mdir, mec);
            std::filesystem::create_directories(mdir, mec);
            Database mdb;
            expect(mdb.open((mdir / "mcp.db").wstring()), "mcp: a fresh DB opens");
            const long long now = 1'800'000'000;
            // 🔒 Credential-shaped URLs everywhere a URL lives: none of these strings may reach a tool's output.
            const long long mpid = mdb.addPlaylist(L"Mcp", L"http://prov.example/get.php?username=USERX&password=SECRETPW",
                                                  true, 1000, L"http://prov.example/xmltv.php?username=USERX&password=SECRETPW");
            auto pc = [](const wchar_t* name, const wchar_t* group, const wchar_t* tvg, int chno, const wchar_t* url) {
                ParsedChannel c;
                c.name = name;
                c.groupTitle = group;
                c.tvgId = tvg;
                c.chno = chno;
                c.streamUrl = url;
                c.logoUrl = L"http://prov.example/USERX/SECRETPW/logo.png";
                c.userAgent = L"UA-SECRETPW";
                return c;
            };
            mdb.bulkInsertChannels(mpid, {pc(L"BBC One HD", L"UK;News", L"bbc1.uk", 101, L"http://prov.example/live/USERX/SECRETPW/101.ts"),
                                         pc(L"CNN", L"News", L"cnn.us", -1, L"http://prov.example/live/USERX/SECRETPW/102.ts"),
                                         pc(L"Cartoon Net", L"Kids", L"", -1, L"http://prov.example/live/USERX/SECRETPW/103.ts")},
                                   1000);
            auto prog = [](const wchar_t* ch, long long s, long long e, const wchar_t* title) {
                Programme p;
                p.channelId = ch;
                p.startUtc = s;
                p.stopUtc = e;
                p.title = title;
                p.descr = L"About " + std::wstring(title);
                return p;
            };
            mdb.bulkInsertProgrammes(mpid, {prog(L"bbc1.uk", now - 600, now + 1200, L"The News at Six"),
                                           prog(L"bbc1.uk", now + 1200, now + 3000, L"EastEnders"),
                                           prog(L"bbc1.uk", now + 4000, now + 9000, L"Film Night"),
                                           prog(L"cnn.us", now - 60, now + 3540, L"Newsroom")},
                                     now);
            mdb.rebuildProgrammeIndex();
            const auto all = mdb.channelsByPlaylist(mpid);
            const long long bbc = findId(all, L"BBC One HD"), cnn = findId(all, L"CNN"), kids = findId(all, L"Cartoon Net");

            FakeApp app;
            app.db = &mdb;
            app.fixedNow = now;
            std::string allOutput;
            struct Res { bool err = true; JsonValue body; std::string text; };
            auto call = [&](const char* name, const std::string& argsJson) {
                JsonValue args;
                parseJson(argsJson, args);
                const std::string raw = callTool(app, name, args);
                allOutput += raw;
                Res res;
                JsonValue r;
                if (!parseJson(raw, r)) return res;
                res.err = r["isError"].asBool();
                res.text = r["content"][0]["text"].asString();
                if (!res.err) parseJson(res.text, res.body);
                return res;
            };

            Res r = call("search_channels", R"({"query":"bbc"})");
            expect(!r.err && r.body["channels"].size() == 1 && r.body["channels"][0]["id"].asInt64() == bbc &&
                       r.body["channels"][0]["number"].asInt() == 101 && r.body["channels"][0]["has_guide"].asBool() &&
                       !r.body["truncated"].asBool(),
                   "search_channels: by name — id, number, has_guide");
            r = call("search_channels", R"({"query":"n","group":"news","limit":1})");
            expect(!r.err && r.body["channels"].size() == 1 && r.body["truncated"].asBool(),
                   "search_channels: text + group (one of a ';' list, any case), capped with truncated set");
            r = call("search_channels", R"({"query":"bbc","group":"UK;News"})");
            expect(!r.err && r.body["channels"].size() == 1,
                   "search_channels: text + a whole multi-group title, as list_groups spells it");
            r = call("search_channels", "{}");
            expect(r.err && !r.text.empty(), "search_channels: nothing to search by is an error the agent can read");

            r = call("play_channel", "{\"channel_id\":" + std::to_string(bbc) + "}");
            expect(!r.err && app.log.size() == 1 && app.log[0] == "play " + std::to_string(bbc) + " @0",
                   "play_channel: by id, into the active pane");
            r = call("play_channel", R"({"number":101,"pane":3})");
            expect(r.err && app.log.size() == 1, "play_channel: a pane the layout lacks is refused, nothing played");
            r = call("play_channel", R"({"channel_id":987654})");
            expect(r.err && app.log.size() == 1, "play_channel: an unknown channel is refused");

            r = call("get_status", "{}");
            expect(!r.err && r.body["layout"].asString() == "single" && r.body["panes"].size() == 1 &&
                       r.body["panes"][0]["state"].asString() == "opening" &&
                       r.body["panes"][0]["channel"]["id"].asInt64() == bbc &&
                       r.body["panes"][0]["on_now"]["title"].asString() == "The News at Six",
                   "get_status: the pane's channel, state and the programme on now");

            r = call("whats_on", "{\"channel_id\":" + std::to_string(bbc) + ",\"hours\":1}");
            expect(!r.err && r.body["programmes"].size() == 2 && r.body["programmes"][0]["on_now"].asBool() &&
                       r.body["programmes"][1]["title"].asString() == "EastEnders",
                   "whats_on: now and next within the window (Film Night starts after it)");
            r = call("whats_on", "{\"channel_id\":" + std::to_string(kids) + "}");
            expect(!r.err && r.body["programmes"].size() == 0 && !r.body["note"].asString().empty(),
                   "whats_on: a channel with no guide id says so");

            r = call("search_guide", R"({"query":"eastend"})");
            expect(!r.err && r.body["programmes"].size() == 1 &&
                       r.body["programmes"][0]["channel"]["id"].asInt64() == bbc,
                   "search_guide: finds the programme and resolves the channel it airs on");

            // A guide that has run out reads as "nothing on" unless the result says so (asked only when empty).
            r = call("whats_on", "{\"channel_id\":" + std::to_string(bbc) + "}");
            expect(!r.err && r.body["programmes"].size() > 0 && !r.body.has("note"),
                   "whats_on: a current schedule carries no note");
            r = call("search_guide", R"({"query":"no such show"})");
            expect(!r.err && r.body["programmes"].size() == 0 && !r.body.has("note"),
                   "search_guide: nothing found in a current guide carries no note");
            // A channel whose tvg-id names its feed ("CNN.us@SD") has cnn.us's listings — as the TV Guide and
            // search_guide match ids. whats_on's own query is exact (BACKLOG), but its note must not then claim
            // "no listings for this channel" while the guide holds them.
            mdb.bulkInsertChannels(mpid, {pc(L"Feed Test", L"Feeds", L"CNN.us@SD", -1, L"http://prov.example/live/USERX/SECRETPW/104.ts")},
                                   1000);
            const long long feed = findId(mdb.channelsByPlaylist(mpid), L"Feed Test");
            r = call("whats_on", "{\"channel_id\":" + std::to_string(feed) + "}");
            expect(!r.err && !r.body.has("note"),
                   "whats_on: a feed-suffixed, differently-cased tvg-id is matched as the TV Guide matches it — no "
                   "\"no listings\" note while its listings run");
            app.fixedNow = now + 3600;  // CNN's listings ended at now+3540, BBC's run to now+9000
            r = call("whats_on", "{\"channel_id\":" + std::to_string(cnn) + "}");
            expect(!r.err && r.body["programmes"].size() == 0 &&
                       r.body["note"].asString().find("this channel ran out at " + formatLocalTime(now + 3540)) !=
                           std::string::npos,
                   "whats_on: a channel whose own listings ended says when, the guide still current");
            r = call("whats_on", "{\"channel_id\":" + std::to_string(feed) + "}");
            expect(!r.err && r.body["note"].asString().find("this channel ran out") != std::string::npos,
                   "whats_on: ... and so does the feed-suffixed channel, whose listings are cnn.us's");
            app.fixedNow = now + 20000;  // past everything the guide holds
            r = call("whats_on", "{\"channel_id\":" + std::to_string(bbc) + "}");
            expect(!r.err && r.body["programmes"].size() == 0 &&
                       r.body["note"].asString().find("guide data ran out at " + formatLocalTime(now + 9000)) !=
                           std::string::npos &&
                       r.body["note"].asString().find("Refresh Guide") != std::string::npos,
                   "whats_on: a lapsed guide says when it ran out and how the user refreshes it");
            r = call("search_guide", R"({"query":"eastend"})");
            expect(!r.err && r.body["programmes"].size() == 0 &&
                       r.body["note"].asString().find("guide data ran out") != std::string::npos,
                   "search_guide: a lapsed guide says so instead of an unexplained empty result");
            app.fixedNow = now;
            // A playlist with no guide at all: whats_on points at Set Guide URL (a refresh has nothing to fetch).
            {
                const long long bare = mdb.addPlaylist(L"Bare", L"http://bare.example/list.m3u", true, 1000);
                mdb.bulkInsertChannels(bare, {pc(L"Bare One", L"Bare", L"bare1.uk", -1, L"http://bare.example/1.ts")}, 1000);
                const long long bare1 = findId(mdb.channelsByPlaylist(bare), L"Bare One");
                r = call("whats_on", "{\"channel_id\":" + std::to_string(bare1) + "}");
                expect(!r.err && r.body["note"].asString().find("No TV guide data is loaded") != std::string::npos &&
                           r.body["note"].asString().find("Set Guide URL") != std::string::npos,
                       "whats_on: a playlist with no guide says none is loaded, and how the user adds one");
                mdb.deletePlaylist(bare);
            }

            r = call("set_favourite", "{\"channel_id\":" + std::to_string(cnn) + ",\"favourite\":true}");
            expect(!r.err && r.body["channel"]["favourite"].asBool() && app.favChanged == 1,
                   "set_favourite: stars the channel and tells the app");
            r = call("search_channels", R"({"favourites_only":true})");
            expect(!r.err && r.body["channels"].size() == 1 && r.body["channels"][0]["id"].asInt64() == cnn,
                   "search_channels: favourites_only");

            r = call("set_audio", R"({"volume":150})");
            expect(!r.err && app.st.volume == 100, "set_audio: volume clamped to 100");
            r = call("set_audio", R"({"muted":true})");
            expect(!r.err && r.body["muted"].asBool(), "set_audio: mute");
            r = call("set_view", R"({"layout":"split","fullscreen":true})");
            expect(!r.err && r.body["panes"].asInt() == 4 && app.st.fullscreen, "set_view: split + full screen");
            r = call("set_view", R"({"layout":"tiles"})");
            expect(r.err, "set_view: an unknown layout is refused");
            r = call("play_channel", "{\"channel_id\":" + std::to_string(cnn) + ",\"pane\":3}");
            expect(!r.err && app.log.back() == "play " + std::to_string(cnn) + " @3", "play_channel: into pane 3 of the split");

            r = call("set_recording", R"({"recording":true,"pane":2})");
            expect(r.err && r.text == "Nothing is playing in that pane.", "set_recording: the app's refusal reaches the agent");
            r = call("set_recording", R"({"recording":true})");
            expect(!r.err && r.body["recording"].asBool() && !r.body["file"].asString().empty(),
                   "set_recording: starts on the active pane and reports the file");

            const std::string at20 = formatLocalTime(now + 1200), at50 = formatLocalTime(now + 3000);
            r = call("schedule_recording", "{\"channel_id\":" + std::to_string(bbc) + ",\"start\":\"" + at20 +
                                               "\",\"end\":\"" + at50 + "\",\"title\":\"EastEnders\"}");
            const auto scheds = mdb.listSchedules();
            expect(!r.err && r.body["scheduled"]["id"].asInt64() > 0 && app.schedChanged == 1 && scheds.size() == 1 &&
                       scheds[0].streamUrl == L"http://prov.example/live/USERX/SECRETPW/101.ts" &&
                       scheds[0].mux == L"mp4" && scheds[0].startUtc == now + 1200 && r.body["warning"].isNull(),
                   "schedule_recording: queued with the captured stream and the user's format; scheduler poked");
            r = call("schedule_recording", "{\"channel_id\":" + std::to_string(cnn) + ",\"start\":\"" + at20 +
                                               "\",\"end\":\"" + at50 + "\"}");
            expect(!r.err && !r.body["warning"].asString().empty(), "schedule_recording: an overlap is warned about");
            r = call("schedule_recording", "{\"channel_id\":" + std::to_string(bbc) + ",\"start\":\"" + at50 +
                                               "\",\"end\":\"" + at20 + "\"}");
            expect(r.err, "schedule_recording: end before start refused");
            r = call("schedule_recording", "{\"channel_id\":" + std::to_string(bbc) +
                                               ",\"start\":\"2020-01-01T10:00Z\",\"end\":\"2020-01-01T11:00Z\"}");
            expect(r.err && mdb.listSchedules().size() == 2, "schedule_recording: the past refused, nothing written");

            r = call("add_series_rule", "{\"channel_id\":" + std::to_string(kids) + ",\"title\":\"Toons\"}");
            expect(r.err, "add_series_rule: a channel without guide data is refused");
            r = call("add_series_rule", "{\"channel_id\":" + std::to_string(bbc) + ",\"title\":\"EastEnders\"}");
            expect(!r.err && r.body["recordings_queued"].asInt() == 3 && app.rulesExpanded == 1 && mdb.listRules().size() == 1,
                   "add_series_rule: saved, expanded at once, count reported");

            r = call("list_recordings", "{}");
            expect(!r.err && r.body["recordings"].size() == 2 && r.body["series_rules"].size() == 1,
                   "list_recordings: the queue and the rules");
            r = call("list_playlists", "{}");
            expect(!r.err && r.body["playlists"].size() == 1 && r.body["playlists"][0]["has_guide"].asBool(),
                   "list_playlists");
            // 🔒 A playlist Windows named after its URL before 0.2.22 ("get.php?username=…&password=…") is listed
            // without the query; a login left in any name is masked; a name the user gave keeps its "?".
            {
                const long long leaky = mdb.addPlaylist(
                    L"get.php?username=USERX1&password=SECRETPW1&type=m3u_plus",
                    L"http://prov1.example:8080/get.php?username=USERX1&password=SECRETPW1&type=m3u_plus", true, 1000);
                const long long named = mdb.addPlaylist(
                    L"Kids? USERX1", L"http://kids.example/list.m3u?username=USERX1&password=SECRETPW1", true, 1000);
                const long long plain = mdb.addPlaylist(L"What's on?", L"http://other.example/tv.m3u", true, 1000);
                // A login as the URL's last segment; a short user:pass@ copied into the name; a guide link's login.
                const long long pathy = mdb.addPlaylist(L"PASSWD9", L"http://pathhost.example/playlist/USERX3/PASSWD9", true, 1000);
                const long long shorty = mdb.addPlaylist(L"ab:cd@shorthost.example", L"http://ab:cd@shorthost.example/", true, 1000);
                const long long guidey = mdb.addPlaylist(L"Guide USERX4", L"http://g.example/list.m3u", true, 1000,
                                                         L"http://g.example/xmltv.php?username=USERX4&password=PASSWD4");
                const long long endpoint = mdb.addPlaylist(L"m3u_plus", L"http://e.example/get/USERX5/PASSWD5/m3u_plus", true, 1000);
                r = call("list_playlists", "{}");
                std::map<long long, std::string> got;
                for (size_t i = 0; !r.err && i < r.body["playlists"].size(); ++i)
                    got[r.body["playlists"][i]["id"].asInt64()] = r.body["playlists"][i]["name"].asString();
                bool clean = !r.err;
                for (const char* secret : {"USERX1", "SECRETPW1", "USERX3", "PASSWD9", "ab:cd", "USERX4", "PASSWD4", "USERX5", "PASSWD5"})
                    clean = clean && r.text.find(secret) == std::string::npos;
                expect(clean && got[leaky] == "prov1.example:8080" && got[named] == "Kids? ***" &&
                           got[plain] == "What's on?" && got[pathy] == "pathhost.example" &&
                           got[shorty] == "shorthost.example" && got[guidey] == "Guide ***" && got[endpoint] == "m3u_plus",
                       "list_playlists: a name holding the URL's query, a script or a bare path segment becomes the host; "
                       "a user:pass@ is removed and a login in any name masked; a user's name is kept (got \"" +
                           got[leaky] + "\", \"" + got[named] + "\", \"" + got[plain] + "\", \"" + got[pathy] + "\", \"" +
                           got[shorty] + "\", \"" + got[guidey] + "\", \"" + got[endpoint] + "\")");
                for (const long long id : {leaky, named, plain, pathy, shorty, guidey, endpoint}) mdb.deletePlaylist(id);
            }
            {
                using rabbitears::playlistNameFromSource;
                const bool names =
                    playlistNameFromSource(L"http://h.example:8080/get.php?username=USERX2&password=SECRETPW2&type=m3u_plus", true) == L"h.example:8080" &&
                    playlistNameFromSource(L"http://h.example/Panel/GET.PHP", true) == L"h.example" &&
                    playlistNameFromSource(L"http://USERX2:SECRETPW2@h.example:8080/?type=m3u", true) == L"h.example:8080" &&
                    playlistNameFromSource(L"http://USERX2:SECRETPW2@h.example", true) == L"h.example" &&
                    playlistNameFromSource(L"http://h.example/lists/tv.m3u#top", true) == L"tv.m3u" &&
                    playlistNameFromSource(L"http://h.example/lists/", true) == L"h.example" &&
                    playlistNameFromSource(L"http://", true) == L"Playlist" &&
                    playlistNameFromSource(L"C:\\Users\\x\\My TV.m3u", false) == L"My TV.m3u" &&
                    playlistNameFromSource(L"D:/tv/a?b.m3u", false) == L"a?b.m3u";
                expect(names, "playlist names from a URL: the path's last segment, never the query or a user:password@ "
                              "(the host when there is no segment, or it is a .php script); from a file: its name");
            }
            r = call("list_groups", R"({"query":"kid"})");
            expect(!r.err && r.body["groups"].size() == 1 && r.body["groups"][0].asString() == "Kids", "list_groups: filtered");
            r = call("stop_playback", R"({"pane":3})");
            expect(!r.err && app.log.back() == "stop @3", "stop_playback: the given pane");
            r = call("no_such_tool", "{}");
            expect(r.err, "callTool: an unknown name is a tool error");

            // Windows' two AppControl hooks: the note when the app can wake to record, and a refused layout.
            const std::string closedNote = "only while RabbitEars is open and the computer is awake";
            r = call("schedule_recording", "{\"channel_id\":" + std::to_string(bbc) + ",\"start\":\"" +
                                               formatLocalTime(now + 4000) + "\",\"end\":\"" + formatLocalTime(now + 9000) +
                                               "\"}");
            const bool closedSays = !r.err && r.body["note"].asString().find(closedNote) != std::string::npos;
            app.wake = true;
            r = call("schedule_recording", "{\"channel_id\":" + std::to_string(cnn) + ",\"start\":\"" +
                                               formatLocalTime(now + 9000) + "\",\"end\":\"" + formatLocalTime(now + 9600) +
                                               "\"}");
            const std::string wakeNote = r.err ? std::string() : r.body["note"].asString();
            r = call("add_series_rule", "{\"channel_id\":" + std::to_string(bbc) + ",\"title\":\"Film Night\"}");
            const std::string ruleNote = r.err ? std::string() : r.body["note"].asString();
            expect(closedSays && wakeNote.find("Windows wakes the PC") != std::string::npos &&
                       wakeNote.find(closedNote) == std::string::npos &&
                       ruleNote.find("Windows wakes the PC") != std::string::npos &&
                       ruleNote.find("New airings are queued") != std::string::npos,
                   "schedule_recording / add_series_rule: the note says Windows wakes the PC when the app can "
                   "(canWakeToRecord), and 'only while open and awake' when it can't");
            app.wake = false;
            app.layoutRefusal = "Switching the layout would stop a recording.";
            r = call("set_view", R"({"layout":"single","fullscreen":false})");
            const bool refused = r.err && r.text == app.layoutRefusal;
            const bool unchanged = app.st.layout == ViewLayout::Split && app.st.fullscreen;
            app.layoutRefusal.clear();
            expect(refused && unchanged,
                   "set_view: a layout the app refuses (layoutBlocked) is an error, and nothing - not even full "
                   "screen - changes");

            // 🔒 The point of writeChannel's allow-list: 25-odd tool results, and no URL or login in any.
            expect(allOutput.find("SECRETPW") == std::string::npos && allOutput.find("USERX") == std::string::npos &&
                       allOutput.find("prov.example") == std::string::npos && allOutput.find("http") == std::string::npos,
                   "🔒 no tool output carries a stream, playlist, logo or guide URL, or the login inside one");

            app.db = nullptr;
            r = call("search_channels", R"({"query":"bbc"})");
            expect(r.err && r.text.find("database") != std::string::npos, "no database: a readable tool error, not a crash");
            mdb.close();
            std::filesystem::remove_all(mdir, mec);
        }

        // The app's named pipe (Win32/platform/McpPipe), over a real pipe: framing, order, who may connect,
        // refusing to share a live name, and cleanup. (Replaces mac's McpListener block.)
        {
            using namespace rabbitears::mcppipe;
            const std::wstring sid = currentUserSid();
            expect(!sid.empty() && sid.rfind(L"S-1-", 0) == 0, "McpPipe: the current user's SID reads as S-1-…");
            const std::wstring n1 = pipeNameFor(L"C:\\Users\\Someone\\AppData\\Local\\RabbitEars\\");
            expect(n1 == pipeNameFor(L"c:/users/someone/appdata/local/rabbitears") &&
                       n1 != pipeNameFor(L"C:\\Users\\Someone\\AppData\\Local\\RabbitEarsDev") &&
                       n1.rfind(L"\\\\.\\pipe\\RabbitEars-mcp-" + sid + L"-", 0) == 0 &&
                       n1.size() == std::wstring(L"\\\\.\\pipe\\RabbitEars-mcp-").size() + sid.size() + 9,
                   "McpPipe: the name is per user and per data folder (case, slashes and a trailing slash ignored)");
            expect(processIsCurrentUser(GetCurrentProcessId()) && !processIsCurrentUser(4),
                   "McpPipe: this process is the current user's; System (pid 4) is refused (its token can't be read)");
            // The comparison itself, against another account's SID (no other account's process is readable
            // here, so this is the only way to see it say no for a real reason).
            PSID system = nullptr, mine = nullptr;
            const bool sids = ConvertStringSidToSidW(L"S-1-5-18", &system) && ConvertStringSidToSidW(sid.c_str(), &mine);
            const bool sameUserCheck = sids && isCurrentUserSid(mine) && !isCurrentUserSid(system) && !isCurrentUserSid(nullptr);
            if (system) LocalFree(system);
            if (mine) LocalFree(mine);
            expect(sameUserCheck, "McpPipe: the same-user check says yes to our SID, no to SYSTEM's (S-1-5-18) and to none");

            // The integrity check against a real Low-integrity process: this process's own token lowered to Low,
            // started suspended (cmd.exe never runs a line) and ended at once.
            bool lowStarted = false, lowRefused = false;
            DWORD lowErr = 0;
            {
                HANDLE tok = nullptr, low = nullptr;
                PSID lowSid = nullptr;
                if (OpenProcessToken(GetCurrentProcess(),
                                     TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ASSIGN_PRIMARY, &tok) &&
                    DuplicateTokenEx(tok, 0, nullptr, SecurityImpersonation, TokenPrimary, &low) &&
                    ConvertStringSidToSidW(L"S-1-16-4096", &lowSid)) {
                    TOKEN_MANDATORY_LABEL tml{};
                    tml.Label.Attributes = SE_GROUP_INTEGRITY;
                    tml.Label.Sid = lowSid;
                    wchar_t cmdLine[] = L"cmd.exe /c exit";
                    STARTUPINFOW si{};
                    si.cb = sizeof si;
                    PROCESS_INFORMATION pi{};
                    if (SetTokenInformation(low, TokenIntegrityLevel, &tml, sizeof tml + GetLengthSid(lowSid)) &&
                        CreateProcessAsUserW(low, nullptr, cmdLine, nullptr, nullptr, FALSE,
                                             CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                        lowStarted = true;
                        lowRefused = !processAtLeastOurIntegrity(pi.dwProcessId) &&
                                     processIntegrityLevel(pi.dwProcessId) == SECURITY_MANDATORY_LOW_RID;
                        TerminateProcess(pi.hProcess, 0);  // the test's own suspended child
                        WaitForSingleObject(pi.hProcess, 5000);
                        CloseHandle(pi.hThread);
                        CloseHandle(pi.hProcess);
                    } else {
                        lowErr = GetLastError();
                    }
                } else {
                    lowErr = GetLastError();
                }
                if (lowSid) LocalFree(lowSid);
                if (low) CloseHandle(low);
                if (tok) CloseHandle(tok);
            }
            const bool selfIntegrity = processAtLeastOurIntegrity(GetCurrentProcessId()) &&
                                       processIntegrityLevel(GetCurrentProcessId()) >= SECURITY_MANDATORY_MEDIUM_RID;
            expect(selfIntegrity && lowStarted && lowRefused,
                   "McpPipe: the integrity check trusts this process and refuses a process it reads as Low (" +
                       (lowStarted ? std::string("child started") : "no Low child: error " + std::to_string(lowErr)) + ")");

            // A name of its own (never the running app's): this process's id as the "data folder".
            const std::wstring pname = pipeNameFor(L"C:\\rabbitears-selftest-pipe\\" + std::to_wstring(GetCurrentProcessId()));
            mcppipe::Server srv;
            std::mutex nm;
            std::condition_variable ncv;
            int notified = 0;
            int notifyCalls = 0;      // every call, failed ones included
            bool failNotify = false;  // the next call reports failure (a refused PostMessage)
            std::string serr;
            const bool started = srv.start(pname, [&] {
                std::lock_guard<std::mutex> lk(nm);
                ++notifyCalls;
                if (failNotify) {
                    failNotify = false;
                    return false;
                }
                ++notified;
                ncv.notify_all();
                return true;
            }, &serr);
            expect(started, "McpPipe: the server starts" + (serr.empty() ? std::string() : " (" + serr + ")"));
            mcppipe::Server second;
            std::string serr2;
            const bool secondStarted = second.start(pname, nullptr, &serr2);
            expect(started && !secondStarted && serr2.find("another process") != std::string::npos,
                   "McpPipe: a second server will not share a live name (FILE_FLAG_FIRST_PIPE_INSTANCE)");

            std::string why;
            DWORD le = 0;
            const HANDLE cl = mcppipe::connect(pname, 2000, &why, &le);
            expect(cl != INVALID_HANDLE_VALUE, "McpPipe: a same-user client connects and accepts the server" +
                                                   (why.empty() ? std::string() : " (" + why + ")"));
            // The pipe's DACL: one ACE, granting the current user.
            bool onlyUser = false;
            PACL dacl = nullptr;
            PSECURITY_DESCRIPTOR psd = nullptr;
            if (cl != INVALID_HANDLE_VALUE &&
                GetSecurityInfo(cl, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr,
                                &psd) == ERROR_SUCCESS && dacl) {
                ACL_SIZE_INFORMATION asi{};
                void* ace = nullptr;
                if (GetAclInformation(dacl, &asi, sizeof asi, AclSizeInformation) && asi.AceCount == 1 &&
                    GetAce(dacl, 0, &ace) &&
                    static_cast<ACE_HEADER*>(ace)->AceType == ACCESS_ALLOWED_ACE_TYPE) {
                    LPWSTR s = nullptr;
                    if (ConvertSidToStringSidW(&static_cast<ACCESS_ALLOWED_ACE*>(ace)->SidStart, &s)) {
                        onlyUser = sid == s;
                        LocalFree(s);
                    }
                }
                LocalFree(psd);
            }
            expect(onlyUser, "McpPipe: the pipe's DACL grants the current user and nobody else");

            auto pipeWrite = [](HANDLE h, const std::string& data) {
                OVERLAPPED ov{};
                ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                DWORD n = 0;
                bool ok = false;
                // Wait only for a write that STARTED: one refused at once (the server has gone) never signals.
                if (WriteFile(h, data.data(), (DWORD)data.size(), nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
                    if (WaitForSingleObject(ov.hEvent, 5000) == WAIT_OBJECT_0) {
                        ok = GetOverlappedResult(h, &ov, &n, FALSE) && n == data.size();
                    } else {
                        CancelIoEx(h, &ov);
                        GetOverlappedResult(h, &ov, &n, TRUE);
                    }
                }
                CloseHandle(ov.hEvent);
                return ok;
            };
            auto pipeRead = [](HANDLE h, std::string& to, DWORD waitMs) {  // what arrives within waitMs
                char b[4096];
                OVERLAPPED ov{};
                ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                DWORD n = 0;
                bool ok = false;
                if (ReadFile(h, b, sizeof b, nullptr, &ov) || GetLastError() == ERROR_IO_PENDING) {
                    if (WaitForSingleObject(ov.hEvent, waitMs) == WAIT_OBJECT_0) {
                        ok = GetOverlappedResult(h, &ov, &n, FALSE) != 0;
                    } else {
                        CancelIoEx(h, &ov);
                        ok = GetOverlappedResult(h, &ov, &n, TRUE) != 0;  // it may have completed meanwhile
                    }
                }
                CloseHandle(ov.hEvent);
                if (ok) to.append(b, n);
            };
            mcp::Server ms(toolSpecs(), [](const std::string&, const JsonValue&) { return toolResult("{}"); },
                           serverInfo("t"));
            // Two requests in ONE write, a notification and a blank line between them — framing is by newline only.
            const std::string req = R"({"jsonrpc":"2.0","id":1,"method":"ping"})" "\n"
                                    R"({"jsonrpc":"2.0","method":"notifications/initialized"})" "\r\n"
                                    "  \r\n"
                                    R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"get_status"}})" "\n";
            const bool sent = cl != INVALID_HANDLE_VALUE && pipeWrite(cl, req);
            std::string got;
            int drains = 0;
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (sent && std::count(got.begin(), got.end(), '\n') < 2 && std::chrono::steady_clock::now() < until) {
                {
                    std::unique_lock<std::mutex> lk(nm);
                    ncv.wait_for(lk, std::chrono::milliseconds(50), [&] { return notified > 0; });
                    notified = 0;
                }
                srv.drain([&](const std::string& line) {
                    ++drains;
                    return ms.handle(line);
                });
                pipeRead(cl, got, 50);
            }
            JsonValue l1, l2;
            const size_t nl = got.find('\n');
            const bool two = nl != std::string::npos && parseJson(got.substr(0, nl), l1) &&
                             parseJson(got.substr(nl + 1, got.find('\n', nl + 1) - nl - 1), l2);
            expect(sent && two && l1["id"].asInt() == 1 && l1["result"].isObject() && l2["id"].asInt() == 2 &&
                       l2["result"]["content"].isArray() && drains == 3 &&
                       std::count(got.begin(), got.end(), '\n') == 2,
                   "McpPipe: two requests in one write -> two replies, in order; the notification is handled but "
                   "gets none; the blank line is skipped (got " + std::to_string(drains) + " lines)");

            // Replies that QUEUE still leave in request order. 20 tools/list replies are several times the pipe's
            // 64 KiB buffer, and the client reads nothing until all 20 are handled: the writer stalls on the full
            // buffer and the rest wait in the connection's queue, which a one-at-a-time exchange never exercises.
            constexpr int kBurst = 20;
            std::string burst;
            for (int i = 1; i <= kBurst; ++i)
                burst += R"({"jsonrpc":"2.0","id":)" + std::to_string(100 + i) + R"(,"method":"tools/list"})" "\n";
            const bool burstSent = cl != INVALID_HANDLE_VALUE && pipeWrite(cl, burst);
            int handled = 0;
            const auto burstUntil = std::chrono::steady_clock::now() + std::chrono::seconds(4);
            while (burstSent && handled < kBurst && std::chrono::steady_clock::now() < burstUntil) {
                {
                    std::unique_lock<std::mutex> lk(nm);
                    ncv.wait_for(lk, std::chrono::milliseconds(50), [&] { return notified > 0; });
                    notified = 0;
                }
                srv.drain([&](const std::string& line) {
                    ++handled;
                    return ms.handle(line);
                });
            }
            std::string all;
            const auto readUntil = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (burstSent && std::count(all.begin(), all.end(), '\n') < kBurst &&
                   std::chrono::steady_clock::now() < readUntil)
                pipeRead(cl, all, 100);
            std::vector<int> ids;
            for (size_t at = 0, nl2; (nl2 = all.find('\n', at)) != std::string::npos; at = nl2 + 1) {
                JsonValue r;
                ids.push_back(parseJson(all.substr(at, nl2 - at), r) ? static_cast<int>(r["id"].asInt()) : -1);
            }
            bool inOrder = burstSent && handled == kBurst && ids.size() == static_cast<size_t>(kBurst) &&
                           all.size() > 2 * 64 * 1024;
            for (size_t i = 0; inOrder && i < ids.size(); ++i) inOrder = ids[i] == 101 + static_cast<int>(i);
            const std::string burstState = std::to_string(handled) + " handled, " + std::to_string(ids.size()) +
                                           " replies, " + std::to_string(all.size() / 1024) + " KiB";
            expect(inOrder, "McpPipe: 20 replies that back up behind a full pipe still leave in request order (" +
                                burstState + ")");

            // A wake-up that failed is tried again with the next line: neither line waits for good.
            {
                {
                    std::lock_guard<std::mutex> lk(nm);
                    failNotify = true;
                    notified = 0;
                    notifyCalls = 0;
                }
                const bool aSent = cl != INVALID_HANDLE_VALUE && pipeWrite(cl, R"({"jsonrpc":"2.0","id":301,"method":"ping"})" "\n");
                for (int i = 0; i < 100; ++i) {  // until the failed wake-up has happened
                    {
                        std::lock_guard<std::mutex> lk(nm);
                        if (notifyCalls >= 1) break;
                    }
                    Sleep(10);
                }
                const bool bSent = aSent && pipeWrite(cl, R"({"jsonrpc":"2.0","id":302,"method":"ping"})" "\n");
                bool woke = false;
                {
                    std::unique_lock<std::mutex> lk(nm);
                    woke = ncv.wait_for(lk, std::chrono::seconds(2), [&] { return notified > 0; });
                }
                int handledAB = 0;
                srv.drain([&](const std::string& line) {
                    ++handledAB;
                    return ms.handle(line);
                });
                std::string ab;
                const auto abUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (bSent && std::count(ab.begin(), ab.end(), '\n') < 2 && std::chrono::steady_clock::now() < abUntil)
                    pipeRead(cl, ab, 100);
                int calls = 0;
                {
                    std::lock_guard<std::mutex> lk(nm);
                    calls = notifyCalls;
                }
                expect(bSent && woke && handledAB == 2 && std::count(ab.begin(), ab.end(), '\n') == 2,
                       "McpPipe: a wake-up that failed is tried again with the next line (" + std::to_string(calls) +
                           " notify calls, " + std::to_string(handledAB) + " lines handled)");
            }

            // A drain that a throw ends with lines still waiting announces them again: they are not stranded.
            {
                const std::string pair = std::string(R"({"jsonrpc":"2.0","id":401,"method":"ping"})") + "\n" +
                                        R"({"jsonrpc":"2.0","id":402,"method":"ping"})" + "\n";
                {
                    std::lock_guard<std::mutex> lk(nm);
                    notified = 0;  // a wake-up left from an earlier check must not stand in for these
                }
                const bool sent2 = cl != INVALID_HANDLE_VALUE && pipeWrite(cl, pair);
                // Both lines in before the drain: the first wake-up, then a moment for the second line.
                {
                    std::unique_lock<std::mutex> lk(nm);
                    ncv.wait_for(lk, std::chrono::seconds(2), [&] { return notified > 0; });
                    notified = 0;
                }
                Sleep(100);
                bool threw = false;
                try {
                    srv.drain([&](const std::string&) -> std::string { throw std::runtime_error("handler failed"); });
                } catch (const std::runtime_error&) {
                    threw = true;
                }
                bool again = false;
                {
                    std::unique_lock<std::mutex> lk(nm);
                    again = ncv.wait_for(lk, std::chrono::seconds(1), [&] { return notified > 0; });
                    notified = 0;
                }
                int after = 0;
                srv.drain([&](const std::string& line) {
                    ++after;
                    return ms.handle(line);
                });
                std::string pong;
                const auto pUntil = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (after == 1 && pong.find('\n') == std::string::npos && std::chrono::steady_clock::now() < pUntil)
                    pipeRead(cl, pong, 100);
                expect(sent2 && threw && again && after == 1 && pong.find("402") != std::string::npos,
                       "McpPipe: a drain a throw ends announces the line still waiting, and the next drain runs it");
            }

            // A throw on the LAST waiting line leaves nothing to announce — and must not leave the queue marked as
            // announced: the next line still wakes the app.
            {
                {
                    std::lock_guard<std::mutex> lk(nm);
                    notified = 0;
                }
                const bool s1 = cl != INVALID_HANDLE_VALUE && pipeWrite(cl, R"({"jsonrpc":"2.0","id":501,"method":"ping"})" "\n");
                bool w1 = false;
                {
                    std::unique_lock<std::mutex> lk(nm);
                    w1 = ncv.wait_for(lk, std::chrono::seconds(2), [&] { return notified > 0; });
                    notified = 0;
                }
                bool threw1 = false;
                try {
                    srv.drain([&](const std::string&) -> std::string { throw std::runtime_error("handler failed"); });
                } catch (const std::runtime_error&) {
                    threw1 = true;
                }
                const bool s2 = s1 && pipeWrite(cl, R"({"jsonrpc":"2.0","id":502,"method":"ping"})" "\n");
                bool w2 = false;
                {
                    std::unique_lock<std::mutex> lk(nm);
                    w2 = ncv.wait_for(lk, std::chrono::seconds(2), [&] { return notified > 0; });
                    notified = 0;
                }
                int ran = 0;
                srv.drain([&](const std::string& line) {
                    ++ran;
                    return ms.handle(line);
                });
                std::string pong2;
                const auto p2Until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (ran == 1 && pong2.find('\n') == std::string::npos && std::chrono::steady_clock::now() < p2Until)
                    pipeRead(cl, pong2, 100);
                expect(s2 && w1 && threw1 && w2 && ran == 1 && pong2.find("502") != std::string::npos,
                       "McpPipe: a throw on the last waiting line leaves the next line able to wake the app");
            }

            // A line over 1 MiB without a newline costs the client its connection.
            bool dropped = false;
            DWORD dropErr = 0;
            if (cl != INVALID_HANDLE_VALUE) {
                const std::string chunk(64 * 1024, 'x');
                for (int i = 0; i < 20 && pipeWrite(cl, chunk); ++i) {}
                const auto until2 = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                while (!dropped && std::chrono::steady_clock::now() < until2) {
                    DWORD avail = 0;
                    if (!PeekNamedPipe(cl, nullptr, 0, nullptr, &avail, nullptr)) {
                        dropErr = GetLastError();  // the server's DisconnectNamedPipe: NOT_CONNECTED (or BROKEN_PIPE)
                        dropped = dropErr == ERROR_PIPE_NOT_CONNECTED || dropErr == ERROR_BROKEN_PIPE;
                        break;
                    }
                    Sleep(20);
                }
                CloseHandle(cl);
            }
            expect(dropped, "McpPipe: a line over 1 MiB drops the connection (client error " + std::to_string(dropErr) + ")");

            // stop() never waits on a client: one that is connected and idle, and one whose replies have backed up
            // (its writer stalled on a full pipe, within the 5 s it would wait for the client to read).
            double stopSecs = -1;
            bool stalled = false;
            {
                const HANDLE idle = mcppipe::connect(pname, 2000, &why, &le);
                const HANDLE slow = mcppipe::connect(pname, 2000, &why, &le);
                if (idle != INVALID_HANDLE_VALUE && slow != INVALID_HANDLE_VALUE && pipeWrite(slow, burst)) {
                    int drained = 0;
                    const auto sUntil = std::chrono::steady_clock::now() + std::chrono::seconds(4);
                    while (drained < kBurst && std::chrono::steady_clock::now() < sUntil) {
                        {
                            std::unique_lock<std::mutex> lk(nm);
                            ncv.wait_for(lk, std::chrono::milliseconds(50), [&] { return notified > 0; });
                            notified = 0;
                        }
                        srv.drain([&](const std::string& line) {
                            ++drained;
                            return ms.handle(line);
                        });
                    }
                    stalled = drained == kBurst;
                    Sleep(200);  // the writer is in its wait now: the pipe holds 64 KiB of ~200
                    const auto t0 = std::chrono::steady_clock::now();
                    srv.stop();
                    stopSecs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                }
                if (idle != INVALID_HANDLE_VALUE) CloseHandle(idle);
                if (slow != INVALID_HANDLE_VALUE) CloseHandle(slow);
            }
            char stopBuf[48];
            std::snprintf(stopBuf, sizeof stopBuf, "%.2f s", stopSecs);
            expect(stalled && stopSecs >= 0 && stopSecs < 2.0,
                   std::string("McpPipe: stop() returns at once with an idle client and a stalled writer connected (") +
                       stopBuf + ")");
            srv.stop();  // a no-op now: the check above stopped it
            const HANDLE after = mcppipe::connect(pname, 0, &why, &le);
            if (after != INVALID_HANDLE_VALUE) CloseHandle(after);
            const bool gone = after == INVALID_HANDLE_VALUE && le == ERROR_FILE_NOT_FOUND;
            std::string serr3;
            const bool again = second.start(pname, nullptr, &serr3);
            second.stop();
            expect(gone && again && !srv.running(), "McpPipe: stop() removes the pipe, and the name can be taken again");
        }
    }

    out("== i18n string catalog (all shipped languages) ==\n");
    {
        using namespace i18n;
        StringId missing = StringId::Count;
        expect(catalogIsComplete(&missing),
               "every StringId is non-empty in every shipped language");
        // Placeholder parity: every language must carry the same number of {n}/%d/%s tokens per key
        // as English, or trf()/swprintf break at runtime (a translator dropping a {0} or %d). The
        // completeness check above already spans ALL languages; list each non-reference language here
        // so its placeholder parity + a distinct-translation spot-check run too (add one when wiring
        // a new language).
        struct LangCase { Lang lang; const char* name; };
        const LangCase others[] = {{Lang::Ja, "ja"}, {Lang::ZhHant, "zh-Hant"}, {Lang::ZhHK, "zh-HK"}};
        for (const LangCase& lc : others) {
            int mismatches = 0;
            StringId firstBad = StringId::Count;
            for (int k = 0; k < static_cast<int>(StringId::Count); ++k) {
                const StringId id = static_cast<StringId>(k);
                if (placeholderCount(id, Lang::En) != placeholderCount(id, lc.lang)) {
                    if (mismatches++ == 0) firstBad = id;
                }
            }
            expect(mismatches == 0,
                   std::string("placeholder tokens match between en and ") + lc.name + " for every key");
            if (mismatches) out("  first parity mismatch at StringId #" +
                                std::to_string(static_cast<int>(firstBad)) + "\n");
            // The catalog is a fixed-size array indexed by the enum, so a real lookup must be non-null
            // and this language's text must actually differ from English for a translated key.
            expect(std::string(trU8(StringId::ButtonCancel, Lang::En)) !=
                       std::string(trU8(StringId::ButtonCancel, lc.lang)),
                   std::string("en and ") + lc.name + " differ for a translated key (Cancel)");
        }
        // Active-language selection must actually switch the returned bytes.
        setActiveLang(Lang::Ja);
        expect(trU8(StringId::ButtonCancel) != nullptr && trU8(StringId::ButtonCancel)[0] != '\0',
               "active-language lookup returns a real string");
        setActiveLang(Lang::En);  // leave the process back on English for any later test
    }

    out("\n== JSON reader (Xtream player_api) ==\n");
    {
        // The tolerance below is not "being nice to bad input" — it is the documented shape
        // of real Xtream panels, which quote numbers inconsistently, omit fields, and answer
        // with a season-keyed MAP where an array would be natural. A strict reader would
        // hard-fail on providers we cannot test against.
        JsonValue v;
        std::string jerr;

        {   // numbers-as-strings, the flagged provider risk, read transparently either way
            const std::string j =
                "{\"a\":1234,\"b\":\"1234\",\"c\":\"7.8\",\"d\":7.8,\"e\":\"\",\"f\":null,"
                "\"g\":\"abc\",\"h\":\"8.8 / 10\"}";
            expect(parseJson(j, v, &jerr), "json: mixed-typing fixture parses (" + jerr + ")");
            expect(v["a"].asInt64() == 1234 && v["b"].asInt64() == 1234,
                   "json: an int reads the same quoted or bare");
            expect(v["c"].asDouble() > 7.79 && v["c"].asDouble() < 7.81,
                   "json: a quoted float reads as a number");
            expect(v["c"].asInt64() == 7, "json: a quoted float truncates to int like a bare one");
            expect(v["b"].isNumericString() && !v["a"].isNumericString(),
                   "json: isNumericString distinguishes the two spellings");
            expect(v["g"].asInt64(-1) == -1 && v["h"].asInt64(-1) == -1,
                   "json: a non-numeric string does NOT masquerade as a number");
            expect(v["e"].asString().empty() && v["f"].isNull(),
                   "json: empty string and null are distinct and both readable");
            expect(v["nope"].isNull() && v["nope"]["deeper"].isNull(),
                   "json: a missing key chains safely instead of faulting");
            expect(v["a"].asString() == "1234",
                   "json: a number renders from its ORIGINAL token, not a reformatted double");
        }
        {   // Numeric overflow must FAIL, not saturate. A saturated stream_id passes the
            // caller's `id > 0` test, escapes the skip counter, and becomes an ordinary
            // movie row whose URL 404s — "obviously wrong wherever it surfaces" was not true.
            JsonValue o;
            expect(parseJson("{\"a\":\"99999999999999999999\",\"b\":\"99999999999999999999abc\"}",
                             o, &jerr) && o["a"].asInt64(-1) == -1 && o["b"].asInt64(-1) == -1,
                   "json: an integer too large for 64 bits FAILS rather than saturating");
            // double -> long long out of range is UNDEFINED, and the two architectures
            // RabbitEars ships DISAGREE: x64 yields LLONG_MIN (rejected by an `id > 0` test),
            // ARM64 saturates to LLONG_MAX (accepted -> a bogus row). Range-check, don't cast.
            expect(parseJson("{\"a\":1e300,\"b\":\"1e30\"}", o, &jerr) &&
                       o["a"].asInt64(-1) == -1 && o["b"].asInt64(-1) == -1,
                   "json: an out-of-range double yields the default on BOTH architectures");
        }
        {   // 64-bit ids must survive exactly — a double would round them
            const std::string j = "{\"id\":9007199254740993,\"s\":\"9007199254740993\"}";
            expect(parseJson(j, v, &jerr), "json: 64-bit id fixture parses");
            expect(v["id"].asInt64() == 9007199254740993LL,
                   "json: a >2^53 integer survives exactly (a double would round it)");
            expect(v["s"].asInt64() == 9007199254740993LL, "json: ...quoted too");
        }
        {   // the season-keyed episodes map: the keys carry data, so order/keys must survive
            const std::string j =
                "{\"episodes\":{\"1\":[{\"id\":\"11\"}],\"2\":[{\"id\":\"21\"},{\"id\":\"22\"}]}}";
            expect(parseJson(j, v, &jerr), "json: season-keyed episodes map parses");
            const JsonValue& eps = v["episodes"];
            expect(eps.isObject() && eps.size() == 2, "json: episodes is a 2-member object");
            expect(eps.members()[0].first == "1" && eps.members()[1].first == "2",
                   "json: season keys are preserved in document order (they ARE the season number)");
            expect(eps["2"].size() == 2 && eps["2"][1]["id"].asInt64() == 22,
                   "json: episodes nest and index correctly");
        }
        {   // structure is strict — a truncated download must NOT look like a short library
            expect(!parseJson("[{\"a\":1},", v, &jerr), "json: a truncated body fails");
            expect(jerr.find("byte") != std::string::npos,
                   "json: the error names a byte offset (" + jerr + ")");
            expect(!parseJson("<html>error</html>", v, &jerr), "json: an HTML error page fails");
            expect(!parseJson("[1,2]<br />Fatal error", v, &jerr),
                   "json: trailing junk after the root FAILS (a PHP notice is a server fault)");
            expect(!parseJson("", v, &jerr), "json: an empty body fails");
            expect(!parseJson("[-]", v, &jerr), "json: '-' with no digits is not a number");
            expect(parseJson("[]", v, &jerr) && v.isArray() && v.size() == 0,
                   "json: an empty array is valid and distinguishable from a failure");
            std::string deep(200, '[');
            expect(!parseJson(deep, v, &jerr), "json: a nesting bomb is refused, not a stack overflow");
        }
        {   // encodings a panel really emits
            expect(parseJson("\xEF\xBB\xBF{\"a\":1}", v, &jerr) && v["a"].asInt64() == 1,
                   "json: a UTF-8 BOM is accepted (a BOM'd PHP file is misconfigured, not broken)");
            expect(parseJson("[\"Ar\\u00e8s\"]", v, &jerr) &&
                       v[0].asString().find("\xC3\xA8") != std::string::npos,
                   "json: \\u escapes decode to UTF-8");
            expect(parseJson("[\"\\ud83c\\udfac\"]", v, &jerr) && v[0].asString().size() == 4,
                   "json: a surrogate PAIR becomes one 4-byte UTF-8 sequence");
            expect(parseJson("[\"\\ud800x\"]", v, &jerr) &&
                       v[0].asString().find("\xEF\xBF\xBD") != std::string::npos,
                   "json: a LONE surrogate becomes U+FFFD, not invalid UTF-8 (SQLite would reject it)");
            expect(parseJson("{\"a\":1,\"a\":2}", v, &jerr) && v["a"].asInt64() == 2,
                   "json: a duplicate key resolves last-wins, as mainstream parsers do");
        }
        {   // flags: panels spell booleans four ways
            const std::string j = "{\"p\":1,\"q\":\"1\",\"r\":0,\"s\":\"0\",\"t\":true,\"u\":\"\"}";
            expect(parseJson(j, v, &jerr), "json: flag fixture parses");
            expect(v["p"].asBool() && v["q"].asBool() && v["t"].asBool(),
                   "json: 1, \"1\" and true all read true");
            expect(!v["r"].asBool() && !v["s"].asBool() && !v["u"].asBool(),
                   "json: 0, \"0\" and \"\" all read false (this is user_info.auth)");
        }
    }

    out("\n== Xtream client (player_api -> models) ==\n");
    {
        // Fixtures are cut from what the owner's REAL provider returned on 2026-07-27
        // (Win32/docs/XTREAM_VOD.md §1) — including the shapes that would break a strict
        // client: a field quoted on some rows and bare on others, a null, and an absent
        // container_extension.
        XtreamCreds cr;
        expect(parseXtreamPlaylistUrl(
                   L"http://line.example.com/get.php?username=abc&password=def&type=m3u_plus", cr),
               "xtream: credentials parsed from a get.php playlist URL");
        expect(cr.origin == L"http://line.example.com" && cr.username == L"abc" &&
                   cr.password == L"def",
               "xtream: origin/username/password split correctly");
        XtreamCreds bad;
        expect(!parseXtreamPlaylistUrl(L"http://host/playlist.m3u", bad),
               "xtream: a plain .m3u URL is NOT an Xtream playlist (a legitimate answer)");
        // Scheme-less forms. The earlier version of this test passed only because its fixture
        // had no "//" at all — these are the shapes that actually slipped through.
        expect(!parseXtreamPlaylistUrl(L"line.example.com/get.php?username=a&password=b", bad),
               "xtream: a URL with no scheme is rejected");
        expect(!parseXtreamPlaylistUrl(L"host//x/get.php?username=a&password=b", bad),
               "xtream: a bare '//' is not a scheme");
        expect(!parseXtreamPlaylistUrl(L"//host/get.php?username=a&password=b", bad),
               "xtream: a protocol-relative URL is rejected");
        // *** No path at all: the authority must end at '?', or the whole query is swallowed
        // into the origin and every constructed URL becomes nonsense. ***
        XtreamCreds noPath;
        expect(parseXtreamPlaylistUrl(L"http://host?username=a&password=bb", noPath) &&
                   noPath.origin == L"http://host",
               "xtream: the origin terminates at '?' when the URL has no path");
        expect(xtreamMovieUrl(noPath, 12, L"mp4") == L"http://host/movie/a/bb/12.mp4",
               "xtream: ...so the play URL is still well-formed");

        // *** Credentials cross from a QUERY position to a PATH position. '+' means space in
        // a query and a literal '+' in a path, so carrying the raw spelling made the API URL
        // right and the play URL silently wrong — and the auth probe would still succeed. ***
        XtreamCreds enc;
        expect(parseXtreamPlaylistUrl(L"http://h/get.php?username=a+b&password=p%2Fq", enc),
               "xtream: a %-encoded credential parses");
        expect(enc.username == L"a b" && enc.password == L"p/q",
               "xtream: credentials are stored DECODED ('+' is a space, %2F is '/')");
        expect(xtreamApiUrl(enc).find(L"username=a%20b&password=p%2Fq") != std::wstring::npos,
               "xtream: re-encoded for a QUERY position");
        expect(xtreamMovieUrl(enc, 7, L"mp4") == L"http://h/movie/a%20b/p%2Fq/7.mp4",
               "xtream: and re-encoded for a PATH position, so both URLs are right");

        expect(xtreamApiUrl(cr) == L"http://line.example.com/player_api.php?username=abc&password=def",
               "xtream: the auth URL takes no action verb");
        expect(xtreamApiUrl(cr, L"get_vod_streams").find(L"&action=get_vod_streams") !=
                   std::wstring::npos,
               "xtream: an action verb is appended");
        expect(xtreamMovieUrl(cr, 1218804, L"mp4") ==
                   L"http://line.example.com/movie/abc/def/1218804.mp4",
               "xtream: the movie play URL matches the form verified reachable (HTTP 302)");
        expect(xtreamEpisodeUrl(cr, 1306481, L"mkv") ==
                   L"http://line.example.com/series/abc/def/1306481.mkv",
               "xtream: the episode play URL uses /series/");
        // *** A guessed suffix would 404 and read as "VOD is broken" when the truth is
        // "this panel did not tell us the container". Those must stay distinguishable. ***
        expect(xtreamMovieUrl(cr, 1218804, L"").empty(),
               "xtream: NO url is built when container_extension is missing (never guess)");
        expect(xtreamMovieUrl(cr, 0, L"mp4").empty(), "xtream: no url without a stream id");
        // .empty() alone let junk into the play URL, producing exactly the 404-that-reads-as-
        // broken this design promises to avoid — and without counting it.
        expect(xtreamMovieUrl(cr, 1, L"  ").empty() && xtreamMovieUrl(cr, 1, L"mp4?a=b").empty() &&
                   xtreamMovieUrl(cr, 1, L"toolongext").empty(),
               "xtream: a non-extension-shaped container_extension builds no URL either");

        {   // auth — the real shape, with every numeric field quoted as the panel sends them
            const std::string body =
                "{\"user_info\":{\"username\":\"abc\",\"password\":\"def\",\"message\":\"\","
                "\"auth\":1,\"status\":\"Active\",\"exp_date\":\"1785276000\",\"is_trial\":\"0\","
                "\"active_cons\":\"1\",\"max_connections\":\"1\"},"
                "\"server_info\":{\"port\":\"80\",\"timestamp_now\":1785155974}}";
            XtreamAccount a;
            std::wstring aerr;
            expect(parseXtreamAccount(body, a, &aerr), "xtream: auth response parses");
            expect(a.authOk, "xtream: auth=1 reads as accepted");
            expect(a.status == L"Active", "xtream: account status read");
            expect(a.expiresAt == 1785276000LL, "xtream: quoted exp_date reads as an epoch");
            expect(a.maxConnections == 1,
                   "xtream: quoted max_connections reads as 1 (the constraint on every sync)");
            expect(a.serverTime == 1785155974LL, "xtream: server timestamp read");
            // A panel answers BAD CREDENTIALS with HTTP 200 — "responded" != "let us in".
            XtreamAccount r;
            expect(parseXtreamAccount("{\"user_info\":{\"auth\":0}}", r, nullptr) && !r.authOk,
                   "xtream: auth=0 (bad credentials, HTTP 200) reads as REJECTED");
            expect(parseXtreamAccount("{\"user_info\":{\"auth\":\"0\"}}", r, nullptr) && !r.authOk,
                   "xtream: ...and so does a quoted \"0\"");
            XtreamAccount noUi;
            expect(!parseXtreamAccount("[]", noUi, nullptr),
                   "xtream: a response with no user_info is not an auth response");
            // ABSENT != 0. A fork reporting status without an `auth` member must not be told
            // its credentials were rejected.
            XtreamAccount noAuth;
            expect(parseXtreamAccount("{\"user_info\":{\"status\":\"Active\"}}", noAuth, nullptr) &&
                       noAuth.authOk,
                   "xtream: an ABSENT auth member falls back to status, not to 'rejected'");
            XtreamAccount expired;
            expect(parseXtreamAccount("{\"user_info\":{\"status\":\"Expired\"}}", expired, nullptr) &&
                       !expired.authOk,
                   "xtream: ...and a non-Active status without auth is not accepted");
        }

        {   // categories
            const std::string body =
                "[{\"category_id\":\"1407\",\"category_name\":\"VOD - ACTIE [NL]\",\"parent_id\":0},"
                "{\"category_id\":\"1479\",\"category_name\":\"VOD - VIDEOLAND [NL]\",\"parent_id\":0}]";
            std::vector<XtreamCategory> cats;
            expect(parseXtreamCategories(body, cats, nullptr) && cats.size() == 2,
                   "xtream: categories parse");
            expect(cats[0].id == L"1407" && cats[0].name == L"VOD - ACTIE [NL]",
                   "xtream: quoted category_id is kept as a key, name read");
        }

        {   // *** the VOD list, with every real-world hazard in five items ***
            const std::string body =
                "["
                // 1: the ordinary case
                "{\"num\":1,\"name\":\"Young Hearts (2024)\",\"stream_id\":1218804,"
                "\"stream_icon\":\"http://i/1.jpg\",\"rating\":\"7.3\",\"rating_5based\":3.7,"
                "\"added\":\"1742736240\",\"is_adult\":\"0\",\"category_id\":\"1407\","
                "\"container_extension\":\"mp4\",\"custom_sid\":null,\"direct_source\":\"\"},"
                // 2: mixed typing on the SAME fields, and an empty icon (~90% of the real library)
                "{\"name\":\"Werewolves (2024)\",\"stream_id\":\"1218803\","
                "\"stream_icon\":\"\",\"rating_5based\":\"0\",\"added\":1742736000,"
                "\"is_adult\":1,\"category_id\":1479,\"container_extension\":\"mkv\"},"
                // 3: no container_extension -> no constructible URL -> skipped, counted
                "{\"name\":\"No Ext\",\"stream_id\":99,\"category_id\":\"1407\"},"
                // 4: container_extension present but NULL -> same
                "{\"name\":\"Null Ext\",\"stream_id\":98,\"container_extension\":null},"
                // 5: no id at all -> skipped, counted separately
                "{\"name\":\"No Id\",\"container_extension\":\"mp4\"}"
                "]";
            XtreamVodResult r;
            std::wstring verr;
            // Two statements, deliberately: building the message in the same call as the
            // parse leaves the two arguments indeterminately sequenced, and MSVC evaluates
            // right-to-left — so the diagnostic would be built from `verr` BEFORE the parse
            // wrote it, showing an empty error on the one occasion it matters.
            const bool vodOk = parseXtreamVodStreams(body, r, &verr);
            expect(vodOk, "xtream: VOD list parses (" + utf8FromWide(verr) + ")");
            expect(r.total == 5, "xtream: every element is counted, including the skipped ones");
            expect(r.movies.size() == 2, "xtream: only the constructible items are kept");
            expect(r.skippedNoExt == 2,
                   "xtream: a missing AND a null container_extension both count as no-extension");
            expect(r.skippedNoId == 1, "xtream: an item with no stream_id is counted separately");
            expect(r.movies[0].streamId == 1218804 && r.movies[1].streamId == 1218803,
                   "xtream: a bare id and a QUOTED id both read (the panel mixes them)");
            expect(r.movies[0].added == 1742736240LL && r.movies[1].added == 1742736000LL,
                   "xtream: quoted and bare `added` epochs both read");
            expect(!r.movies[0].adult && r.movies[1].adult,
                   "xtream: is_adult reads from \"0\" and from a bare 1");
            expect(r.movies[1].categoryId == L"1479",
                   "xtream: a BARE numeric category_id still yields the same key as a quoted one");
            expect(r.movies[1].icon.empty(),
                   "xtream: an empty stream_icon is preserved as empty (~90% of the real library)");

            // mapping to DB rows
            std::vector<XtreamCategory> cats{{L"1407", L"VOD - ACTIE [NL]"}, {L"1479", L"VOD - VIDEOLAND [NL]"}};
            const auto rows = xtreamMoviesToChannels(cr, r.movies, cats);
            expect(rows.size() == 2, "xtream: every kept movie becomes a row");
            expect(rows[0].streamUrl == L"http://line.example.com/movie/abc/def/1218804.mp4",
                   "xtream: the row's stream URL is the constructed play URL");
            expect(rows[0].kind == Channel::Kind::Movie && rows[1].kind == Channel::Kind::Movie,
                   "xtream: rows are marked kind=Movie, so schema v8 discriminates them");
            expect(rows[0].groupTitle == L"VOD - ACTIE [NL]" &&
                       rows[1].groupTitle == L"VOD - VIDEOLAND [NL]",
                   "xtream: group_title is the category NAME, so VOD lands in the existing nav tree");
            expect(rows[0].addedAt == 1742736240LL, "xtream: added_at carried onto the row");
            expect(rows[0].isValid(), "xtream: the produced row passes the DAO's validity gate");
            // An unknown category must not produce an empty group (which would read as a
            // blank nav entry) — it falls back.
            std::vector<XtreamMovie> orphan{r.movies[0]};
            orphan[0].categoryId = L"9999";
            const auto oRows = xtreamMoviesToChannels(cr, orphan, cats, L"Movies");
            expect(oRows.size() == 1 && oRows[0].groupTitle == L"Movies",
                   "xtream: an unknown category falls back rather than producing a blank group");
        }

        {   // structural failures must be distinguishable from an empty library
            XtreamVodResult r;
            expect(!parseXtreamVodStreams("{\"user_info\":{}}", r, nullptr),
                   "xtream: an OBJECT where a list belongs fails (not an empty library)");
            expect(!parseXtreamVodStreams("<html>blocked</html>", r, nullptr),
                   "xtream: an HTML error page fails");
            expect(parseXtreamVodStreams("[]", r, nullptr) && r.movies.empty() && r.total == 0,
                   "xtream: an EMPTY list parses and reports zero, which is a real answer");
        }
    }

    out("\n== Buffer-meter LED grid (glass inset) ==\n");
    {
        // The tank's grid runs edge-to-edge, so wiring the glass bezel in costs real dial.
        // That is only acceptable because it is GATED on the glass strength, and THAT is
        // what these assertions pin: with glass off the grid must be bit-identical to the
        // pre-glass renderer. The renderer itself is unreachable from here (anonymous
        // namespace in a GUI TU), which is exactly why the geometry was lifted into the
        // header — see BufferMeter.h.

        // The real tray size at 96 dpi, with the layout recorded in BACKLOG.md.
        const BufferGrid off = bufferGrid(115, 30, 1, 3, 0);
        expect(off.cols == 38 && off.rows == 10 && off.ox == 1 && off.oy == 0,
               "buffer grid: glass OFF reproduces the pre-glass 38x10 @ (1,0) exactly");

        // Glass on: one row and one column of dial is spent on the frame, as designed.
        const int chrome = glassChromePx(115, 30, 2);
        expect(chrome == 2, "buffer grid: glassChromePx(115,30,2) == 2 (the bezel fits)");
        const BufferGrid on = bufferGrid(115, 30, 1, 3, chrome);
        expect(on.cols == 37 && on.rows == 9 && on.ox == 2 && on.oy == 2,
               "buffer grid: glass ON costs exactly one row + one column (37x9 @ (2,2))");

        // The grid must never intrude on the band the bezel is painted into — if it did,
        // the frame would be drawn OVER live LEDs and read as a rendering fault.
        bool contained = true, sane = true;
        for (int w = 8; w <= 400; w += 7) {
            for (int h = 8; h <= 120; h += 5) {
                for (int dpi96 = 96; dpi96 <= 192; dpi96 += 48) {
                    const int gap = std::max(1, MulDiv(1, dpi96, 96));
                    const int pitch = std::max(gap + 2, MulDiv(3, dpi96, 96));
                    const int ins = glassChromePx(w, h, MulDiv(2, dpi96, 96));
                    const BufferGrid g = bufferGrid(w, h, gap, pitch, ins);
                    if (g.cols < 1 || g.rows < 1 || g.ox < 0 || g.oy < 0) sane = false;
                    // A panel too small to carry BOTH a frame and a cell legitimately
                    // overflows; the renderer clips per-pixel. Only check where it fits.
                    if (w - 2 * ins >= pitch && h - 2 * ins >= pitch) {
                        if (g.ox < ins || g.oy < ins) contained = false;
                        if (g.ox + g.cols * pitch - gap > w - ins) contained = false;
                        if (g.oy + g.rows * pitch - gap > h - ins) contained = false;
                    }
                }
            }
        }
        expect(sane, "buffer grid: never degenerate (cols/rows >= 1, offsets >= 0) at any size/DPI");
        expect(contained, "buffer grid: LEDs stay inside the bezel band at every size/DPI");

        // And the gate itself: inset 0 must equal the old layout at EVERY size, not just 115x30.
        bool gated = true;
        for (int w = 8; w <= 400; w += 7)
            for (int h = 8; h <= 120; h += 5) {
                const BufferGrid g = bufferGrid(w, h, 1, 3, 0);
                const int cols = std::max(1, (w + 1) / 3), rows = std::max(1, (h + 1) / 3);
                if (g.cols != cols || g.rows != rows) gated = false;
                if (g.ox != (w - (cols * 3 - 1)) / 2 || g.oy != (h - (rows * 3 - 1)) / 2) gated = false;
            }
        expect(gated, "buffer grid: inset 0 == the original expressions at every size (no default regression)");
    }

    // The --xtream recon probe's census scanner + redactor. Covered here because a
    // scanner bug does not crash — it silently mis-reports the provider's shape, and the
    // VOD design doc gets written off that report.
    out("\n== Xtream recon (census scanner + redaction) ==\n");
    xtreamReconSelftest(&expect);

    out(g_fail == 0 ? "\nALL PASS\n" : "\n" + std::to_string(g_fail) + " FAILURE(S)\n");
    return g_fail == 0 ? 0 : 1;
}

int dumpFile(const std::wstring& path, int limit) {
    std::wstring err;
    const M3uDocument doc = parseM3uFile(path, &err);
    if (!err.empty()) {
        line(L"Error: " + err);
        return 1;
    }
    line(L"Parsed " + std::to_wstring(doc.channels.size()) + L" channels from " + path);
    if (!doc.epgUrl.empty()) line(L"EPG (x-tvg-url): " + doc.epgUrl);

    // Store into an isolated temp DB and read back, exercising the full path.
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    _wputenv_s(L"RABBITEARS_DATA_DIR", (std::wstring(tmp) + L"rabbitears_cli").c_str());
    const std::wstring dbPath = Database::defaultDbPath();
    DeleteFileW(dbPath.c_str());
    DeleteFileW((dbPath + L"-wal").c_str());
    DeleteFileW((dbPath + L"-shm").c_str());

    Database db;
    if (!db.open(dbPath, &err)) {
        line(L"DB open failed: " + err);
        return 1;
    }
    const long long pid = db.addPlaylist(path, path, false, static_cast<long long>(time(nullptr)));
    const int n = db.bulkInsertChannels(pid, doc.channels, static_cast<long long>(time(nullptr)));
    line(L"Stored " + std::to_wstring(n) + L" channels; groups: " +
         std::to_wstring(db.listGroups().size()));

    line(L"");
    line(L"  #     FAV  NAME                                     GROUP");
    line(L"  ----  ---  ---------------------------------------  --------------------");
    auto chans = db.channelsByPlaylist(pid);
    int shown = 0;
    for (const auto& c : chans) {
        if (shown++ >= limit) break;
        std::wstring num = c.lcn ? std::to_wstring(*c.lcn) : L"-";
        num.resize(4, L' ');
        std::wstring name = c.name.substr(0, 39);
        name.resize(39, L' ');
        line(L"  " + num + L"  " + (c.favourite ? L" * " : L"   ") + L"  " + name + L"  " +
             c.groupTitle.substr(0, 20));
    }
    if (static_cast<int>(chans.size()) > limit)
        line(L"  ... and " + std::to_wstring(chans.size() - limit) + L" more");
    return 0;
}

// Diagnose EPG matching: list each playlist's tvg-ids, and (given an EPG url/file) report how many
// match the EPG's channel ids exactly vs only case-insensitively. Markers: '=' exact, '~' case-only,
// 'x' no match. Reads the REAL app DB (%LOCALAPPDATA%\RabbitEars).
int tvgIds(const std::wstring& epgArg) {
    auto lower = [](const std::wstring& s) {
        std::wstring o = s;
        for (auto& c : o)
            if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
        return o;
    };
    std::wstring err;
    Database db;
    if (!db.open(Database::defaultDbPath(), &err)) { line(L"DB open failed: " + err); return 1; }

    std::set<std::wstring> epgIds, epgLc;
    if (!epgArg.empty()) {
        std::string bytes;
        if (epgArg.rfind(L"http", 0) == 0) {
            line(L"Fetching EPG " + epgArg);
            if (!httpGet(epgArg, bytes, err, 90000)) { line(L"EPG download failed: " + err); return 1; }
        } else {
            std::ifstream f(epgArg, std::ios::binary);
            if (!f) { line(L"Cannot open " + epgArg); return 1; }
            bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        const XmltvDocument epg = parseXmltv(gunzipIfNeeded(bytes));
        for (const auto& p : epg.programmes) { epgIds.insert(p.channelId); epgLc.insert(lower(p.channelId)); }
        line(L"EPG: " + std::to_wstring(epg.programmes.size()) + L" programmes, " +
             std::to_wstring(epgIds.size()) + L" distinct channel ids");
    }

    for (const auto& pl : db.listPlaylists()) {
        const auto chans = db.channelsByPlaylist(pl.id);
        int withId = 0, exact = 0, ci = 0, base = 0;
        for (const auto& c : chans) {
            if (c.tvgId.empty()) continue;
            ++withId;
            if (epgIds.empty()) continue;
            if (epgIds.count(c.tvgId)) ++exact;
            else if (epgLc.count(lower(c.tvgId))) ++ci;
            else {
                const std::wstring b = c.tvgId.substr(0, c.tvgId.find(L'@'));  // strip iptv-org @feed
                if (b != c.tvgId && (epgIds.count(b) || epgLc.count(lower(b)))) ++base;
            }
        }
        line(L"");
        std::wstring hdr = L"Playlist #" + std::to_wstring(pl.id) + L"  \"" + pl.name + L"\"  " +
                           std::to_wstring(chans.size()) + L" ch, " + std::to_wstring(withId) + L" w/ tvg-id";
        if (!epgIds.empty())
            hdr += L"  -> EPG match: " + std::to_wstring(exact) + L" exact + " + std::to_wstring(ci) +
                   L" case-insensitive + " + std::to_wstring(base) + L" after @-strip";
        line(hdr);
        int shown = 0;
        for (const auto& c : chans) {
            if (c.tvgId.empty()) continue;
            if (shown++ >= 20) break;
            std::wstring mark = L"   ";
            if (!epgIds.empty()) {
                if (epgIds.count(c.tvgId)) mark = L" = ";
                else if (epgLc.count(lower(c.tvgId))) mark = L" ~ ";
                else {
                    const std::wstring b = c.tvgId.substr(0, c.tvgId.find(L'@'));
                    mark = (b != c.tvgId && (epgIds.count(b) || epgLc.count(lower(b)))) ? L" @ " : L" x ";
                }
            }
            line(mark + c.tvgId + L"   <=   " + c.name.substr(0, 40));
        }
    }
    return 0;
}

}  // namespace

int fetch(const std::wstring& url) {
    line(L"Fetching " + url);
    std::string bytes;
    std::wstring err;
    if (!httpGet(url, bytes, err)) {
        line(L"Download failed: " + err);
        return 1;
    }
    line(L"Downloaded " + std::to_wstring(bytes.size()) + L" bytes");
    const M3uDocument doc = parseM3u(bytes);
    line(L"Parsed " + std::to_wstring(doc.channels.size()) + L" channels" +
         (doc.epgUrl.empty() ? L"" : L"; EPG: " + doc.epgUrl));
    return doc.channels.empty() ? 1 : 0;
}

// Import a URL or local file into the app's real DB (%LOCALAPPDATA%\RabbitEars).
int importSource(const std::wstring& source) {
    Database db;
    std::wstring err;
    if (!db.open(Database::defaultDbPath(), &err)) {
        line(L"DB open failed: " + err);
        return 1;
    }
    const bool isUrl = source.rfind(L"http", 0) == 0;
    M3uDocument doc;
    if (isUrl) {
        std::string bytes;
        if (!httpGet(source, bytes, err)) {
            line(L"Download failed: " + err);
            return 1;
        }
        doc = parseM3u(bytes);
    } else {
        doc = parseM3uFile(source, &err);
        if (!err.empty()) {
            line(L"Read failed: " + err);
            return 1;
        }
    }
    const std::wstring name = playlistNameFromSource(source, isUrl);  // as the GUI names it (never the query)
    const long long now = static_cast<long long>(time(nullptr));
    const long long pid = db.addPlaylist(name, source, isUrl, now, doc.epgUrl);
    const int n = db.bulkInsertChannels(pid, doc.channels, now);
    line(L"Imported " + std::to_wstring(n) + L" channels into " + Database::defaultDbPath());
    if (!doc.epgUrl.empty()) line(L"EPG URL captured: " + doc.epgUrl);
    return 0;
}

std::wstring epochToUtc(long long e) {
    if (e == 0) return L"(none)";
    const std::time_t t = static_cast<std::time_t>(e);
    std::tm tmv{};
    gmtime_s(&tmv, &t);
    wchar_t buf[32];
    wcsftime(buf, sizeof(buf) / sizeof(buf[0]), L"%Y-%m-%d %H:%M UTC", &tmv);
    return buf;
}

// Fetch (or read) an XMLTV feed, gunzip if needed, parse, and report a summary — the
// headless real-world check for the EPG pipeline (the --fetch analogue for guides).
int epgTool(const std::wstring& source) {
    std::string bytes;
    std::wstring err;
    const bool isUrl = source.rfind(L"http", 0) == 0;
    if (isUrl) {
        line(L"Fetching " + source);
        if (!httpGet(source, bytes, err)) { line(L"Download failed: " + err); return 1; }
    } else {
        std::ifstream f(source, std::ios::binary);
        if (!f) { line(L"Cannot open " + source); return 1; }
        bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    line(L"Read " + std::to_wstring(bytes.size()) + L" bytes");
    const std::string xml = gunzipIfNeeded(bytes);
    if (xml.empty()) { line(L"Empty or invalid after gunzip"); return 1; }
    if (xml.size() != bytes.size()) line(L"Gunzipped to " + std::to_wstring(xml.size()) + L" bytes");

    const XmltvDocument epg = parseXmltv(xml);
    std::set<std::wstring> chans;
    long long lo = 0, hi = 0;
    for (const auto& p : epg.programmes) {
        chans.insert(p.channelId);
        if (p.startUtc != 0 && (lo == 0 || p.startUtc < lo)) lo = p.startUtc;
        if (p.stopUtc > hi) hi = p.stopUtc;
    }
    line(L"Programmes: " + std::to_wstring(epg.programmes.size()));
    line(L"Channels:   " + std::to_wstring(chans.size()));
    line(L"From:       " + epochToUtc(lo));
    line(L"To:         " + epochToUtc(hi));
    int shown = 0;
    for (const auto& p : epg.programmes) {
        if (shown++ >= 8) break;
        line(L"  [" + p.channelId + L"] " + epochToUtc(p.startUtc) + L"  " + p.title);
    }
    return epg.programmes.empty() ? 1 : 0;
}

// Programme search on a REAL library (docs/EPG_SEARCH.md §6): opens `dbPath` — pass a COPY, never
// the live database: opening it runs the schema upgrade, and this rebuilds the index — then reports
// the upgrade, the index rebuild, loading the search's channel set (refreshProgrammeSearchChannels,
// as the TV Guide's search does), and each term's search time (best of 5, with the channel filter
// and the marking). Prints the terms, states, counts and timings — nothing from the library itself.
int epgSearchBench(const std::wstring& dbPath, std::vector<std::wstring> terms) {
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point t0) {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };
    auto fmt = [](double v) {
        char b[32];
        snprintf(b, sizeof b, "%.1f", v);
        return std::string(b);
    };
    Database db;
    std::wstring err;
    const auto tOpen = Clock::now();
    if (!db.open(dbPath, &err)) {
        line(L"open failed: " + err);
        return 1;
    }
    out("open (incl. any schema upgrade): " + fmt(ms(tOpen)) + " ms\n");
    const auto st = db.programmeSearchState();
    out(std::string("state after open: ") +
        (st == Database::ProgrammeSearchState::Ready          ? "Ready"
         : st == Database::ProgrammeSearchState::NeedsRebuild ? "NeedsRebuild"
                                                              : "Unavailable") + "\n");
    const auto tRebuild = Clock::now();
    const bool rebuilt = db.rebuildProgrammeIndex();
    out(std::string("rebuildProgrammeIndex: ") + (rebuilt ? "ok" : "FAILED") + ", " +
        fmt(ms(tRebuild)) + " ms\n");
    const auto tSet = Clock::now();
    const bool setOk = db.refreshProgrammeSearchChannels();
    out(std::string("channel set (refreshProgrammeSearchChannels): ") + (setOk ? "ok" : "FAILED") +
        ", " + fmt(ms(tSet)) + " ms\n");
    if (terms.empty()) terms = {L"toronto", L"news", L"survivor", L"quebec", L"hockey", L"the", L"to"};
    out(std::string("state before searching: ") +
        (db.programmeSearchState() == Database::ProgrammeSearchState::Ready ? "Ready (index)"
                                                                            : "NOT Ready (LIKE fallback)") +
        "\n");
    const long long now = static_cast<long long>(time(nullptr));
    for (const auto& t : terms) {
        double best = 1e9;
        size_t n = 0;
        bool more = false;
        for (int r = 0; r < 5; ++r) {
            const auto t0 = Clock::now();
            n = db.searchProgrammes(t, now, 200, &more).size();
            best = std::min(best, ms(t0));
        }
        outw(L"  search \"" + t + L"\": ");
        out(std::to_string(n) + (more ? "+" : "") + " results in " + fmt(best) + " ms");
        // With catch-up, as the TV Guide searches: a second block for what has aired on archive channels.
        double bestPast = 1e9;
        size_t nPast = 0;
        bool morePast = false;
        for (int r = 0; r < 5; ++r) {
            const auto t0 = Clock::now();
            nPast = db.searchProgrammes(t, now, 200, &morePast, /*withArchive=*/true).size();
            bestPast = std::min(bestPast, ms(t0));
        }
        out("; with catch-up " + std::to_string(nPast) + (morePast ? "+" : "") + " in " + fmt(bestPast) + " ms\n");
    }
    // The main window's channel search, as applySearch runs it (the grid cap + its probe row), and
    // the guide search's "Also in your channel list, not in the guide" count (here with no guide rows).
    out(std::string("channel search: ") + (db.channelSearchIndexed() ? "index (v11)" : "LIKE (no index)") + "\n");
    Database::GridFilter cap;
    cap.limit = 5001;
    for (const auto& t : terms) {
        double best = 1e9, bestCount = 1e9;
        size_t n = 0;
        int names = 0;
        for (int r = 0; r < 5; ++r) {
            auto t0 = Clock::now();
            n = db.searchChannels(t, cap).size();
            best = std::min(best, ms(t0));
            t0 = Clock::now();
            names = db.countUncoveredChannelNames(t, {}, 5000);  // no guide rows: the upper bound
            bestCount = std::min(bestCount, ms(t0));
        }
        outw(L"  channels \"" + t + L"\": ");
        out(std::to_string(n) + " rows in " + fmt(best) + " ms; live names " + std::to_string(names) + " in " +
            fmt(bestCount) + " ms\n");
    }
    return rebuilt ? 0 : 1;
}

// The TV Guide's first open on a REAL library: opens `dbPath` — pass a COPY, never the live database
// (opening it runs any schema upgrade) — and times what onEpgGuide's build runs, best of 3: the join's
// channel query (liveGuideChannels), every enabled playlist's programme window, and the whole
// buildGuideModel; plus, once, the channelsByPlaylist listing the build used before. Checks the two
// agree for every enabled playlist — the same live, id-carrying channels in the same order — or the
// guide's rows would name different channels. `nowUtc` 0 = the current time. Prints counts and
// timings only — nothing from the library itself.
int guideBench(const std::wstring& dbPath, long long nowUtc) {
    using Clock = std::chrono::steady_clock;
    auto ms = [](Clock::time_point t0) {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };
    auto fmt = [](double v) {
        char b[32];
        snprintf(b, sizeof b, "%.1f", v);
        return std::string(b);
    };
    Database db;
    std::wstring err;
    const auto tOpen = Clock::now();
    if (!db.open(dbPath, &err)) {
        line(L"open failed: " + err);
        return 1;
    }
    out("open (incl. any schema upgrade): " + fmt(ms(tOpen)) + " ms\n");
    const long long now = nowUtc > 0 ? nowUtc : static_cast<long long>(time(nullptr));
    std::vector<Playlist> enabled;
    for (auto& pl : db.listPlaylists())
        if (pl.enabled) enabled.push_back(pl);

    double best = 1e9;
    std::vector<Database::GuideChannel> chans;
    for (int r = 0; r < 3; ++r) {
        const auto t0 = Clock::now();
        chans = db.liveGuideChannels();
        best = std::min(best, ms(t0));
    }
    out("liveGuideChannels: " + std::to_string(chans.size()) + " channels in " + fmt(best) + " ms\n");

    bool same = true;
    size_t listed = 0;
    const auto tList = Clock::now();
    for (const auto& pl : enabled) {
        std::vector<std::pair<std::wstring, std::wstring>> a, b;
        for (const auto& c : db.channelsByPlaylist(pl.id)) {
            ++listed;
            if (!c.tvgId.empty() && c.kind == Channel::Kind::Live) a.emplace_back(c.name, c.tvgId);
        }
        for (const auto& c : chans)
            if (c.playlistId == pl.id) b.emplace_back(c.name, c.tvgId);
        if (a != b) {
            same = false;
            out("  playlist " + std::to_string(pl.id) + ": DIFFERENT (" + std::to_string(a.size()) + " via the list, " +
                std::to_string(b.size()) + " via the query)\n");
        }
    }
    out("channelsByPlaylist (the old way, all " + std::to_string(listed) + " rows, once): " + fmt(ms(tList)) +
        " ms incl. the comparison\n");
    out(std::string("same channels, same order: ") + (same ? "yes" : "NO") + "\n");

    best = 1e9;
    size_t progs = 0;
    for (int r = 0; r < 3; ++r) {
        const auto t0 = Clock::now();
        progs = 0;
        for (const auto& pl : enabled)
            progs += db.programmesInWindow(pl.id, now - kGuideWindowPastSec, now + kGuideWindowAheadSec).size();
        best = std::min(best, ms(t0));
    }
    out("programmesInWindow: " + std::to_string(progs) + " programmes in " + fmt(best) + " ms\n");

    best = 1e9;
    GuideModel m;
    for (int r = 0; r < 3; ++r) {
        const auto t0 = Clock::now();
        m = buildGuideModel(db, now);
        best = std::min(best, ms(t0));
    }
    size_t shown = 0;
    for (const auto& row : m.rows) shown += row.programmes.size();
    out("buildGuideModel: " + std::to_string(m.rows.size()) + " rows, " + std::to_string(shown) +
        " programmes in " + fmt(best) + " ms\n");
    outw(L"coverage: " + m.coverageLog + L"\n");
    return same ? 0 : 1;
}

// Does a real-sized VOD import degrade the EXISTING live-TV UI? Win32/docs/XTREAM_VOD.md
// calls this the epic's biggest risk and says to measure it BEFORE the sync ships: 43,599
// movies is ~4x the owner's library, landing in the same `channels` table that already
// needed a registered SQLite scalar to keep the country filter under ~30 ms/keystroke at
// 14k rows. Builds an isolated DB, times the queries loadForFilter() actually runs at
// live-only size, then again after the movies land, and prints the ratio.
int benchDb(int movies, int live) {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    _wputenv_s(L"RABBITEARS_DATA_DIR", (std::wstring(tmp) + L"rabbitears_bench").c_str());
    const std::wstring dbPath = Database::defaultDbPath();
    DeleteFileW(dbPath.c_str());
    DeleteFileW((dbPath + L"-wal").c_str());
    DeleteFileW((dbPath + L"-shm").c_str());

    std::wstring err;
    Database db;
    if (!db.open(dbPath, &err)) { line(L"DB open failed: " + err); return 1; }
    const long long now = static_cast<long long>(time(nullptr));
    const long long pid = db.addPlaylist(L"Bench", L"http://bench", true, now);

    // Live channels shaped like a real IPTV list: a country-suffixed tvg-id on most, an
    // Xtream-style "|NL| SPORT" group prefix on the rest — both paths the country filter has
    // to walk (tvg-id first, then the group-title fallback registered in Database::open).
    static const wchar_t* kCc[] = {L"nl", L"uk", L"us", L"de", L"fr", L"be", L"es", L"it"};
    std::vector<ParsedChannel> liveRows;
    liveRows.reserve(live);
    for (int i = 0; i < live; ++i) {
        ParsedChannel c;
        c.name = L"Channel " + std::to_wstring(i);
        c.streamUrl = L"http://bench/live/" + std::to_wstring(i) + L".ts";
        const std::wstring cc = kCc[i % 8];
        if (i % 3)  // two thirds carry a tvg-id; the rest exercise the group-title fallback
            c.tvgId = L"Ch" + std::to_wstring(i) + L"." + cc;
        std::wstring up = cc;
        for (auto& ch : up) ch = static_cast<wchar_t>(towupper(ch));
        c.groupTitle = L"|" + up + L"| " + (i % 2 ? L"ALGEMEEN" : L"SPORT");
        liveRows.push_back(std::move(c));
    }
    db.bulkInsertChannels(pid, liveRows, now);

    struct Timing { const char* what; double before = 0, after = 0; };
    // Median of N runs: a single sample on a network share (this repo lives on one) is noise.
    auto timeIt = [&](auto&& fn) {
        constexpr int kRuns = 5;
        std::vector<double> ms;
        for (int r = 0; r < kRuns; ++r) {
            const auto t0 = std::chrono::steady_clock::now();
            fn();
            ms.push_back(std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - t0).count());
        }
        std::sort(ms.begin(), ms.end());
        return ms[kRuns / 2];
    };
    const std::wstring aGroup = L"|NL| SPORT";
    auto runAll = [&](std::vector<Timing>& t, bool after) {
        auto put = [&](const char* what, double v) {
            for (auto& x : t)
                if (x.what == what) { (after ? x.after : x.before) = v; return; }
            Timing n{what};
            (after ? n.after : n.before) = v;
            t.push_back(n);
        };
        put("allChannels()",        timeIt([&] { (void)db.allChannels(); }));
        put("listGroups()",         timeIt([&] { (void)db.listGroups(); }));
        put("listVodGroups()",      timeIt([&] { (void)db.listVodGroups(); }));
        put("allMovies()",          timeIt([&] { (void)db.allMovies(); }));
        put("moviesByGroup()",      timeIt([&] { (void)db.moviesByGroup(L"VOD - CATEGORY 3 [NL]"); }));
        put("listCountries()",      timeIt([&] { (void)db.listCountries(); }));
        put("channelsByCountry()",  timeIt([&] { (void)db.channelsByCountry(L"nl"); }));
        put("channelsByGroup()",    timeIt([&] { (void)db.channelsByGroup(aGroup); }));
        put("favourites()",         timeIt([&] { (void)db.favourites(); }));
        put("searchChannels()",     timeIt([&] { (void)db.searchChannels(L"Channel 1"); }));
        // The FIRST KEYSTROKE, which is the honest worst case and the one the line above misses:
        // "Channel 1" matches no movie by name or category, so it measures the scan and none of
        // the materialization. A single letter matches most of the library, so this figure, not
        // the one above, is what a search actually costs.
        // ⚠ This unlimited variant is NOT what the UI runs any more — see the [grid cap] rows
        // below for that. Since 0.2.17 the search box passes a row cap, and it now debounces
        // (kSearchDebounceMs), so a typing burst costs ONE capped query rather than one uncapped
        // query per keystroke. Both figures are kept: this one is the DAO's own cost, the capped
        // one is the user's.
        put("searchChannels() 1ch",  timeIt([&] { (void)db.searchChannels(L"e"); }));
        put("channelsByPlaylist()", timeIt([&] { (void)db.channelsByPlaylist(pid); }));
        // *** What the UI ACTUALLY runs. Everything above uses the DAO's default (unlimited)
        // filter, which is still the right default — mac and every non-grid caller need complete
        // lists. But loadForFilter and the search box pass a row cap, so without these rows the
        // table measures a path the app no longer takes and reads as "nothing improved". The cap
        // mirrors kMaxGridRows in Win32/ui/MainWindowInternal.h (GUI-internal, not includable
        // here); if that changes, change this. ***
        Database::GridFilter cap;
        cap.limit = 5000 + 1;  // +1 is the probe row the UI uses to detect truncation
        put("allChannels() [grid cap]",  timeIt([&] { (void)db.allChannels(cap); }));
        put("searchChannels() 1ch [cap]", timeIt([&] { (void)db.searchChannels(L"e", cap); }));
        put("channelsByPlaylist() [cap]", timeIt([&] { (void)db.channelsByPlaylist(pid, cap); }));
    };

    std::vector<Timing> t;
    line(L"Building baseline: " + std::to_wstring(live) + L" live channels...");
    runAll(t, /*after=*/false);

    // Movies exactly as the Xtream client would produce them: kind=Movie, group_title = the
    // category NAME, no tvg-id (so they must NOT appear in any country bucket).
    line(L"Adding " + std::to_wstring(movies) + L" movies (kind=Movie)...");
    const auto t0 = std::chrono::steady_clock::now();
    {
        std::vector<ParsedChannel> vod;
        vod.reserve(movies);
        for (int i = 0; i < movies; ++i) {
            ParsedChannel c;
            c.name = L"Film Title Number " + std::to_wstring(i) + L" (2024)";
            c.streamUrl = L"http://bench/movie/u/p/" + std::to_wstring(i) + L".mp4";
            c.groupTitle = L"VOD - CATEGORY " + std::to_wstring(i % 67) + L" [NL]";
            c.kind = Channel::Kind::Movie;
            c.addedAt = now - i;
            vod.push_back(std::move(c));
        }
        db.bulkInsertChannels(pid, vod, now);
    }
    const double insertMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    runAll(t, /*after=*/true);

    line(L"");
    line(L"  query                   live-only     +VOD        ratio");
    line(L"  ------------------------------------------------------------");
    for (const auto& x : t) {
        wchar_t buf[160];
        const double ratio = x.before > 0.01 ? x.after / x.before : 0.0;
        std::wstring what = wideFromUtf8(x.what);
        what.resize(22, L' ');
        swprintf_s(buf, L"  %s  %8.2f ms  %8.2f ms   %s%.1fx", what.c_str(), x.before, x.after,
                   ratio >= 10.0 ? L"** " : L"", ratio);
        line(buf);
    }
    line(L"");
    {
        wchar_t buf[128];
        swprintf_s(buf, L"  bulk insert of %d movies: %.0f ms", movies, insertMs);
        line(buf);
    }
    // The correctness half: VOD rows must stay OUT of the live-TV views, or the country tree
    // and every group the user already had are swamped by 43,599 films.
    const size_t nlAfter = db.channelsByCountry(L"nl").size();
    const size_t groupsAfter = db.listGroups().size();
    const size_t vodGroupsAfter = db.listVodGroups().size();
    line(L"  countries: channelsByCountry(nl) returned " + std::to_wstring(nlAfter) +
         L" rows (movies carry no tvg-id and no country prefix, so they must NOT be here)");
    line(L"  groups:    listGroups() returns " + std::to_wstring(groupsAfter) +
         L" LIVE groups (unchanged by the import — VOD has its own root), and " +
         std::to_wstring(vodGroupsAfter) + L" VOD categories under Movies");
    line(L"");
    line(L"Interpretation: anything over ~2x on a per-keystroke path (channelsByCountry,");
    line(L"channelsByGroup, searchChannels) is a regression the user will feel. allChannels()");
    line(L"legitimately grows with the row count — it is the 'All' view.");
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc >= 2 && std::wstring(argv[1]) == L"--selftest") return selftest();
    if (argc >= 3 && std::wstring(argv[1]) == L"--fetch") return fetch(argv[2]);
    if (argc >= 3 && std::wstring(argv[1]) == L"--import") return importSource(argv[2]);
    if (argc >= 3 && std::wstring(argv[1]) == L"--epg") return epgTool(argv[2]);
    if (argc >= 2 && std::wstring(argv[1]) == L"--tvgids")
        return tvgIds(argc >= 3 ? std::wstring(argv[2]) : std::wstring());
    if (argc >= 3 && std::wstring(argv[1]) == L"--epgsearch") {
        std::vector<std::wstring> terms;
        for (int i = 3; i < argc; ++i) terms.emplace_back(argv[i]);
        return epgSearchBench(argv[2], terms);
    }
    if (argc >= 3 && std::wstring(argv[1]) == L"--guidebench")
        return guideBench(argv[2], argc >= 4 ? _wtoi64(argv[3]) : 0);
    if (argc >= 2 && std::wstring(argv[1]) == L"--benchdb") {
        // Defaults are the owner's real numbers: 43,599 movies beside a 442-channel list.
        const int mv = argc >= 3 ? _wtoi(argv[2]) : 43599;
        const int lv = argc >= 4 ? _wtoi(argv[3]) : 442;
        return benchDb(mv > 0 ? mv : 43599, lv > 0 ? lv : 442);
    }
    if (argc >= 2 && std::wstring(argv[1]) == L"--xtream") {
        // Both extra args are optional and order-independent: the URL (omit it to auto-pick
        // an Xtream playlist out of the app's own DB) and --raw (disable redaction).
        std::wstring url;
        bool raw = false;
        for (int i = 2; i < argc; ++i) {
            const std::wstring a = argv[i];
            if (a == L"--raw") raw = true;
            else if (url.empty()) url = a;
        }
        return xtreamRecon(url, raw);
    }
    if (argc >= 2) {
        int limit = 20;
        for (int i = 2; i < argc - 1; ++i)
            if (std::wstring(argv[i]) == L"--limit") limit = _wtoi(argv[i + 1]);
        return dumpFile(argv[1], limit);
    }
    out("RabbitEarsCli — RabbitEars core test tool\n"
        "  RabbitEarsCli --selftest\n"
        "  RabbitEarsCli --fetch <url>\n"
        "  RabbitEarsCli --import <url|file>   (into the app's real DB)\n"
        "  RabbitEarsCli --epg <url|file>\n"
        "  RabbitEarsCli --tvgids [epg url|file]\n"
        "  RabbitEarsCli --epgsearch <db> [term...]  (programme search on a COPY of a real\n"
        "                                          library: upgrade, rebuild, search timings)\n"
        "  RabbitEarsCli --guidebench <db> [now]  (the TV Guide's build on a COPY of a real\n"
        "                                          library: its queries and the whole build)\n"
        "  RabbitEarsCli --benchdb [movies] [live]  (does a VOD import slow the live-TV UI?\n"
        "                                            defaults 43599 movies / 442 live)\n"
        "  RabbitEarsCli --xtream [url] [--raw]  (probe an Xtream provider; url defaults\n"
        "                                         to an Xtream playlist in the app's DB.\n"
        "                                         Output is credential-redacted unless --raw.)\n"
        "  RabbitEarsCli <file.m3u> [--limit N]\n");
    return 0;
}
