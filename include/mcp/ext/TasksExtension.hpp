#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonRpc.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/server/McpTaskStore.hpp>

#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {

struct TasksExtensionOptions {
    bool enabled{false};
    std::optional<int64_t> default_ttl_ms;
    std::optional<int64_t> poll_interval_ms;
};

class MCP_API TasksExtension {
public:
    explicit TasksExtension(std::shared_ptr<IMcpTaskStore> store,
                            TasksExtensionOptions options = {});
    [[nodiscard]] std::optional<JsonValue> CapabilitySettings() const;
    [[nodiscard]] std::vector<std::string> SupportedMethods() const;
    [[nodiscard]] JsonValue CreateToolTask(std::string tool_name, JsonValue arguments,
                                           std::string_view principal,
                                           const std::vector<std::string>& scopes = {},
                                           std::optional<int64_t> ttl_ms = std::nullopt);
    [[nodiscard]] JsonValue HandleRequest(const JsonRpcRequest& req,
                                          std::string_view principal,
                                          const std::vector<std::string>& scopes = {},
                                          std::string_view protocol_version = "2026-07-28");
    [[nodiscard]] bool SetTaskStatus(const std::string& task_id, std::string_view principal,
                                     TaskStatus status,
                                     const std::vector<std::string>& scopes = {});
    [[nodiscard]] size_t ReclaimExpired(int64_t now_ms);
    [[nodiscard]] size_t TaskCount() const;
    [[nodiscard]] static JsonValue SerializeTask(const TaskState& state,
                                                 bool complete_result_type = true);

private:
    void RequireEnabled(std::string_view method, std::string_view principal,
                        std::string_view protocol_version) const;
    [[nodiscard]] TaskState RequireOwnedTask(const std::string& task_id,
                                             std::string_view principal,
                                             const std::vector<std::string>& scopes) const;
    [[nodiscard]] JsonValue SerializeStoredTask(const TaskState& state) const;

    std::shared_ptr<IMcpTaskStore> store_;
    TasksExtensionOptions options_;
    std::map<std::string, std::string> status_messages_;
    std::map<std::string, std::pair<std::string, JsonValue>> tool_bindings_;
    mutable std::mutex mutex_;
};

} // namespace ext
} // namespace mcp
