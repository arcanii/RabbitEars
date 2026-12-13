// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcp/JsonWriter.h"

#include "core/Json.h"
#include "platform/Encoding.h"

namespace rabbitears {

void JsonWriter::separate() {
    if (afterKey_) {  // the value of a member: its key already placed the comma
        afterKey_ = false;
        return;
    }
    if (hasMember_.empty()) return;  // the root value
    if (hasMember_.back()) out_ += ',';
    hasMember_.back() = true;
}

JsonWriter& JsonWriter::beginObject() {
    separate();
    out_ += '{';
    hasMember_.push_back(false);
    return *this;
}

JsonWriter& JsonWriter::endObject() {
    out_ += '}';
    if (!hasMember_.empty()) hasMember_.pop_back();
    return *this;
}

JsonWriter& JsonWriter::beginArray() {
    separate();
    out_ += '[';
    hasMember_.push_back(false);
    return *this;
}

JsonWriter& JsonWriter::endArray() {
    out_ += ']';
    if (!hasMember_.empty()) hasMember_.pop_back();
    return *this;
}

JsonWriter& JsonWriter::key(std::string_view k) {
    separate();
    out_ += quote(k);
    out_ += ':';
    afterKey_ = true;
    return *this;
}

std::string JsonWriter::quote(std::string_view s) {
    static const char kHex[] = "0123456789abcdef";
    std::string q;
    q.reserve(s.size() + 2);
    q += '"';
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"':  q += "\\\""; break;
            case '\\': q += "\\\\"; break;
            case '\n': q += "\\n"; break;
            case '\r': q += "\\r"; break;
            case '\t': q += "\\t"; break;
            case '\b': q += "\\b"; break;
            case '\f': q += "\\f"; break;
            default:
                if (c < 0x20 || c == 0x7F) {
                    q += "\\u00";
                    q += kHex[c >> 4];
                    q += kHex[c & 0xF];
                } else {
                    q += ch;  // UTF-8 multi-byte sequences pass through unchanged
                }
        }
    }
    q += '"';
    return q;
}

JsonWriter& JsonWriter::value(std::string_view utf8) {
    separate();
    out_ += quote(utf8);
    return *this;
}

JsonWriter& JsonWriter::value(const std::wstring& w) { return value(std::string_view(utf8FromWide(w))); }

JsonWriter& JsonWriter::value(long long n) {
    separate();
    out_ += std::to_string(n);
    return *this;
}

JsonWriter& JsonWriter::value(bool b) {
    separate();
    out_ += b ? "true" : "false";
    return *this;
}

JsonWriter& JsonWriter::null() {
    separate();
    out_ += "null";
    return *this;
}

JsonWriter& JsonWriter::raw(std::string_view json) {
    separate();
    out_.append(json.data(), json.size());
    return *this;
}

JsonWriter& JsonWriter::value(const JsonValue& v) {
    switch (v.type()) {
        case JsonValue::Type::Null:   return null();
        case JsonValue::Type::Bool:   return value(v.asBool());
        case JsonValue::Type::Number: return raw(v.asString());  // the original token
        case JsonValue::Type::String: return value(std::string_view(v.asString()));
        case JsonValue::Type::Array:
            beginArray();
            for (const JsonValue& e : v.elements()) value(e);
            return endArray();
        case JsonValue::Type::Object:
            beginObject();
            for (const auto& m : v.members()) {
                key(m.first);
                value(m.second);
            }
            return endObject();
    }
    return null();
}

}  // namespace rabbitears
