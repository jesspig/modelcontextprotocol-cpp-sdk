#include <mcp/McpError.hpp>
#include <mcp/ext/Middleware.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace mcp;
using namespace mcp::ext;

namespace {

JsonRpcMessage MakeRequest(std::string method = "tools/call", std::string arg = "a") {
    JsonRpcRequest req;
    req.id = int64_t{1};
    req.method = std::move(method);
    req.params = JsonValue::Parse(std::string(R"({"arg":")") + arg + R"("})");
    return req;
}

JsonRpcMessage MakeResponse() {
    JsonRpcResponse resp;
    resp.id = int64_t{1};
    resp.result = JsonValue::Parse(R"({"ok":true})");
    return resp;
}

JsonRpcMessage MakeNotification() {
    JsonRpcNotification note;
    note.method = "notifications/tools/list_changed";
    return note;
}

JsonRpcMessage MakeError() {
    JsonRpcErrorResponse err;
    err.id = int64_t{1};
    err.error.code = McpErrorCode::InvalidParams;
    err.error.message = "invalid";
    return err;
}

std::string RequestArg(const JsonRpcMessage& message) {
    const auto* req = AsRequest(message);
    return req == nullptr || req->params == nullptr ? std::string()
        : req->params->Find("arg")->GetString();
}

JsonRpcMessage WithRequestArg(const JsonRpcMessage& message, const std::string& arg) {
    JsonRpcRequest req = *AsRequest(message);
    req.params = JsonValue::Parse(std::string(R"({"arg":")") + arg + R"("})");
    return req;
}

} // namespace

TEST(MiddlewareTest, ResultFactoriesAndPhaseDetection) {
    EXPECT_EQ(MiddlewareContext::FromMessage(MakeRequest()).phase, MiddlewarePhase::kRequest);
    EXPECT_EQ(MiddlewareContext::FromMessage(MakeRequest()).method, "tools/call");
    EXPECT_EQ(MiddlewareContext::FromMessage(MakeResponse()).phase, MiddlewarePhase::kResponse);
    EXPECT_EQ(MiddlewareContext::FromMessage(MakeNotification()).phase, MiddlewarePhase::kNotification);
    EXPECT_EQ(MiddlewareContext::FromMessage(MakeNotification()).method, "notifications/tools/list_changed");
    EXPECT_EQ(MiddlewareContext::FromMessage(MakeError()).phase, MiddlewarePhase::kError);

    EXPECT_EQ(MiddlewareResult::Continue().action, MiddlewareAction::kContinue);
    EXPECT_EQ(MiddlewareResult::Inspect(MakeRequest()).action, MiddlewareAction::kInspect);
    EXPECT_EQ(MiddlewareResult::Modify(MakeRequest()).action, MiddlewareAction::kModify);
    const auto rejected = MiddlewareResult::Reject("blocked", McpErrorCode::InvalidParams);
    EXPECT_EQ(rejected.action, MiddlewareAction::kReject);
    ASSERT_TRUE(rejected.error.has_value());
    EXPECT_EQ(static_cast<int32_t>(rejected.error->Code()), -32602);
}

TEST(MiddlewareTest, InspectModifyAndRejectAcrossFourPhases) {
    ServerMiddlewareChain chain;
    std::vector<MiddlewarePhase> observed;
    chain.AddServer([&](const MiddlewareContext& ctx) {
        observed.push_back(ctx.phase);
        return MiddlewareResult::Inspect(ctx.message);
    });
    chain.AddServer([](const MiddlewareContext& ctx) {
        if (ctx.phase == MiddlewarePhase::kRequest) {
            return MiddlewareResult::Modify(WithRequestArg(ctx.message, RequestArg(ctx.message) + "_inspect"));
        }
        if (ctx.phase == MiddlewarePhase::kResponse) {
            return MiddlewareResult::Reject("response blocked");
        }
        if (ctx.phase == MiddlewarePhase::kNotification) {
            return MiddlewareResult::Reject("notification blocked", McpErrorCode::InvalidParams);
        }
        return MiddlewareResult::Continue();
    });
    EXPECT_EQ(chain.Size(), 2u);

    JsonRpcMessage final_message;
    const auto request_result = chain.Run(MiddlewareContext::FromMessage(MakeRequest("tools/call", "x")),
        [&](const JsonRpcMessage& msg) { final_message = msg; });
    EXPECT_EQ(request_result.action, MiddlewareAction::kModify);
    EXPECT_EQ(RequestArg(final_message), "x_inspect");

    try {
        (void)chain.Run(MiddlewareContext::FromMessage(MakeResponse()));
        FAIL() << "response rejection must propagate";
    } catch (const McpError& error) {
        EXPECT_EQ(error.Code(), McpErrorCode::HandlerError);
    }
    try {
        (void)chain.Run(MiddlewareContext::FromMessage(MakeNotification()));
        FAIL() << "notification rejection must propagate";
    } catch (const McpError& error) {
        EXPECT_EQ(error.Code(), McpErrorCode::InvalidParams);
    }
    EXPECT_NO_THROW((void)chain.Run(MiddlewareContext::FromMessage(MakeError())));
    EXPECT_EQ(observed.size(), 4u);
}

TEST(MiddlewareTest, OrderedChainAndShortCircuit) {
    ServerMiddlewareChain chain;
    std::vector<std::string> trace;
    chain.AddServer([&](const MiddlewareContext& ctx) {
        trace.push_back("first:" + RequestArg(ctx.message));
        return MiddlewareResult::Modify(WithRequestArg(ctx.message, RequestArg(ctx.message) + "|1"));
    });
    chain.AddServer([&](const MiddlewareContext& ctx) {
        trace.push_back("second:" + RequestArg(ctx.message));
        return MiddlewareResult::Modify(WithRequestArg(ctx.message, RequestArg(ctx.message) + "|2"));
    });
    chain.AddServer([&](const MiddlewareContext&) {
        trace.push_back("reject");
        return MiddlewareResult::Reject("deny");
    });
    chain.AddServer([&](const MiddlewareContext&) {
        trace.push_back("unreachable");
        return MiddlewareResult::Continue();
    });
    EXPECT_THROW((void)chain.Run(MiddlewareContext::FromMessage(MakeRequest())), McpError);
    EXPECT_EQ(trace, std::vector<std::string>({"first:a", "second:a|1", "reject"}));
}

TEST(MiddlewareTest, DefaultEmptyChainIsNoOp) {
    ServerMiddlewareChain chain;
    JsonRpcMessage passed;
    const auto result = chain.Run(MiddlewareContext::FromMessage(MakeRequest("ping", "keep")),
        [&](const JsonRpcMessage& msg) { passed = msg; });
    EXPECT_EQ(result.action, MiddlewareAction::kContinue);
    EXPECT_EQ(RequestArg(passed), "keep");

    FilterPipeline legacy;
    JsonRpcMessage through;
    const auto bridged = chain.ExecuteThrough(legacy, MakeRequest("ping", "legacy"),
        [&](const JsonRpcMessage& msg) { through = msg; });
    EXPECT_EQ(RequestArg(through), "legacy");
    EXPECT_EQ(RequestArg(bridged), "legacy");
}

TEST(MiddlewareTest, LegacyFilterPipelineRunsBeforeTypedChain) {
    class PrefixFilter final : public MessageFilter {
    public:
        void Filter(const JsonRpcMessage& message, MessageFilterNext next) override {
            next(WithRequestArg(message, RequestArg(message) + "|legacy"));
        }
    };
    FilterPipeline legacy;
    legacy.AddFilter(std::make_shared<PrefixFilter>());

    ServerMiddlewareChain typed;
    std::vector<std::string> trace;
    typed.AddServer([&](const MiddlewareContext& ctx) {
        trace.push_back(RequestArg(ctx.message));
        return MiddlewareResult::Modify(WithRequestArg(ctx.message, RequestArg(ctx.message) + "|typed"));
    });
    JsonRpcMessage final_message;
    const auto out = typed.ExecuteThrough(legacy, MakeRequest("tools/call", "start"),
        [&](const JsonRpcMessage& msg) { final_message = msg; });
    EXPECT_EQ(trace, std::vector<std::string>({"start|legacy"}));
    EXPECT_EQ(RequestArg(final_message), "start|legacy|typed");
    EXPECT_EQ(RequestArg(out), "start|legacy|typed");

    EXPECT_THROW((void)legacy.Execute(MakeRequest(), [](const JsonRpcMessage&) {
        throw McpError(McpErrorCode::InternalError, "legacy error");
    }), McpError);
}

TEST(MiddlewareTest, ClientMiddlewareAndExceptionPropagation) {
    ClientMiddlewareChain client;
    client.AddClient([](const MiddlewareContext& ctx) {
        if (ctx.method == "tools/call") {
            throw McpError(McpErrorCode::InvalidParams, "client validation");
        }
        return MiddlewareResult::Continue();
    });
    EXPECT_THROW((void)client.Run(MiddlewareContext::FromMessage(MakeRequest())), McpError);
    EXPECT_NO_THROW((void)client.Run(MiddlewareContext::FromMessage(MakeRequest("ping"))));

    client.AddClient([](const MiddlewareContext&) {
        return MiddlewareResult::Reject("client deny", McpErrorCode::ProtocolViolation);
    });
    try {
        (void)client.Run(MiddlewareContext::FromMessage(MakeRequest("ping")));
        FAIL() << "client deny must propagate";
    } catch (const McpError& error) {
        EXPECT_EQ(error.Code(), McpErrorCode::ProtocolViolation);
    }
}

TEST(MiddlewareTest, ConcurrentRunIsThreadSafe) {
    ServerMiddlewareChain chain;
    chain.AddServer([](const MiddlewareContext& ctx) {
        return MiddlewareResult::Modify(WithRequestArg(ctx.message, RequestArg(ctx.message) + "|typed"));
    });
    std::atomic<int> failures{0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 8; ++i) {
        workers.emplace_back([&chain, &failures, i] {
            const std::string tag = "t" + std::to_string(i);
            JsonRpcMessage observed;
            (void)chain.Run(MiddlewareContext::FromMessage(MakeRequest("tools/call", tag)),
                [&](const JsonRpcMessage& msg) { observed = msg; });
            if (RequestArg(observed) != tag + "|typed") ++failures;
        });
    }
    for (auto& worker : workers) worker.join();
    EXPECT_EQ(failures.load(), 0);
}

TEST(MiddlewareTest, ModifyRefreshesMethodAndPhaseAndPreservesContext) {
    ServerMiddlewareChain chain;
    std::vector<std::string> methods;
    std::vector<MiddlewarePhase> phases;
    std::vector<std::string> principals;
    std::vector<std::string> versions;
    chain.AddServer([&](const MiddlewareContext& ctx) {
        methods.push_back(ctx.method);
        phases.push_back(ctx.phase);
        principals.push_back(ctx.principal);
        versions.push_back(ctx.protocol_version);
        if (ctx.method == "tools/call") {
            JsonRpcNotification rewritten;
            rewritten.method = "notifications/tools/list_changed";
            return MiddlewareResult::Modify(rewritten);
        }
        return MiddlewareResult::Continue();
    });
    chain.AddServer([&](const MiddlewareContext& ctx) {
        methods.push_back(ctx.method);
        phases.push_back(ctx.phase);
        principals.push_back(ctx.principal);
        versions.push_back(ctx.protocol_version);
        return MiddlewareResult::Continue();
    });
    (void)chain.Run(MiddlewareContext::FromMessage(MakeRequest(), "alice", "2025-06-18"));
    EXPECT_EQ(methods, (std::vector<std::string>{
        "tools/call", "notifications/tools/list_changed"}));
    EXPECT_EQ(phases, (std::vector<MiddlewarePhase>{
        MiddlewarePhase::kRequest, MiddlewarePhase::kNotification}));
    EXPECT_EQ(principals, (std::vector<std::string>{"alice", "alice"}));
    EXPECT_EQ(versions, (std::vector<std::string>{"2025-06-18", "2025-06-18"}));
}

TEST(MiddlewareTest, MakeMiddlewareFilterUsesContextFactory) {
    auto chain = std::make_shared<ServerMiddlewareChain>();
    std::string principal;
    std::string version;
    chain->AddServer([&](const MiddlewareContext& ctx) {
        principal = ctx.principal;
        version = ctx.protocol_version;
        return MiddlewareResult::Continue();
    });
    auto filter = MakeMiddlewareFilter(chain, nullptr,
        [](const JsonRpcMessage& message) {
            return MiddlewareContext::FromMessage(message, "bob", "2025-06-18");
        });
    bool reached = false;
    filter->Filter(MakeRequest(), [&](const JsonRpcMessage&) { reached = true; });
    EXPECT_TRUE(reached);
    EXPECT_EQ(principal, "bob");
    EXPECT_EQ(version, "2025-06-18");

    auto default_filter = MakeMiddlewareFilter(chain, nullptr);
    default_filter->Filter(MakeRequest(), [](const JsonRpcMessage&) {});
    EXPECT_TRUE(principal.empty());
    EXPECT_EQ(version, "2026-07-28");
}

TEST(MiddlewareTest, ExecuteThroughPropagatesBaseContext) {
    FilterPipeline legacy;
    ServerMiddlewareChain typed;
    std::string principal;
    std::string version;
    typed.AddServer([&](const MiddlewareContext& ctx) {
        principal = ctx.principal;
        version = ctx.protocol_version;
        return MiddlewareResult::Continue();
    });
    const MiddlewareContext base =
        MiddlewareContext::FromMessage(MakeRequest(), "carol", "2025-06-18");
    (void)typed.ExecuteThrough(legacy, MakeRequest("ping"), nullptr, base);
    EXPECT_EQ(principal, "carol");
    EXPECT_EQ(version, "2025-06-18");
}
