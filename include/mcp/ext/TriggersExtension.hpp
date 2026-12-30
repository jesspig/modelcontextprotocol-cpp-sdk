#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonRpc.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/ext/Triggers.hpp>
#include <mcp/ext/WebhookSecurity.hpp>

#include <cstddef>
#include <optional>
#include <string_view>

namespace mcp {
namespace ext {

inline constexpr std::string_view kTriggersCapabilityKey =
    "io.modelcontextprotocol/triggers";

struct TriggersExtensionOptions {
    bool enabled{false};
    events::WebhookPolicy webhook_policy;
};

class MCP_API TriggersExtension {
public:
    explicit TriggersExtension(TriggersExtensionOptions options = {});
    [[nodiscard]] std::optional<JsonValue> CapabilitySettings() const;
    void Register(const std::string& id, std::vector<std::string> types,
                  std::string webhook_url);
    [[nodiscard]] bool Unregister(const std::string& id);
    [[nodiscard]] JsonValue HandleRequest(const JsonRpcRequest& req,
                                          const JsonValue& client_capabilities,
                                          std::string_view protocol_version);
    [[nodiscard]] size_t Size() const;

private:
    TriggersExtensionOptions options_;
    TriggerRegistry registry_;
};

} // namespace ext
} // namespace mcp
