// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcp/McpServer.h"

#include <exception>
#include <utility>

#include "core/Json.h"
#include "mcp/JsonWriter.h"

namespace rabbitears::mcp {

namespace {

// JSON-RPC 2.0 error codes.
constexpr int kParseError = -32700;
constexpr int kInvalidRequest = -32600;
constexpr int kMethodNotFound = -32601;
constexpr int kInvalidParams = -32602;
constexpr int kInternalError = -32603;

// A reply's envelope up to and including the "id" member, so callers append "result" or "error".
// `id` is echoed exactly as sent — a string stays a string, a number keeps its original token.
void openReply(JsonWriter& w, const JsonValue* id) {
    w.beginObject().key("jsonrpc").value("2.0").key("id");
    if (id) w.value(*id);
    else w.null();
}

std::string errorReply(const JsonValue* id, int code, const std::string& message) {
    JsonWriter w;
    openReply(w, id);
    w.key("error").beginObject().key("code").value(code).key("message").value(message).endObject();
    w.endObject();
    return w.str();
}

std::string resultReply(const JsonValue& id, const std::string& resultJson) {
    JsonWriter w;
    openReply(w, &id);
    w.key("result").raw(resultJson);
    w.endObject();
    return w.str();
}

}  // namespace

const std::vector<std::string>& supportedProtocolVersions() {
    static const std::vector<std::string> v = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
    return v;
}

std::string toolResult(const std::string& payloadJson) {
    JsonWriter w;
    w.beginObject()
        .key("content").beginArray()
            .beginObject().key("type").value("text").key("text").value(payloadJson).endObject()
        .endArray()
        .key("isError").value(false)
        .endObject();
    return w.str();
}

std::string toolError(const std::string& message) {
    JsonWriter w;
    w.beginObject()
        .key("content").beginArray()
            .beginObject().key("type").value("text").key("text").value(message).endObject()
        .endArray()
        .key("isError").value(true)
        .endObject();
    return w.str();
}

Server::Server(std::vector<ToolSpec> tools, ToolExecutor exec, ServerInfo info)
    : tools_(std::move(tools)), exec_(std::move(exec)), info_(std::move(info)) {}

const ToolSpec* Server::findTool(const std::string& name) const {
    for (const ToolSpec& t : tools_)
        if (name == t.name) return &t;
    return nullptr;
}

std::string Server::initialize(const JsonValue& params) {
    // Version negotiation (MCP "Lifecycle"): answer with the client's revision when we speak it,
    // else with our newest — the client then decides whether it can continue.
    const std::string asked = params["protocolVersion"].asString();
    protocolVersion_ = supportedProtocolVersions().front();
    for (const std::string& v : supportedProtocolVersions())
        if (v == asked) protocolVersion_ = v;

    JsonWriter w;
    w.beginObject()
        .key("protocolVersion").value(protocolVersion_)
        .key("capabilities").beginObject()
            .key("tools").beginObject().key("listChanged").value(false).endObject()
        .endObject()
        .key("serverInfo").beginObject()
            .key("name").value(info_.name)
            .key("title").value("RabbitEars")
            .key("version").value(info_.version)
        .endObject();
    if (!info_.instructions.empty()) w.key("instructions").value(info_.instructions);
    w.endObject();
    return w.str();
}

std::string Server::listTools() const {
    JsonWriter w;
    w.beginObject().key("tools").beginArray();
    for (const ToolSpec& t : tools_) {
        w.beginObject()
            .key("name").value(t.name)
            .key("title").value(t.title)
            .key("description").value(t.description)
            .key("inputSchema").raw(t.inputSchema)
            .key("annotations").beginObject()
                .key("title").value(t.title)
                .key("readOnlyHint").value(t.readOnly)
                .key("destructiveHint").value(t.destructive)
                .key("idempotentHint").value(t.idempotent)
                .key("openWorldHint").value(t.openWorld)
            .endObject()
            .endObject();
    }
    w.endArray().endObject();
    return w.str();
}

std::string Server::handle(const std::string& message) {
    JsonValue msg;
    if (!parseJson(message, msg)) return errorReply(nullptr, kParseError, "Parse error");
    if (msg.isArray()) return errorReply(nullptr, kInvalidRequest, "Batches are not supported");
    if (!msg.isObject()) return errorReply(nullptr, kInvalidRequest, "Invalid Request");

    const bool hasId = msg.has("id");
    const JsonValue& id = msg["id"];
    const JsonValue& methodV = msg["method"];
    if (!methodV.isString()) {
        // A response (we never send requests, so there is nothing to match it to) — or garbage.
        if (!hasId || msg.has("result") || msg.has("error")) return {};
        return errorReply(&id, kInvalidRequest, "Invalid Request");
    }
    const std::string method = methodV.asString();
    // Notifications (initialized, cancelled, …) never get a reply, whatever they are.
    if (!hasId) return {};
    if (!id.isString() && !id.isNumber()) return errorReply(nullptr, kInvalidRequest, "Invalid Request: bad id");

    const JsonValue& params = msg["params"];
    if (method == "initialize") return resultReply(id, initialize(params));
    if (method == "ping") return resultReply(id, "{}");
    if (method == "tools/list") return resultReply(id, listTools());
    if (method == "tools/call") {
        const std::string name = params["name"].asString();
        const ToolSpec* spec = findTool(name);
        if (!spec) return errorReply(&id, kInvalidParams, "Unknown tool: " + name);
        const JsonValue& args = params["arguments"];
        if (!args.isNull() && !args.isObject())
            return errorReply(&id, kInvalidParams, "arguments must be an object");
        try {
            return resultReply(id, exec_(name, args));
        } catch (const std::exception& e) {
            return errorReply(&id, kInternalError, std::string("Internal error: ") + e.what());
        } catch (...) {
            return errorReply(&id, kInternalError, "Internal error");
        }
    }
    return errorReply(&id, kMethodNotFound, "Method not found: " + method);
}

}  // namespace rabbitears::mcp
