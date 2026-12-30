#include <mcp/client/McpClient.hpp>
#include <mcp/protocol/McpSessionHandler.hpp>
#include <mcp/server/McpServer.hpp>
#include <mcp/transport/InMemoryTransport.hpp>
#include <mcp/McpTypes.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <string>
#include <string_view>
#include <thread>

using namespace mcp;

namespace {

std::string ReadInm(const JsonRpcRequest& req) {
    if (!req.meta || !req.meta->IsObject()) return {};
    if (auto* inm = req.meta->Find("ifNoneMatch"); inm && inm->IsString())
        return inm->GetString();
    auto* ext = req.meta->Find("extensions");
    if (ext && ext->IsObject()) {
        if (auto* inm = ext->Find("ifNoneMatch"); inm && inm->IsString())
            return inm->GetString();
    }
    return {};
}

} // namespace

TEST(CacheSemanticsTest, EtagCacheIsPartitionedByAuthContext) {
    SetEtagCacheEnabled(true);
    auto pair = InMemoryTransport::CreatePair();
    auto server = std::make_shared<McpSessionHandler>(
        std::move(pair.server), MakeWireCodec(std::string(kLatestProtocolVersion)));
    std::atomic<int> calls{0};
    std::atomic<bool> saw_conditional{false};
    server->SetRequestHandler(methods::kReadResource,
        [&calls, &saw_conditional](const JsonRpcRequest& req, std::promise<JsonValue> p) {
            const auto inm = ReadInm(req);
            const int call = calls.fetch_add(1) + 1;
            if (!inm.empty()) saw_conditional.store(true);
            if (inm == "etag-a") {
                JsonValue result(JsonValue::object_tag);
                result["notModified"] = JsonValue(true);
                result["etag"] = JsonValue("etag-a");
                p.set_value(std::move(result));
                return;
            }
            JsonValue result(JsonValue::object_tag);
            JsonValue arr(JsonValue::array_tag);
            JsonValue c(JsonValue::object_tag);
            c["uri"] = JsonValue("test://private");
            c["text"] = JsonValue(call == 1 ? "private-A" : "private-B");
            arr.PushBack(std::move(c));
            result["contents"] = JsonValue(std::move(arr));
            result["etag"] = JsonValue(call == 1 ? "etag-a" : "etag-b");
            p.set_value(std::move(result));
        });
    server->Start();

    std::string auth_context = "user-a";
    ClientOptions opts;
    opts.connect_mode = ConnectMode::Pin;
    opts.pin_protocol_version = std::string(kLatestProtocolVersion);
    opts.enable_etag_cache = true;
    opts.cache_auth_context = [&auth_context] { return auth_context; };
    auto client = McpClient::Create(std::move(pair.client), opts);

    CacheableRequestOptions ropts;
    ropts.cache_mode = "bypass";
    auto first = client->ReadResource("test://private", ropts);
    ASSERT_EQ(first.contents.size(), 1u);
    auto* first_text = std::get_if<TextResourceContents>(&first.contents[0]);
    ASSERT_NE(first_text, nullptr);
    EXPECT_EQ(first_text->text, "private-A");

    auth_context = "user-b";
    auto second = client->ReadResource("test://private", ropts);
    ASSERT_EQ(second.contents.size(), 1u);
    auto* second_text = std::get_if<TextResourceContents>(&second.contents[0]);
    ASSERT_NE(second_text, nullptr);
    EXPECT_EQ(second_text->text, "private-B");
    EXPECT_FALSE(saw_conditional.load());

    client->Close();
    server->Close();
    SetEtagCacheEnabled(false);
}

TEST(CacheSemanticsTest, ListChangedNotificationInvalidatesEtagCache) {
    SetEtagCacheEnabled(true);
    auto pair = InMemoryTransport::CreatePair();
    auto server = std::make_shared<McpSessionHandler>(
        std::move(pair.server), MakeWireCodec(std::string(kLatestProtocolVersion)));
    std::atomic<int> calls{0};
    server->SetRequestHandler(methods::kListTools,
        [&calls](const JsonRpcRequest& req, std::promise<JsonValue> p) {
            const auto inm = ReadInm(req);
            const int call = calls.fetch_add(1) + 1;
            if (inm == "etag-v1") {
                JsonValue result(JsonValue::object_tag);
                result["notModified"] = JsonValue(true);
                result["etag"] = JsonValue("etag-v1");
                p.set_value(std::move(result));
                return;
            }
            JsonValue result(JsonValue::object_tag);
            JsonValue arr(JsonValue::array_tag);
            JsonValue tool(JsonValue::object_tag);
            tool["name"] = JsonValue("tool-" + std::to_string(call));
            JsonValue schema(JsonValue::object_tag);
            schema["type"] = JsonValue("object");
            tool["inputSchema"] = JsonValue(std::move(schema));
            arr.PushBack(std::move(tool));
            result["tools"] = JsonValue(std::move(arr));
            result["etag"] = JsonValue("etag-v1");
            p.set_value(std::move(result));
        });
    server->Start();

    ClientOptions opts;
    opts.connect_mode = ConnectMode::Pin;
    opts.pin_protocol_version = std::string(kLatestProtocolVersion);
    opts.enable_etag_cache = true;
    auto client = McpClient::Create(std::move(pair.client), opts);

    auto first = client->ListTools();
    ASSERT_EQ(first.tools.size(), 1u);
    EXPECT_EQ(first.tools[0].name, "tool-1");

    server->SendNotification(notifications::kToolListChanged, JsonValue(JsonValue::object_tag));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    auto second = client->ListTools();
    ASSERT_EQ(second.tools.size(), 1u);
    EXPECT_EQ(second.tools[0].name, "tool-2");

    client->Close();
    server->Close();
    SetEtagCacheEnabled(false);
}

TEST(CacheSemanticsTest, ModernServerCacheHintEnforcesTtlUpperBound) {
    auto pair = InMemoryTransport::CreatePair();
    CacheHint excessive;
    excessive.ttl_ms = int64_t(25 * 3600 * 1000);
    excessive.cache_scope = std::string("private");
    ServerOptions sopts;
    sopts.protocol_version = std::string(kLatestProtocolVersion);
    sopts.cache_hints = std::map<std::string, CacheHint, std::less<>>{
        {"server/discover", excessive}};
    auto server = McpServer::Create(std::move(pair.server), sopts);
    auto client = std::make_shared<McpSessionHandler>(
        std::move(pair.client), MakeWireCodec(std::string(kLatestProtocolVersion)));
    client->Start();

    auto future = client->SendRequest(methods::kDiscover,
        SerializeDiscoverRequestParams(DiscoverRequestParams{}), {},
        std::chrono::milliseconds(2000));
    ASSERT_EQ(future.wait_for(std::chrono::seconds(3)), std::future_status::ready);
    auto resp = future.get();
    ASSERT_TRUE(resp.Contains("code"));
    EXPECT_EQ(resp["code"].GetInt(),
        static_cast<int64_t>(McpErrorCode::InvalidParams));
    ASSERT_TRUE(resp.Contains("message"));
    EXPECT_NE(resp["message"].GetString().find("ttlMs"), std::string::npos);

    server->Close();
    client->Close();
}
