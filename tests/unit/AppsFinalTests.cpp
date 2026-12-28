#include <mcp/McpError.hpp>
#include <mcp/ext/AppsExtension.hpp>
#include <mcp/ext/ServerCardRegistry.hpp>
#include <mcp/ext/TriggersExtension.hpp>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace mcp;
using namespace mcp::ext;

namespace {

JsonRpcRequest MakeRequest(std::string method, JsonValue params) {
    JsonRpcRequest req;
    req.id = int64_t{1};
    req.method = std::move(method);
    req.params = std::move(params);
    return req;
}

JsonValue ClientCap(std::string_view key) {
    JsonValue caps(JsonValue::object_tag);
    JsonValue extensions(JsonValue::object_tag);
    JsonValue settings(JsonValue::object_tag);
    JsonValue mimes(JsonValue::array_tag);
    mimes.PushBack(JsonValue("text/html;profile=mcp-app"));
    settings["mimeTypes"] = std::move(mimes);
    extensions[std::string(key)] = std::move(settings);
    caps["extensions"] = std::move(extensions);
    return caps;
}

ServerCard MakeCard() {
    ServerCard card;
    card.name = "com.example/demo";
    card.version = "1.0.0";
    card.description = "Demo server";
    ServerCardEndpoint endpoint;
    endpoint.url = "https://example.com/mcp";
    card.endpoints.push_back(std::move(endpoint));
    card.supported_protocol_versions = {"2026-07-28"};
    return card;
}

} // namespace

TEST(AppsFinalTest, UiResourceToolMetaAndCapabilityGating) {
    AppsExtensionOptions options;
    options.enabled = true;
    AppsExtension apps(options);
    ASSERT_TRUE(apps.CapabilitySettings().has_value());
    EXPECT_EQ(apps.CapabilitySettings()->Find("mimeTypes")->GetArray()[0].GetString(),
              "text/html;profile=mcp-app");

    UiResourceDescriptor resource;
    resource.uri = "ui://demo/dashboard";
    resource.name = "dashboard";
    resource.meta["csp"] = JsonValue(JsonValue::object_tag);
    resource.meta["csp"]["connectDomains"] = JsonValue(JsonValue::array_tag);
    resource.meta["csp"]["connectDomains"].PushBack(JsonValue("https://api.example.com"));
    resource.meta["permissions"] = JsonValue(JsonValue::object_tag);
    resource.meta["permissions"]["camera"] = JsonValue(JsonValue::object_tag);
    apps.RegisterResource(std::move(resource));
    EXPECT_TRUE(apps.HasResource("ui://demo/dashboard"));
    EXPECT_THROW((void)apps.RegisterResource(UiResourceDescriptor{}), McpError);

    apps.RegisterToolBinding({"get_dashboard", "ui://demo/dashboard", {"model", "app"}});
    const JsonValue tool_meta = apps.ToolMeta("get_dashboard");
    ASSERT_TRUE(tool_meta.Find("_meta") != nullptr);
    EXPECT_EQ(tool_meta.Find("_meta")->Find("ui")->Find("resourceUri")->GetString(),
              "ui://demo/dashboard");
    EXPECT_EQ(tool_meta.Find("_meta")->Find("ui")->Find("visibility")->GetArray().size(), 2u);
    EXPECT_EQ(apps.ResourceMeta("ui://demo/dashboard").Find("csp")->
              Find("connectDomains")->GetArray().size(), 1u);
    EXPECT_NO_THROW(apps.RequireClientCapability(ClientCap("io.modelcontextprotocol/ui"),
                                                 "2026-07-28"));
    EXPECT_THROW(apps.RequireClientCapability(JsonValue(JsonValue::object_tag),
                                              "2026-07-28"), McpError);
    EXPECT_THROW(apps.RequireClientCapability(ClientCap("io.modelcontextprotocol/ui"),
                                              "2025-11-25"), McpError);
}

TEST(AppsFinalTest, ServerCardRegistryAndCatalogEntry) {
    ServerCardRegistry registry(true);
    EXPECT_FALSE(registry.CapabilitySettings().has_value());
    EXPECT_EQ(ServerCardRegistry::MediaType(), "application/mcp-server-card+json");
    EXPECT_EQ(ServerCardRegistry::WellKnownPath(), "/.well-known/ai-catalog.json");
    registry.Register(MakeCard());
    const auto card = registry.Get("com.example/demo");
    ASSERT_TRUE(card.has_value());
    EXPECT_EQ(card->Find("name")->GetString(), "com.example/demo");
    const JsonValue entry = registry.CatalogEntry("com.example/demo",
                                                  "https://example.com/server-card");
    EXPECT_EQ(entry.Find("type")->GetString(), "application/mcp-server-card+json");
    EXPECT_EQ(entry.Find("url")->GetString(), "https://example.com/server-card");
    EXPECT_THROW((void)registry.CatalogEntry("missing", "https://example.com/c"), McpError);
    EXPECT_TRUE(registry.Remove("com.example/demo"));
}

TEST(AppsFinalTest, TriggersCapabilityHeadersAndEraGating) {
    TriggersExtensionOptions options;
    options.enabled = true;
    TriggersExtension triggers(options);
    ASSERT_TRUE(triggers.CapabilitySettings().has_value());

    JsonValue params(JsonValue::object_tag);
    params["id"] = JsonValue("t1");
    params["types"] = JsonValue(JsonValue::array_tag);
    params["types"].PushBack(JsonValue("event.created"));
    params["webhookUrl"] = JsonValue("https://example.com/hook");
    EXPECT_THROW((void)triggers.HandleRequest(MakeRequest("triggers/register", params),
        JsonValue(JsonValue::object_tag), "2026-07-28"), McpError);
    const JsonValue registered = triggers.HandleRequest(MakeRequest("triggers/register", params),
        ClientCap("io.modelcontextprotocol/triggers"), "2026-07-28");
    EXPECT_EQ(registered.Find("resultType")->GetString(), "complete");

    JsonValue mismatched = params;
    mismatched["_meta"] = JsonValue(JsonValue::object_tag);
    mismatched["_meta"]["Mcp-Method"] = JsonValue("events/poll");
    EXPECT_THROW((void)triggers.HandleRequest(MakeRequest("triggers/register", mismatched),
        ClientCap("io.modelcontextprotocol/triggers"), "2026-07-28"), McpError);
    EXPECT_THROW((void)triggers.HandleRequest(MakeRequest("triggers/list", params),
        ClientCap("io.modelcontextprotocol/triggers"), "2025-11-25"), McpError);
}
