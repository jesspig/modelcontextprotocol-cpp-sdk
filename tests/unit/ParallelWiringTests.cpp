#include <mcp/McpCore.hpp>
#include <mcp/McpError.hpp>
#include <mcp/Methods.hpp>
#include <mcp/ProtocolVersion.hpp>
#include <mcp/client/McpClient.hpp>
#include <mcp/client/auth/OAuthFlowClient.hpp>
#include <mcp/ext/EventsClient.hpp>
#include <mcp/ext/EventsServer.hpp>
#include <mcp/ext/EventsTypes.hpp>
#include <mcp/ext/ExtensionRegistry.hpp>
#include <mcp/ext/Middleware.hpp>
#include <mcp/server/McpServer.hpp>
#include <mcp/transport/InMemoryTransport.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

using namespace mcp;
using namespace mcp::ext;
using namespace mcp::ext::events;

namespace {

using Ctx = RequestContext<CallToolRequestParams>;

EventTypeDescriptor MakeDescriptor(std::string name) {
    EventTypeDescriptor descriptor;
    descriptor.name = std::move(name);
    descriptor.delivery = {"poll", "push"};
    descriptor.input_schema = JsonValue(JsonValue::object_tag);
    descriptor.payload_schema = JsonValue(JsonValue::object_tag);
    return descriptor;
}

ClientOptions ModernClientOptions() {
    ClientOptions options;
    options.connect_mode = ConnectMode::Pin;
    options.pin_protocol_version = std::string(kLatestProtocolVersion);
    return options;
}

} // namespace

TEST(ParallelWiringTest, ServerEventsCapabilitiesAndPollingEndToEnd) {
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    EventsOptions eopts;
    eopts.enabled = true;
    eopts.list_changed = true;
    sopts.events_options = eopts;
    auto server = McpServer::Create(std::move(pair.server), sopts);
    ASSERT_NE(server->GetEventsServer(), nullptr);
    server->RegisterEventType(MakeDescriptor("incident.created"));

    auto caps = server->GetCapabilities();
    ASSERT_TRUE(caps.extensions.has_value());
    ASSERT_TRUE(caps.extensions->count(std::string(kExtensionId)) > 0);
    EXPECT_EQ(caps.extensions->at(std::string(kExtensionId)).Find("listChanged")->GetBool(), true);

    auto cops = ModernClientOptions();
    cops.events_options = EventsClientOptions{};
    auto client = McpClient::Create(std::move(pair.client), cops);
    JsonValue list_params = JsonValue(JsonValue::object_tag);
    auto listed = client->SendRequest(std::string(kEventsList), list_params).get();
    ASSERT_TRUE(listed.Contains("events"));
    ASSERT_EQ(listed.Find("events")->GetArray().size(), 1u);
    EXPECT_EQ(listed.Find("events")->GetArray()[0].Find("name")->GetString(), "incident.created");

    JsonValue arguments = JsonValue(JsonValue::object_tag);
    auto events = client->PollEvents("incident.created", arguments);
    EXPECT_TRUE(events.empty());
    server->EmitEvent("incident.created", JsonValue::Parse(R"({"id":"INC-1"})"), "evt_1");
    events = client->PollEvents("incident.created", arguments);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0].Find("eventId")->GetString(), "evt_1");
    EXPECT_TRUE(client->PollEvents("incident.created", arguments).empty());

    client->Close();
    server->Close();
}

TEST(ParallelWiringTest, ServerMiddlewareChainRejectAndContinueEndToEnd) {
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    auto chain = std::make_shared<MiddlewareChain>();
    std::atomic<int> seen{0};
    chain->AddServer([&](const MiddlewareContext& ctx) {
        if (ctx.phase != MiddlewarePhase::kRequest) return MiddlewareResult::Continue();
        seen.fetch_add(1);
        if (ctx.method == "tools/call") {
            return MiddlewareResult::Reject("blocked by middleware", McpErrorCode::InvalidParams);
        }
        return MiddlewareResult::Continue();
    });
    sopts.middleware_chain = chain;
    auto server = McpServer::Create(std::move(pair.server), sopts);
    server->RegisterTool(McpServerTool::Create("echo",
        std::function<CallToolResult(const Ctx&)>([](const Ctx&) { return CallToolResult{}; })));

    auto client = McpClient::Create(std::move(pair.client), ModernClientOptions());
    EXPECT_THROW((void)client->CallTool("echo", JsonValue(JsonValue::object_tag)), McpError);
    EXPECT_GE(seen.load(), 1);
    auto tools = client->ListTools();
    EXPECT_EQ(tools.tools.size(), 1u);

    client->Close();
    server->Close();
}

TEST(ParallelWiringTest, ServerMiddlewareReceivesPrincipalAndNegotiatedVersion) {
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    sopts.default_principal = "alice";
    auto chain = std::make_shared<MiddlewareChain>();
    std::atomic<int> authenticated{0};
    std::mutex versions_mutex;
    std::vector<std::string> versions;
    chain->AddServer([&](const MiddlewareContext& ctx) {
        if (ctx.phase != MiddlewarePhase::kRequest) return MiddlewareResult::Continue();
        {
            std::lock_guard<std::mutex> lock(versions_mutex);
            versions.push_back(ctx.protocol_version);
        }
        if (ctx.principal != "alice") {
            return MiddlewareResult::Reject("authentication required", McpErrorCode::InvalidRequest);
        }
        authenticated.fetch_add(1);
        return MiddlewareResult::Continue();
    });
    sopts.middleware_chain = chain;
    auto server = McpServer::Create(std::move(pair.server), sopts);
    server->RegisterTool(McpServerTool::Create("echo",
        std::function<CallToolResult(const Ctx&)>([](const Ctx&) { return CallToolResult{}; })));

    auto client = McpClient::Create(std::move(pair.client), ModernClientOptions());
    auto tools = client->ListTools();
    EXPECT_EQ(tools.tools.size(), 1u);
    EXPECT_GE(authenticated.load(), 1);
    {
        std::lock_guard<std::mutex> lock(versions_mutex);
        EXPECT_NE(std::find(versions.begin(), versions.end(),
            std::string(kLatestProtocolVersion)), versions.end());
    }

    client->Close();
    server->Close();
}

TEST(ParallelWiringTest, ClientMiddlewareChainRejectsOutgoingRequest) {
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    auto server = McpServer::Create(std::move(pair.server), sopts);

    auto cops = ModernClientOptions();
    auto chain = std::make_shared<MiddlewareChain>();
    chain->AddClient([](const MiddlewareContext& ctx) {
        if (ctx.phase == MiddlewarePhase::kRequest && ctx.method == "tools/list") {
            return MiddlewareResult::Reject("client deny", McpErrorCode::InvalidParams);
        }
        return MiddlewareResult::Continue();
    });
    cops.middleware_chain = chain;
    auto client = McpClient::Create(std::move(pair.client), cops);
    EXPECT_THROW((void)client->ListTools(), McpError);

    client->Close();
    server->Close();
}

TEST(ParallelWiringTest, ServerExtensionRegistryWiredToExtensionsList) {
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    auto registry = std::make_shared<ExtensionRegistry>();
    ExtensionDescriptor descriptor;
    descriptor.id = "com.example/custom";
    descriptor.stage = ExtensionStage::kStable;
    ExtensionMethod method;
    method.extension_id = descriptor.id;
    method.name = "custom/ping";
    descriptor.methods.push_back(method);
    registry->Register(std::move(descriptor));
    sopts.extension_registry = registry;

    auto server = McpServer::Create(std::move(pair.server), sopts);
    auto caps = server->GetCapabilities();
    ASSERT_TRUE(caps.extensions.has_value());
    EXPECT_EQ(caps.extensions->count("com.example/custom"), 1u);

    auto client = McpClient::Create(std::move(pair.client), ModernClientOptions());
    auto listed = client->SendRequest(std::string(methods::kListExtensions),
        JsonValue(JsonValue::object_tag)).get();
    ASSERT_TRUE(listed.Contains("extensions"));
    ASSERT_EQ(listed.Find("extensions")->GetArray().size(), 1u);
    EXPECT_EQ(listed.Find("extensions")->GetArray()[0].Find("id")->GetString(), "com.example/custom");

    client->Close();
    server->Close();
}

TEST(ParallelWiringTest, ClientEventsAndOAuthModernEntryWiring) {
    auto pair = InMemoryTransport::CreatePair();
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    auto server = McpServer::Create(std::move(pair.server), sopts);
    auto default_client = McpClient::Create(std::move(pair.client), ModernClientOptions());
    EXPECT_EQ(default_client->GetEventsExtension(), nullptr);
    EXPECT_THROW((void)default_client->RecoverAuthChallenge(401, "Bearer"), McpError);
    default_client->Close();

    auto second = InMemoryTransport::CreatePair();
    auto second_server = McpServer::Create(std::move(second.server), sopts);
    auto cops = ModernClientOptions();
    cops.events_options = EventsClientOptions{};
    auto flow = std::make_shared<OAuthFlowClient>(OAuthFlowOptions{});
    cops.oauth_flow_client = flow;
    auto client = McpClient::Create(std::move(second.client), cops);
    ASSERT_NE(client->GetEventsExtension(), nullptr);
    const auto expected = flow->RecoverFromChallenge(401, "Bearer");
    auto outcome = client->RecoverAuthChallenge(401, "Bearer");
    EXPECT_EQ(outcome.action, expected.action);
    EXPECT_TRUE(outcome.access_token.empty());
    EXPECT_TRUE(client->MakeAuthChallengeHandler()("Bearer").empty());
    EXPECT_TRUE(client->MakeAuthChallengeHandler()(
        "Bearer error=\"insufficient_scope\", scope=\"a\"").empty());

    client->Close();
    second_server->Close();
    server->Close();
}
