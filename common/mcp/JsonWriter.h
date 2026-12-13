// SPDX-License-Identifier: GPL-3.0-or-later
//
// JsonWriter — the serializing half that core/Json.h deliberately leaves out.
//
// WHY A SEPARATE CLASS: core/Json.h is a READER for provider responses, and says so ("no
// serialization"). Agent control (MCP) is the first thing in RabbitEars that has to SPEAK JSON,
// so the writer lives beside it, in common/mcp, rather than widening the reader's contract.
//
// A streaming builder: begin/end containers, key() before each object member, value() for scalars.
// Commas are placed for you. Output is compact (no whitespace) and always valid UTF-8 JSON given
// valid UTF-8 input — every control character is escaped, so a channel name carrying U+0002 search
// markers or a stray newline cannot break the one-message-per-line framing MCP's stdio transport uses.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace rabbitears {

class JsonValue;

class JsonWriter {
public:
    JsonWriter& beginObject();
    JsonWriter& endObject();
    JsonWriter& beginArray();
    JsonWriter& endArray();

    // The next member's name. Only valid directly inside an object.
    JsonWriter& key(std::string_view k);

    JsonWriter& value(std::string_view utf8);
    JsonWriter& value(const char* utf8) { return value(std::string_view(utf8 ? utf8 : "")); }
    JsonWriter& value(const std::string& utf8) { return value(std::string_view(utf8)); }
    JsonWriter& value(const std::wstring& w);
    JsonWriter& value(long long n);
    JsonWriter& value(int n) { return value(static_cast<long long>(n)); }
    JsonWriter& value(bool b);
    JsonWriter& null();

    // A parsed value, re-serialized. A number keeps its ORIGINAL token (JsonValue stores it), so a
    // JSON-RPC id of 12345678901234567890 echoes back byte-identical rather than via a double.
    JsonWriter& value(const JsonValue& v);

    // Pre-serialized JSON, inserted verbatim. The caller vouches that it is one valid value.
    JsonWriter& raw(std::string_view json);

    const std::string& str() const { return out_; }

    // `s` as a JSON string literal, quotes included.
    static std::string quote(std::string_view utf8);

private:
    void separate();  // the comma (or nothing) before a value/key at the current depth

    std::string out_;
    // One entry per open container: whether it has had a member yet. A key() sets afterKey_ so the
    // value that follows it is not preceded by a comma.
    std::vector<bool> hasMember_;
    bool afterKey_ = false;
};

}  // namespace rabbitears
