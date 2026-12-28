#include <mcp/ext/ExtensionRegistry.hpp>

#include <string>
#include <utility>

using namespace mcp;
using namespace mcp::ext;

// region define-method
ExtensionDescriptor MakeAlertDescriptor() {
    ExtensionMethod method;
    method.name = "alerts/subscribe";
    method.params_schema = JsonValue::Parse(
        R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})");
    method.result_schema = JsonValue::Parse(R"({"type":"object","properties":{"id":{"type":"string"}}})");

    ExtensionDescriptor descriptor;
    descriptor.id = "com.example/alerts";
    descriptor.version = "1.0.0";
    descriptor.stage = ExtensionStage::kBeta;
    descriptor.dependencies = {"com.example/core"};
    descriptor.methods.push_back(std::move(method));
    descriptor.capability_settings = JsonValue::Parse(R"({"listChanged":true})");
    return descriptor;
}
// endregion

// region register-and-freeze
void RegisterAndFreeze(ExtensionRegistry& registry) {
    ExtensionDescriptor core;
    core.id = "com.example/core";
    registry.Register(std::move(core));
    registry.Register(MakeAlertDescriptor());
    (void)registry.ResolveOrder();
    registry.Freeze();
}
// endregion

// region dual-end-call
void UseSingleSourceMethod(const ExtensionRegistry& registry) {
    const JsonValue server_definition = registry.BuildServerMethodDefinition("alerts/subscribe");
    const JsonValue client_call = registry.BuildClientCall(
        "alerts/subscribe", JsonValue::Parse(R"({"name":"incident"})"));
    (void)server_definition;
    (void)client_call;
}
// endregion

// region extensions-list
JsonValue AdvertiseExtensions(const ExtensionRegistry& registry) {
    const JsonValue capabilities = registry.BuildCapabilitySettings();
    (void)capabilities;
    JsonRpcRequest request;
    request.id = int64_t{1};
    request.method = "server/extensions/list";
    return registry.HandleExtensionsList(request);
}
// endregion
