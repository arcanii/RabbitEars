// SPDX-License-Identifier: GPL-3.0-or-later
//
// PlaylistName — the name a playlist gets from where it came from (Add URL, Open File, RabbitEarsCli
// --import). Header-only, so the CLI's --selftest checks what the GUI uses.
//
// From a URL: the last segment of its PATH, without the query or fragment — an Xtream playlist link
// (…/get.php?username=…&password=…) carries the account's login there, and the name is shown in the
// playlist list (and in screenshots) and given to an agent (list_playlists). With no last path segment
// (http://host/?…, http://host/dir/), or when it is a script (…/get.php — every Xtream provider's, so it
// would tell two playlists apart by nothing), the host[:port] — without any user:password@ in front of it
// (mac's friendlyName keeps that: BACKLOG 🍎 (8)). Never the URL itself. A login written as the last path
// segment (…/USER/PASS) is not recognised here; the agent's view replaces such a name with the host
// (common/mcp/McpTools agentPlaylistName). From a file: its file name.
#pragma once

#include <string>

namespace rabbitears {

inline std::wstring playlistNameFromSource(const std::wstring& src, bool isUrl) {
    if (!isUrl) {
        const size_t slash = src.find_last_of(L"\\/");
        const std::wstring n = slash == std::wstring::npos ? src : src.substr(slash + 1);
        return n.empty() ? src : n;
    }
    std::wstring path = src.substr(0, src.find_first_of(L"?#"));
    std::wstring authority;
    if (const size_t scheme = path.find(L"://"); scheme != std::wstring::npos) {
        const size_t pathAt = path.find(L'/', scheme + 3);
        authority = path.substr(scheme + 3, pathAt == std::wstring::npos ? std::wstring::npos : pathAt - scheme - 3);
        path = pathAt == std::wstring::npos ? std::wstring() : path.substr(pathAt);
    }
    const size_t slash = path.find_last_of(L'/');
    const std::wstring last = slash == std::wstring::npos ? path : path.substr(slash + 1);
    auto isScript = [](const std::wstring& s) {
        if (s.size() < 4) return false;
        std::wstring ext = s.substr(s.size() - 4);
        for (wchar_t& c : ext) c = static_cast<wchar_t>(c >= L'A' && c <= L'Z' ? c + 32 : c);
        return ext == L".php";
    };
    if (!last.empty() && !isScript(last)) return last;
    if (const size_t at = authority.find_last_of(L'@'); at != std::wstring::npos) authority.erase(0, at + 1);
    return authority.empty() ? std::wstring(L"Playlist") : authority;
}

}  // namespace rabbitears
