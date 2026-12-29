#include <mcp/ext/Middleware.hpp>

#include <exception>
#include <utility>

namespace mcp {
namespace ext {
namespace middleware_internal {

class MiddlewareMessageFilter final : public MessageFilter {
public:
    MiddlewareMessageFilter(
        std::shared_ptr<const MiddlewareChain> chain,
        std::function<void(const JsonRpcMessage&, const McpError&)> on_error,
        std::function<MiddlewareContext(const JsonRpcMessage&)> context_factory)
        : chain_(std::move(chain)), on_error_(std::move(on_error))
        , context_factory_(std::move(context_factory)) {}

    void Filter(const JsonRpcMessage& message, MessageFilterNext next) override {
        if (!chain_ || chain_->Size() == 0) {
            next(message);
            return;
        }
        try {
            const MiddlewareContext context = context_factory_
                ? context_factory_(message) : MiddlewareContext::FromMessage(message);
            (void)chain_->Run(context, next);
        } catch (const McpError& error) {
            if (on_error_) on_error_(message, error);
        } catch (const std::exception&) {
            if (on_error_) {
                on_error_(message, McpError(
                    McpErrorCode::HandlerError, "middleware failed"));
            }
        }
    }

private:
    std::shared_ptr<const MiddlewareChain> chain_;
    std::function<void(const JsonRpcMessage&, const McpError&)> on_error_;
    std::function<MiddlewareContext(const JsonRpcMessage&)> context_factory_;
};

} // namespace middleware_internal

MiddlewareContext MiddlewareContext::FromMessage(const JsonRpcMessage& message,
                                                  std::string_view principal,
                                                  std::string_view protocol_version) {
    MiddlewareContext context;
    context.message = message;
    context.principal = std::string(principal);
    context.protocol_version = std::string(protocol_version);
    if (const auto* request = AsRequest(message)) {
        context.phase = MiddlewarePhase::kRequest;
        context.method = request->method;
    } else if (const auto* notification = AsNotification(message)) {
        context.phase = MiddlewarePhase::kNotification;
        context.method = notification->method;
    } else if (IsResponse(message)) {
        context.phase = MiddlewarePhase::kResponse;
    } else {
        context.phase = MiddlewarePhase::kError;
    }
    return context;
}

MiddlewareResult MiddlewareResult::Continue() {
    return MiddlewareResult{MiddlewareAction::kContinue, {}, std::nullopt, {}};
}

MiddlewareResult MiddlewareResult::Inspect(const JsonRpcMessage& message) {
    return MiddlewareResult{MiddlewareAction::kInspect, message, std::nullopt, {}};
}

MiddlewareResult MiddlewareResult::Modify(JsonRpcMessage message) {
    return MiddlewareResult{MiddlewareAction::kModify, std::move(message), std::nullopt, {}};
}

MiddlewareResult MiddlewareResult::Reject(std::string reason, McpErrorCode code) {
    return MiddlewareResult{MiddlewareAction::kReject, {},
        McpError(code, reason), std::move(reason)};
}

void MiddlewareChain::AddServer(ServerMiddleware middleware) {
    std::lock_guard<std::mutex> lock(mutex_);
    middlewares_.push_back(std::move(middleware));
}

void MiddlewareChain::AddClient(ClientMiddleware middleware) {
    AddServer(std::move(middleware));
}

size_t MiddlewareChain::Size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return middlewares_.size();
}

MiddlewareResult MiddlewareChain::Run(const MiddlewareContext& context,
                                      std::function<void(const JsonRpcMessage&)> final_handler) const {
    std::vector<MiddlewareHandler> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        snapshot = middlewares_;
    }
    MiddlewareContext current = context;
    bool modified = false;
    for (const auto& middleware : snapshot) {
        if (!middleware) continue;
        const MiddlewareResult result = middleware(current);
        switch (result.action) {
            case MiddlewareAction::kContinue:
            case MiddlewareAction::kInspect:
                break;
            case MiddlewareAction::kModify:
                current = MiddlewareContext::FromMessage(result.message,
                    current.principal, current.protocol_version);
                modified = true;
                break;
            case MiddlewareAction::kReject:
                throw result.error.value_or(McpError(
                    McpErrorCode::HandlerError,
                    result.reason.empty() ? "rejected by middleware" : result.reason));
        }
    }
    if (final_handler) final_handler(current.message);
    return MiddlewareResult{modified ? MiddlewareAction::kModify : MiddlewareAction::kContinue,
                            current.message, std::nullopt, {}};
}

JsonRpcMessage MiddlewareChain::ExecuteThrough(
    FilterPipeline& legacy,
    const JsonRpcMessage& message,
    std::function<void(const JsonRpcMessage&)> final_handler,
    const MiddlewareContext& base_context) const {
    JsonRpcMessage result = message;
    bool captured = false;
    legacy.Execute(message, [&](const JsonRpcMessage& after_legacy) {
        (void)Run(MiddlewareContext::FromMessage(after_legacy,
            base_context.principal, base_context.protocol_version),
            [&](const JsonRpcMessage& after_middleware) {
                result = after_middleware;
                captured = true;
                if (final_handler) final_handler(after_middleware);
            });
    });
    return captured ? result : message;
}

std::shared_ptr<MessageFilter> MakeMiddlewareFilter(
    std::shared_ptr<const MiddlewareChain> chain,
    std::function<void(const JsonRpcMessage&, const McpError&)> on_error,
    std::function<MiddlewareContext(const JsonRpcMessage&)> context_factory) {
    return std::make_shared<middleware_internal::MiddlewareMessageFilter>(
        std::move(chain), std::move(on_error), std::move(context_factory));
}

} // namespace ext
} // namespace mcp
