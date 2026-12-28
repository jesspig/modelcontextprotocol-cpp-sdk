#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonRpc.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/ext/Apps.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {

inline constexpr std::string_view kAppsCapabilityKey = "io.modelcontextprotocol/ui";

struct AppsExtensionOptions {
    bool enabled{false};
    std::vector<std::string> mime_types{"text/html;profile=mcp-app"};
    bool emit_legacy_alias{false};
};

struct UiResourceDescriptor {
    std::string uri;
    std::string name;
    std::string mime_type{"text/html;profile=mcp-app"};
    JsonValue meta{JsonValue::object_tag};
};

struct AppsToolBinding {
    std::string tool_name;
    std::string resource_uri;
    std::vector<std::string> visibility{"model"};
};

void ValidateExtensionHeaders(const JsonValue& meta, std::string_view expected_method,
                              std::string_view expected_name);

class MCP_API AppsExtension {
public:
    explicit AppsExtension(AppsExtensionOptions options = {});
    [[nodiscard]] std::optional<JsonValue> CapabilitySettings() const;
    void RegisterResource(UiResourceDescriptor resource);
    void RegisterToolBinding(AppsToolBinding binding);
    [[nodiscard]] JsonValue ResourceMeta(const std::string& uri) const;
    [[nodiscard]] JsonValue ToolMeta(const std::string& tool_name) const;
    [[nodiscard]] bool HasResource(const std::string& uri) const;
    [[nodiscard]] bool HasToolBinding(const std::string& tool_name) const;
    void RequireClientCapability(const JsonValue& client_capabilities,
                                 std::string_view protocol_version) const;

private:
    AppsExtensionOptions options_;
    std::map<std::string, UiResourceDescriptor> resources_;
    std::map<std::string, AppsToolBinding> bindings_;
};

} // namespace ext
} // namespace mcp
