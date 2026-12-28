#include <mcp/ext/AppsExtension.hpp>
#include <mcp/ext/Apps.hpp>

#include <mcp/McpError.hpp>
#include <mcp/ProtocolVersion.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>

namespace mcp {
namespace ext {
namespace apps_final_internal {

const JsonValue* FindHeader(const JsonValue& meta, std::string_view key) {
    const JsonValue* nested = meta.Find("_meta");
    const JsonValue& scope = nested != nullptr && nested->IsObject() ? *nested : meta;
    if (const JsonValue* v = scope.Find(std::string(key))) return v;
    std::string lower(key);
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return scope.Find(lower);
}

bool IsValidOrigin(const std::string& value) {
    if (value.empty() || value.size() > 1024) return false;
    for (unsigned char c : value) {
        if (c < 0x21 || c > 0x7e || c == ';' || c == '\\' || c == '@') return false;
    }
    const size_t scheme_end = value.find("://");
    if (scheme_end == std::string::npos) return false;
    const std::string scheme = value.substr(0, scheme_end);
    if (scheme != "http" && scheme != "https" && scheme != "ws" && scheme != "wss")
        return false;
    const size_t authority_start = scheme_end + 3;
    const size_t path_start = value.find_first_of("/?", authority_start);
    const std::string authority = path_start == std::string::npos
        ? value.substr(authority_start) : value.substr(authority_start, path_start - authority_start);
    if (authority.empty() ||
        (authority.find('*') != std::string::npos &&
         authority.compare(0, 2, "*.") != 0)) return false;
    const size_t host_start = authority.compare(0, 2, "*.") == 0 ? 2 : 0;
    const size_t colon = authority.find(':', host_start);
    const std::string host = colon == std::string::npos
        ? authority.substr(host_start) : authority.substr(host_start, colon - host_start);
    if (host.empty() || host.find('*') != std::string::npos ||
        host.find('.') == std::string::npos) return false;
    if (colon != std::string::npos) {
        const std::string port = authority.substr(colon + 1);
        if (port.empty() || !std::all_of(port.begin(), port.end(), [](unsigned char c) {
                return std::isdigit(c) != 0; })) return false;
    }
    return true;
}

void ValidateUiMeta(const JsonValue& meta) {
    if (!meta.IsObject()) {
        throw McpError(McpErrorCode::InvalidParams, "ui meta must be an object");
    }
    static constexpr const char* kCspKeys[] = {
        "connectDomains", "resourceDomains", "frameDomains", "baseURIDomains"};
    static constexpr const char* kPermissionKeys[] = {
        "camera", "microphone", "geolocation", "clipboardWrite"};
    for (const auto& [key, value] : meta.GetObject()) {
        if (key == "csp") {
            if (!value.IsObject()) {
                throw McpError(McpErrorCode::InvalidParams, "ui csp must be an object");
            }
            for (const auto& [csp_key, csp_value] : value.GetObject()) {
                const bool known = std::find(std::begin(kCspKeys), std::end(kCspKeys), csp_key) !=
                    std::end(kCspKeys);
                if (!known || !csp_value.IsArray()) {
                    throw McpError(McpErrorCode::InvalidParams, "unknown or invalid ui csp entry");
                }
                for (const auto& origin : csp_value.GetArray()) {
                    if (!origin.IsString() || !IsValidOrigin(origin.GetString())) {
                        throw McpError(McpErrorCode::InvalidParams, "invalid ui csp origin");
                    }
                }
            }
        } else if (key == "permissions") {
            if (!value.IsObject()) {
                throw McpError(McpErrorCode::InvalidParams, "ui permissions must be an object");
            }
            for (const auto& [perm_key, perm_value] : value.GetObject()) {
                const bool known = std::find(std::begin(kPermissionKeys),
                    std::end(kPermissionKeys), perm_key) != std::end(kPermissionKeys);
                if (!known || !perm_value.IsObject()) {
                    throw McpError(McpErrorCode::InvalidParams, "unknown or invalid ui permission");
                }
            }
        } else if (key == "domain") {
            if (!value.IsString() || value.GetString().empty() ||
                value.GetString().find_first_of(" \t") != std::string::npos) {
                throw McpError(McpErrorCode::InvalidParams, "invalid ui domain");
            }
        } else if (key == "prefersBorder") {
            if (!value.IsBool()) {
                throw McpError(McpErrorCode::InvalidParams, "invalid ui prefersBorder");
            }
        } else {
            throw McpError(McpErrorCode::InvalidParams, "unknown ui meta key: " + key);
        }
    }
}

} // namespace apps_final_internal

void ValidateExtensionHeaders(const JsonValue& meta, std::string_view expected_method,
                              std::string_view expected_name) {
    if (const JsonValue* method = apps_final_internal::FindHeader(meta, "Mcp-Method")) {
        if (!method->IsString() || method->GetString() != expected_method) {
            throw McpError(McpErrorCode::InvalidParams, "Mcp-Method header mismatch");
        }
    }
    if (const JsonValue* name = apps_final_internal::FindHeader(meta, "Mcp-Name")) {
        if (!name->IsString() || name->GetString() != expected_name) {
            throw McpError(McpErrorCode::InvalidParams, "Mcp-Name header mismatch");
        }
    }
}

AppsExtension::AppsExtension(AppsExtensionOptions options) : options_(std::move(options)) {}

std::optional<JsonValue> AppsExtension::CapabilitySettings() const {
    if (!options_.enabled) return std::nullopt;
    JsonValue out(JsonValue::object_tag);
    JsonValue types(JsonValue::array_tag);
    for (const auto& mime : options_.mime_types) types.PushBack(JsonValue(mime));
    out["mimeTypes"] = std::move(types);
    return out;
}

void AppsExtension::RegisterResource(UiResourceDescriptor resource) {
    if (resource.uri.rfind(std::string(kAppsUriScheme), 0) != 0 ||
        resource.uri.size() <= kAppsUriScheme.size() || resource.name.empty()) {
        throw McpError(McpErrorCode::InvalidParams, "invalid ui resource descriptor");
    }
    if (std::find(options_.mime_types.begin(), options_.mime_types.end(),
                  resource.mime_type) == options_.mime_types.end()) {
        throw McpError(McpErrorCode::InvalidParams, "unsupported ui resource mime type");
    }
    apps_final_internal::ValidateUiMeta(resource.meta);
    resources_[resource.uri] = std::move(resource);
}

void AppsExtension::RegisterToolBinding(AppsToolBinding binding) {
    if (binding.tool_name.empty() || resources_.count(binding.resource_uri) == 0 ||
        binding.visibility.empty()) {
        throw McpError(McpErrorCode::InvalidParams, "invalid apps tool binding");
    }
    for (const auto& visibility : binding.visibility) {
        if (visibility != "model" && visibility != "app") {
            throw McpError(McpErrorCode::InvalidParams, "invalid apps visibility");
        }
    }
    bindings_[binding.tool_name] = std::move(binding);
}

JsonValue AppsExtension::ResourceMeta(const std::string& uri) const {
    const auto it = resources_.find(uri);
    if (it == resources_.end()) {
        throw McpError(McpErrorCode::InvalidParams, "unknown ui resource: " + uri);
    }
    return it->second.meta;
}

JsonValue AppsExtension::ToolMeta(const std::string& tool_name) const {
    const auto it = bindings_.find(tool_name);
    if (it == bindings_.end()) {
        throw McpError(McpErrorCode::InvalidParams, "unknown apps tool: " + tool_name);
    }
    JsonValue ui(JsonValue::object_tag);
    ui["resourceUri"] = JsonValue(it->second.resource_uri);
    JsonValue visibility(JsonValue::array_tag);
    for (const auto& entry : it->second.visibility) visibility.PushBack(JsonValue(entry));
    ui["visibility"] = std::move(visibility);
    JsonValue meta(JsonValue::object_tag);
    meta["ui"] = std::move(ui);
    if (options_.emit_legacy_alias) meta["ui/resourceUri"] = JsonValue(it->second.resource_uri);
    JsonValue out(JsonValue::object_tag);
    out["_meta"] = std::move(meta);
    return out;
}

bool AppsExtension::HasResource(const std::string& uri) const {
    return resources_.count(uri) > 0;
}

bool AppsExtension::HasToolBinding(const std::string& tool_name) const {
    return bindings_.count(tool_name) > 0;
}

void AppsExtension::RequireClientCapability(const JsonValue& client_capabilities,
                                            std::string_view protocol_version) const {
    if (!options_.enabled || !IsModernProtocolVersion(protocol_version)) {
        throw McpError(McpErrorCode::MethodNotFound, "mcp apps extension is unavailable");
    }
    bool declared = false;
    if (const JsonValue* extensions = client_capabilities.Find("extensions")) {
        if (extensions->IsObject()) {
            if (const JsonValue* ui = extensions->Find(std::string(kAppsCapabilityKey))) {
                declared = ui->IsObject() && ui->Find("mimeTypes") != nullptr;
            }
        }
    }
    if (declared) return;
    JsonValue required(JsonValue::object_tag);
    JsonValue settings(JsonValue::object_tag);
    JsonValue types(JsonValue::array_tag);
    for (const auto& mime : options_.mime_types) types.PushBack(JsonValue(mime));
    settings["mimeTypes"] = std::move(types);
    required[std::string(kAppsCapabilityKey)] = std::move(settings);
    JsonValue data(JsonValue::object_tag);
    data["requiredCapabilities"] = std::move(required);
    throw McpError(McpErrorCode::MissingRequiredClientCapability,
        "client must declare mcp apps capability", std::move(data));
}

} // namespace ext
} // namespace mcp
