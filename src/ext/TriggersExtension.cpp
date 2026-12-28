#include <mcp/ext/TriggersExtension.hpp>

#include <mcp/McpError.hpp>
#include <mcp/ProtocolVersion.hpp>
#include <mcp/ext/AppsExtension.hpp>

#include <string>
#include <utility>

namespace mcp {
namespace ext {
namespace triggers_final_internal {

bool IsHttpsWebhook(std::string_view url) {
    if (url.size() < 9 || url.size() > 2048 || url.compare(0, 8, "https://") != 0) return false;
    const size_t end = url.find_first_of("/?#", 8);
    const std::string_view authority = end == std::string_view::npos
        ? url.substr(8) : url.substr(8, end - 8);
    return !authority.empty() && authority.find('@') == std::string_view::npos;
}

} // namespace triggers_final_internal

TriggersExtension::TriggersExtension(TriggersExtensionOptions options)
    : options_(std::move(options)) {}

std::optional<JsonValue> TriggersExtension::CapabilitySettings() const {
    if (!options_.enabled) return std::nullopt;
    return JsonValue(JsonValue::object_tag);
}

void TriggersExtension::Register(const std::string& id, std::vector<std::string> types,
                                 std::string webhook_url) {
    if (!options_.enabled) {
        throw McpError(McpErrorCode::MethodNotFound, "triggers extension is disabled");
    }
    if (!triggers_final_internal::IsHttpsWebhook(webhook_url)) {
        throw McpError(McpErrorCode::InvalidParams, "trigger webhook must use https");
    }
    registry_.Register(id, std::move(types), std::move(webhook_url));
}

bool TriggersExtension::Unregister(const std::string& id) {
    return registry_.Unregister(id);
}

JsonValue TriggersExtension::HandleRequest(const JsonRpcRequest& req,
                                           const JsonValue& client_capabilities,
                                           std::string_view protocol_version) {
    if (!options_.enabled || !IsModernProtocolVersion(protocol_version)) {
        throw McpError(McpErrorCode::MethodNotFound, "triggers extension is unavailable");
    }
    bool declared = false;
    if (const JsonValue* extensions = client_capabilities.Find("extensions")) {
        if (extensions->IsObject() &&
            extensions->Find(std::string(kTriggersCapabilityKey)) != nullptr) declared = true;
    }
    if (!declared) {
        JsonValue required(JsonValue::object_tag);
        required[std::string(kTriggersCapabilityKey)] = JsonValue(JsonValue::object_tag);
        JsonValue data(JsonValue::object_tag);
        data["requiredCapabilities"] = std::move(required);
        throw McpError(McpErrorCode::MissingRequiredClientCapability,
            "client must declare triggers capability", std::move(data));
    }
    JsonValue params = req.params.value_or(JsonValue(JsonValue::object_tag));
    if (!params.IsObject()) {
        throw McpError(McpErrorCode::InvalidParams, "params must be an object");
    }
    ValidateExtensionHeaders(params, req.method, "");
    JsonValue out(JsonValue::object_tag);
    out["resultType"] = JsonValue("complete");
    if (req.method == "triggers/list") {
        JsonValue items(JsonValue::array_tag);
        for (const auto& entry : registry_.Snapshot()) {
            JsonValue item(JsonValue::object_tag);
            item["id"] = JsonValue(entry.first);
            JsonValue types(JsonValue::array_tag);
            for (const auto& type : entry.second.types) types.PushBack(JsonValue(type));
            item["types"] = std::move(types);
            item["webhookUrl"] = JsonValue(entry.second.webhook_url);
            items.PushBack(std::move(item));
        }
        out["triggers"] = std::move(items);
        return out;
    }
    const JsonValue* id = params.Find("id");
    if (id == nullptr || !id->IsString() || id->GetString().empty()) {
        throw McpError(McpErrorCode::InvalidParams, "invalid or missing trigger id");
    }
    if (req.method == "triggers/register") {
        const JsonValue* types = params.Find("types");
        const JsonValue* url = params.Find("webhookUrl");
        if (types == nullptr || !types->IsArray() || types->GetArray().empty() ||
            url == nullptr || !url->IsString()) {
            throw McpError(McpErrorCode::InvalidParams, "invalid trigger registration");
        }
        std::vector<std::string> type_list;
        for (const auto& entry : types->GetArray()) {
            if (!entry.IsString() || entry.GetString().empty()) {
                throw McpError(McpErrorCode::InvalidParams, "invalid trigger type");
            }
            type_list.push_back(entry.GetString());
        }
        Register(id->GetString(), std::move(type_list), url->GetString());
        out["id"] = *id;
        return out;
    }
    if (req.method == "triggers/unregister") {
        out["removed"] = JsonValue(Unregister(id->GetString()));
        return out;
    }
    throw McpError(McpErrorCode::MethodNotFound, "method not found: " + req.method);
}

size_t TriggersExtension::Size() const { return registry_.Size(); }

} // namespace ext
} // namespace mcp
