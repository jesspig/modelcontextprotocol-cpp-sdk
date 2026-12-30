#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonRpc.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/McpError.hpp>

#include <cstddef>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {

enum class ExtensionStage {
    kExperimental,
    kBeta,
    kStable,
};

struct ExtensionMethod {
    std::string extension_id;
    std::string name;
    JsonValue params_schema{JsonValue::object_tag};
    JsonValue result_schema{JsonValue::object_tag};
    std::optional<JsonValue> capability_settings;
};

struct ExtensionDescriptor {
    std::string id;
    std::string version{"0.1.0"};
    ExtensionStage stage{ExtensionStage::kExperimental};
    std::vector<std::string> dependencies;
    std::vector<ExtensionMethod> methods;
    std::optional<JsonValue> capability_settings;
};

class MCP_API ExtensionConflict final : public McpError {
public:
    explicit ExtensionConflict(std::string message)
        : McpError(McpErrorCode::InvalidParams, std::move(message)) {}
};

class MCP_API ExtensionRegistry {
public:
    void Register(ExtensionDescriptor descriptor);
    void Freeze();
    [[nodiscard]] bool IsFrozen() const;
    [[nodiscard]] std::vector<std::string> ResolveOrder() const;
    [[nodiscard]] JsonValue BuildCapabilitySettings() const;
    [[nodiscard]] JsonValue BuildExtensionsListResult() const;
    [[nodiscard]] JsonValue HandleExtensionsList(const JsonRpcRequest& req,
                                                  std::string_view protocol_version = "2026-07-28") const;
    [[nodiscard]] std::optional<ExtensionMethod> FindMethod(std::string_view name) const;
    [[nodiscard]] std::vector<std::string> Methods() const;
    [[nodiscard]] std::vector<std::string> MethodsFor(std::string_view extension_id) const;
    [[nodiscard]] JsonValue BuildServerMethodDefinition(std::string_view name) const;
    [[nodiscard]] JsonValue BuildClientCall(std::string_view name, JsonValue params) const;
    [[nodiscard]] bool ValidateParams(std::string_view name, const JsonValue& params) const;
    [[nodiscard]] size_t ExtensionCount() const;

private:
    struct Entry {
        ExtensionDescriptor descriptor;
        std::vector<std::string> methods;
    };

    std::map<std::string, Entry> extensions_;
    std::map<std::string, ExtensionMethod> methods_;
    mutable std::mutex mutex_;
    bool frozen_{false};
    std::optional<JsonValue> capability_snapshot_;

    [[nodiscard]] std::vector<std::string> ResolveOrderLocked() const;
};

} // namespace ext
} // namespace mcp
