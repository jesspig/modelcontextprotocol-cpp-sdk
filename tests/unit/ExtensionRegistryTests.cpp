#include <mcp/McpError.hpp>
#include <mcp/ext/ExtensionRegistry.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace mcp;
using namespace mcp::ext;

namespace {

ExtensionMethod MakeMethod(std::string extension_id, std::string name) {
    ExtensionMethod method;
    method.extension_id = std::move(extension_id);
    method.name = std::move(name);
    method.params_schema = JsonValue::Parse(
        R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})");
    method.result_schema = JsonValue::Parse(R"({"type":"object","properties":{"id":{"type":"string"}}})");
    return method;
}

ExtensionDescriptor MakeDescriptor(std::string id,
                                   std::vector<std::string> dependencies = {},
                                   std::string method_name = {}) {
    ExtensionDescriptor descriptor;
    descriptor.id = std::move(id);
    descriptor.version = "1.2.3";
    descriptor.stage = ExtensionStage::kBeta;
    descriptor.dependencies = std::move(dependencies);
    if (method_name.empty()) {
        method_name = "alerts/" + descriptor.id.substr(descriptor.id.find('/') + 1);
    }
    descriptor.methods.push_back(MakeMethod(descriptor.id, std::move(method_name)));
    descriptor.capability_settings = JsonValue::Parse(R"({"listChanged":true})");
    return descriptor;
}

JsonRpcRequest MakeRequest(std::string method = "server/extensions/list") {
    JsonRpcRequest req;
    req.id = int64_t{1};
    req.method = std::move(method);
    return req;
}

} // namespace

TEST(ExtensionRegistryTest, RegisterDescriptorAndPublishSingleSourceMethodDefinition) {
    ExtensionRegistry registry;
    registry.Register(MakeDescriptor("com.example/alerts", {}, "alerts/subscribe"));
    EXPECT_EQ(registry.ExtensionCount(), 1u);
    EXPECT_EQ(registry.Methods(), std::vector<std::string>({"alerts/subscribe"}));
    const auto method = registry.FindMethod("alerts/subscribe");
    ASSERT_TRUE(method.has_value());
    EXPECT_EQ(method->extension_id, "com.example/alerts");

    const JsonValue server = registry.BuildServerMethodDefinition("alerts/subscribe");
    EXPECT_EQ(server.Find("name")->GetString(), "alerts/subscribe");
    EXPECT_EQ(server.Find("paramsSchema")->Dump(), method->params_schema.Dump());
    EXPECT_EQ(server.Find("resultSchema")->Dump(), method->result_schema.Dump());

    const JsonValue client = registry.BuildClientCall(
        "alerts/subscribe", JsonValue::Parse(R"({"name":"incident"})"));
    EXPECT_EQ(client.Find("method")->GetString(), "alerts/subscribe");
    EXPECT_EQ(client.Find("params")->Find("name")->GetString(), "incident");
    EXPECT_TRUE(registry.ValidateParams("alerts/subscribe",
        JsonValue::Parse(R"({"name":"incident"})")));
    EXPECT_FALSE(registry.ValidateParams("alerts/subscribe",
        JsonValue::Parse(R"({"name":42})")));
    EXPECT_THROW((void)registry.BuildClientCall("alerts/subscribe",
        JsonValue::Parse(R"({})")), McpError);
    EXPECT_FALSE(registry.FindMethod("alerts/unknown").has_value());
}

TEST(ExtensionRegistryTest, BuildCapabilitySettingsAndExtensionsListResult) {
    ExtensionRegistry registry;
    registry.Register(MakeDescriptor("com.example/alerts"));
    auto second = MakeDescriptor("io.modelcontextprotocol/events");
    second.stage = ExtensionStage::kExperimental;
    second.capability_settings = JsonValue::Parse(R"({"listChanged":false})");
    registry.Register(second);

    const JsonValue capabilities = registry.BuildCapabilitySettings();
    ASSERT_TRUE(capabilities.Find("com.example/alerts") != nullptr);
    EXPECT_EQ(capabilities.Find("com.example/alerts")->Find("listChanged")->GetBool(), true);
    EXPECT_EQ(capabilities.Find("io.modelcontextprotocol/events")->Find("listChanged")->GetBool(), false);

    const JsonValue list = registry.BuildExtensionsListResult();
    EXPECT_EQ(list.Find("resultType")->GetString(), "complete");
    const auto& items = list.Find("extensions")->GetArray();
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].Find("id")->GetString(), "com.example/alerts");
    EXPECT_EQ(items[0].Find("stage")->GetString(), "beta");
    EXPECT_EQ(items[0].Find("version")->GetString(), "1.2.3");
    EXPECT_EQ(items[1].Find("id")->GetString(), "io.modelcontextprotocol/events");
    EXPECT_EQ(items[1].Find("stage")->GetString(), "experimental");

    EXPECT_EQ(registry.HandleExtensionsList(MakeRequest()).Dump(), list.Dump());
    EXPECT_THROW((void)registry.HandleExtensionsList(MakeRequest(), "2025-11-25"), McpError);
    EXPECT_THROW((void)registry.HandleExtensionsList(MakeRequest("tools/list")), McpError);
}

TEST(ExtensionRegistryTest, DependencyTopologicalOrderAndCycleDetection) {
    ExtensionRegistry registry;
    registry.Register(MakeDescriptor("com.example/c", {"com.example/b"}));
    registry.Register(MakeDescriptor("com.example/b", {"com.example/a"}));
    registry.Register(MakeDescriptor("com.example/a"));
    EXPECT_EQ(registry.ResolveOrder(),
              std::vector<std::string>({"com.example/a", "com.example/b", "com.example/c"}));

    ExtensionRegistry cyclic;
    cyclic.Register(MakeDescriptor("com.example/a", {"com.example/b"}));
    cyclic.Register(MakeDescriptor("com.example/b", {"com.example/a"}));
    EXPECT_THROW((void)cyclic.ResolveOrder(), McpError);

    ExtensionRegistry missing;
    missing.Register(MakeDescriptor("com.example/a", {"com.example/absent"}));
    EXPECT_THROW((void)missing.ResolveOrder(), McpError);
}

TEST(ExtensionRegistryTest, RejectsDuplicateExtensionAndMethodNames) {
    ExtensionRegistry registry;
    registry.Register(MakeDescriptor("com.example/alerts", {}, "alerts/subscribe"));
    EXPECT_THROW(registry.Register(MakeDescriptor("com.example/alerts", {}, "alerts/other")),
                 ExtensionConflict);

    auto conflict = MakeDescriptor("com.example/other", {}, "alerts/subscribe");
    EXPECT_THROW(registry.Register(conflict), ExtensionConflict);

    auto duplicate_within = MakeDescriptor("com.example/dup");
    duplicate_within.methods.push_back(MakeMethod("com.example/dup", duplicate_within.methods[0].name));
    EXPECT_THROW(registry.Register(duplicate_within), ExtensionConflict);

    EXPECT_THROW(registry.Register(MakeDescriptor("no-slash")), McpError);
    EXPECT_THROW(registry.Register(MakeDescriptor("novendor/name")), McpError);
    auto bad_method = MakeDescriptor("com.example/bad");
    bad_method.methods[0].name = "badmethod";
    EXPECT_THROW(registry.Register(bad_method), McpError);
    EXPECT_EQ(registry.ExtensionCount(), 1u);
}

TEST(ExtensionRegistryTest, FreezeRejectsLateRegistrationAndKeepsCapabilitySnapshot) {
    ExtensionRegistry registry;
    registry.Register(MakeDescriptor("com.example/alerts"));
    const JsonValue expected = registry.BuildCapabilitySettings();
    EXPECT_FALSE(registry.IsFrozen());
    registry.Freeze();
    EXPECT_TRUE(registry.IsFrozen());
    EXPECT_EQ(registry.BuildCapabilitySettings().Dump(), expected.Dump());
    EXPECT_THROW(registry.Register(MakeDescriptor("com.example/late")), McpError);
    EXPECT_EQ(registry.ExtensionCount(), 1u);
}

TEST(ExtensionRegistryTest, MethodsForExtensionAndConcurrentRegistration) {
    ExtensionRegistry registry;
    auto alerts = MakeDescriptor("com.example/alerts");
    alerts.methods[0].name = "alerts/unsubscribe";
    alerts.methods.push_back(MakeMethod("com.example/alerts", "alerts/subscribe"));
    registry.Register(alerts);
    EXPECT_EQ(registry.MethodsFor("com.example/alerts"),
              std::vector<std::string>({"alerts/subscribe", "alerts/unsubscribe"}));
    EXPECT_TRUE(registry.MethodsFor("com.example/missing").empty());

    std::vector<std::thread> workers;
    for (int i = 0; i < 8; ++i) {
        workers.emplace_back([&registry, i] {
            auto descriptor = MakeDescriptor("com.example/concurrent" + std::to_string(i), {},
                                              "concurrent/method" + std::to_string(i));
            registry.Register(std::move(descriptor));
        });
    }
    for (auto& worker : workers) worker.join();
    EXPECT_EQ(registry.ExtensionCount(), 9u);
    EXPECT_EQ(registry.Methods().size(), 10u);
}

TEST(ExtensionRegistryTest, ConcurrentFreezeAndRegisterNeverFreezesInvalidDependencies) {
    for (int round = 0; round < 20; ++round) {
        ExtensionRegistry registry;
        registry.Register(MakeDescriptor("com.example/base"));
        std::atomic<bool> go{false};
        std::vector<std::thread> workers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back([&registry, &go, round, i] {
                while (!go.load()) {}
                auto descriptor = MakeDescriptor(
                    "com.example/node" + std::to_string(round) + std::to_string(i),
                    {"com.example/missing" + std::to_string(i)},
                    "node/method" + std::to_string(i));
                try {
                    registry.Register(std::move(descriptor));
                } catch (const McpError&) {
                }
            });
        }
        workers.emplace_back([&registry, &go] {
            while (!go.load()) {}
            try {
                registry.Freeze();
            } catch (const McpError&) {
            }
        });
        go.store(true);
        for (auto& worker : workers) worker.join();
        if (registry.IsFrozen()) {
            EXPECT_NO_THROW((void)registry.ResolveOrder());
            EXPECT_THROW(registry.Register(
                MakeDescriptor("com.example/after-freeze")), McpError);
        }
    }
}
