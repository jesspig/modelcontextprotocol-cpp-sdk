#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonRpc.hpp>
#include <mcp/McpError.hpp>
#include <mcp/protocol/MessageFilter.hpp>

#include <cstddef>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {

enum class MiddlewarePhase {
    kRequest,
    kResponse,
    kNotification,
    kError,
};

enum class MiddlewareAction {
    kContinue,
    kInspect,
    kModify,
    kReject,
};

struct MiddlewareContext {
    MiddlewarePhase phase{MiddlewarePhase::kRequest};
    std::string method;
    JsonRpcMessage message;
    std::string principal;
    std::string protocol_version{"2026-07-28"};
    [[nodiscard]] static MiddlewareContext FromMessage(const JsonRpcMessage& message,
                                                       std::string_view principal = {},
                                                       std::string_view protocol_version = "2026-07-28");
};

struct MiddlewareResult {
    MiddlewareAction action{MiddlewareAction::kContinue};
    JsonRpcMessage message;
    std::optional<McpError> error;
    std::string reason;
    [[nodiscard]] static MiddlewareResult Continue();
    [[nodiscard]] static MiddlewareResult Inspect(const JsonRpcMessage& message);
    [[nodiscard]] static MiddlewareResult Modify(JsonRpcMessage message);
    [[nodiscard]] static MiddlewareResult Reject(std::string reason,
                                                 McpErrorCode code = McpErrorCode::HandlerError);
};

using ServerMiddleware = std::function<MiddlewareResult(const MiddlewareContext&)>;
using ClientMiddleware = std::function<MiddlewareResult(const MiddlewareContext&)>;
using MiddlewareHandler = ServerMiddleware;

class MCP_API MiddlewareChain {
public:
    void AddServer(ServerMiddleware middleware);
    void AddClient(ClientMiddleware middleware);
    [[nodiscard]] size_t Size() const;
    [[nodiscard]] MiddlewareResult Run(const MiddlewareContext& context,
        std::function<void(const JsonRpcMessage&)> final_handler = nullptr) const;
    [[nodiscard]] JsonRpcMessage ExecuteThrough(FilterPipeline& legacy,
        const JsonRpcMessage& message,
        std::function<void(const JsonRpcMessage&)> final_handler = nullptr,
        const MiddlewareContext& base_context = {}) const;

private:
    std::vector<MiddlewareHandler> middlewares_;
    mutable std::mutex mutex_;
};

using ServerMiddlewareChain = MiddlewareChain;
using ClientMiddlewareChain = MiddlewareChain;

MCP_API std::shared_ptr<MessageFilter> MakeMiddlewareFilter(
    std::shared_ptr<const MiddlewareChain> chain,
    std::function<void(const JsonRpcMessage& message, const McpError& error)> on_error = nullptr,
    std::function<MiddlewareContext(const JsonRpcMessage&)> context_factory = nullptr);

} // namespace ext
} // namespace mcp
