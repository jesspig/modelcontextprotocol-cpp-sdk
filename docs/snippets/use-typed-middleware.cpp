#include <mcp/ext/Middleware.hpp>

#include <iostream>
#include <string>

using namespace mcp;
using namespace mcp::ext;

// region server-interceptor
void InstallServerMiddleware(ServerMiddlewareChain& chain) {
    chain.AddServer([](const MiddlewareContext& ctx) {
        if (ctx.phase == MiddlewarePhase::kRequest && ctx.principal.empty()) {
            return MiddlewareResult::Reject("authentication required", McpErrorCode::InvalidRequest);
        }
        return MiddlewareResult::Continue();
    });
}
// endregion

// region server-modifier
MiddlewareResult NormalizeToolArguments(const MiddlewareContext& ctx) {
    if (ctx.phase != MiddlewarePhase::kRequest) return MiddlewareResult::Continue();
    if (const auto* request = AsRequest(ctx.message); request != nullptr && request->params != nullptr) {
        JsonRpcRequest copy = *request;
        copy.params = request->params;
        return MiddlewareResult::Modify(std::move(copy));
    }
    return MiddlewareResult::Continue();
}
// endregion

// region server-audit
MiddlewareResult AuditMessage(const MiddlewareContext& ctx) {
    std::cout << static_cast<int>(ctx.phase) << ":" << ctx.method << "\n";
    return MiddlewareResult::Inspect(ctx.message);
}
// endregion

// region client-interceptor
void InstallClientMiddleware(ClientMiddlewareChain& chain) {
    chain.AddClient([](const MiddlewareContext& ctx) {
        if (ctx.phase == MiddlewarePhase::kRequest && ctx.method == "tools/call") {
            return MiddlewareResult::Reject("blocked by client policy");
        }
        return MiddlewareResult::Continue();
    });
}
// endregion

// region client-audit-and-bridge
void AuditAndBridge(ClientMiddlewareChain& client, FilterPipeline& legacy,
                    const JsonRpcMessage& message) {
    client.AddClient(AuditMessage);
    (void)client.ExecuteThrough(legacy, message);
}
// endregion
