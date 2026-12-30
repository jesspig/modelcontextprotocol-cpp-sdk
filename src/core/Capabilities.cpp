#include <mcp/Capabilities.hpp>
#include <mcp/McpError.hpp>
#include <detail/JsonFields.hpp>
#include <detail/JsonSerializer.hpp>

namespace mcp {

namespace {

JsonValue ExtensionsObjectFromMap(const std::map<std::string, JsonValue>& extensions) {
    JsonValue obj(JsonValue::object_tag);
    for (const auto& [k, val] : extensions) obj[k] = val;
    return obj;
}

std::map<std::string, JsonValue> ExtensionsMapFromObject(const JsonValue& j) {
    std::map<std::string, JsonValue> exts;
    for (const auto& [k, val] : j.GetObject()) exts[k] = val;
    return exts;
}

}

JsonValue SerializeToolsCapability(const ToolsCapability& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, detail::kListChanged, v.list_changed);
    return obj;
}

ToolsCapability DeserializeToolsCapability(const JsonValue& j) {
    ToolsCapability v;
    detail::DeserializeOptional(j, detail::kListChanged, v.list_changed);
    return v;
}

JsonValue SerializeResourcesCapability(const ResourcesCapability& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, "subscribe", v.subscribe);
    detail::SerializeOptional(obj, detail::kListChanged, v.list_changed);
    return obj;
}

ResourcesCapability DeserializeResourcesCapability(const JsonValue& j) {
    ResourcesCapability v;
    detail::DeserializeOptional(j, "subscribe", v.subscribe);
    detail::DeserializeOptional(j, detail::kListChanged, v.list_changed);
    return v;
}

JsonValue SerializePromptsCapability(const PromptsCapability& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, detail::kListChanged, v.list_changed);
    return obj;
}

PromptsCapability DeserializePromptsCapability(const JsonValue& j) {
    PromptsCapability v;
    detail::DeserializeOptional(j, detail::kListChanged, v.list_changed);
    return v;
}

JsonValue SerializeSamplingCapability(const SamplingCapability& v) {
    JsonValue obj(JsonValue::object_tag);
    if (v.tools) obj[detail::kTools] = JsonValue(JsonValue::object_tag);
    return obj;
}

SamplingCapability DeserializeSamplingCapability(const JsonValue& j) {
    SamplingCapability v;
    if (auto* tools = j.Find(detail::kTools); tools && tools->IsObject())
        v.tools = SamplingToolsCapability{};
    return v;
}

JsonValue SerializeRootsCapability(const RootsCapability& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, detail::kListChanged, v.list_changed);
    return obj;
}

RootsCapability DeserializeRootsCapability(const JsonValue& j) {
    RootsCapability v;
    detail::DeserializeOptional(j, detail::kListChanged, v.list_changed);
    return v;
}

JsonValue SerializeElicitationCapability(const ElicitationCapability& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, "form", v.form);
    detail::SerializeOptional(obj, "url", v.url);
    return obj;
}

ElicitationCapability DeserializeElicitationCapability(const JsonValue& j) {
    ElicitationCapability v;
    detail::DeserializeOptional(j, "form", v.form);
    detail::DeserializeOptional(j, "url", v.url);
    return v;
}

JsonValue SerializeEmptyCapability(const EmptyCapability&) {
    return JsonValue(JsonValue::object_tag);
}

EmptyCapability DeserializeEmptyCapability(const JsonValue&) {
    return EmptyCapability{};
}

JsonValue SerializeTasksExtensionSettings(const TasksExtensionSettings&) {
    return JsonValue(JsonValue::object_tag);
}

TasksExtensionSettings DeserializeTasksExtensionSettings(const JsonValue&) {
    return TasksExtensionSettings{};
}

JsonValue SerializeSkillsExtensionSettings(const SkillsExtensionSettings& v) {
    JsonValue obj(JsonValue::object_tag);
    if (v.directory_read) obj[detail::kDirectoryRead] = JsonValue(true);
    return obj;
}

SkillsExtensionSettings DeserializeSkillsExtensionSettings(const JsonValue& j) {
    SkillsExtensionSettings v;
    auto* d = j.Find(detail::kDirectoryRead);
    if (d && d->IsBool()) v.directory_read = d->GetBool();
    return v;
}

JsonValue SerializeServerCapabilities(const ServerCapabilities& v) {
    JsonValue obj(JsonValue::object_tag);
    if (v.tools) obj[detail::kTools] = SerializeToolsCapability(*v.tools);
    if (v.resources) obj[detail::kResources] = SerializeResourcesCapability(*v.resources);
    if (v.prompts) obj[detail::kPrompts] = SerializePromptsCapability(*v.prompts);
    if (v.logging) obj["logging"] = SerializeEmptyCapability(*v.logging);
    if (v.sampling) obj[detail::kSampling] = SerializeSamplingCapability(*v.sampling);
    if (v.roots) obj[detail::kRoots] = SerializeRootsCapability(*v.roots);
    if (v.elicitation) obj[detail::kElicitation] = SerializeElicitationCapability(*v.elicitation);
    if (v.completions) obj["completions"] = SerializeEmptyCapability(*v.completions);
    if (v.subscriptions) obj["subscriptions"] = SerializeEmptyCapability(*v.subscriptions);
    if (v.extensions) obj[detail::kExtensions] = ExtensionsObjectFromMap(*v.extensions);
    detail::SerializeOptional(obj, detail::kExperimental, v.experimental);
    return obj;
}

ServerCapabilities DeserializeServerCapabilities(const JsonValue& j) {
    if (!j.IsObject()) {
        throw McpError(McpErrorCode::DeserializeFailed,
            "server capabilities must be a JSON object");
    }
    ServerCapabilities v;
    auto* t = j.Find(detail::kTools);
    if (t && t->IsObject()) v.tools = DeserializeToolsCapability(*t);
    auto* r = j.Find(detail::kResources);
    if (r && r->IsObject()) v.resources = DeserializeResourcesCapability(*r);
    auto* p = j.Find(detail::kPrompts);
    if (p && p->IsObject()) v.prompts = DeserializePromptsCapability(*p);
    auto* l = j.Find("logging");
    if (l && l->IsObject()) v.logging = DeserializeEmptyCapability(*l);
    auto* s = j.Find(detail::kSampling);
    if (s && s->IsObject()) v.sampling = DeserializeSamplingCapability(*s);
    auto* rt = j.Find(detail::kRoots);
    if (rt && rt->IsObject()) v.roots = DeserializeRootsCapability(*rt);
    auto* e = j.Find(detail::kElicitation);
    if (e && e->IsObject()) v.elicitation = DeserializeElicitationCapability(*e);
    auto* c = j.Find("completions");
    if (c && c->IsObject()) v.completions = DeserializeEmptyCapability(*c);
    auto* sub = j.Find("subscriptions");
    if (sub && sub->IsObject()) v.subscriptions = DeserializeEmptyCapability(*sub);
    auto* ext = j.Find(detail::kExtensions);
    if (ext && ext->IsObject()) v.extensions = ExtensionsMapFromObject(*ext);
    detail::DeserializeOptional(j, detail::kExperimental, v.experimental);
    return v;
}

JsonValue SerializeClientCapabilities(const ClientCapabilities& v) {
    JsonValue obj(JsonValue::object_tag);
    if (v.roots) obj[detail::kRoots] = SerializeRootsCapability(*v.roots);
    if (v.sampling) obj[detail::kSampling] = SerializeSamplingCapability(*v.sampling);
    if (v.elicitation) obj[detail::kElicitation] = SerializeElicitationCapability(*v.elicitation);
    if (v.extensions) obj[detail::kExtensions] = ExtensionsObjectFromMap(*v.extensions);
    detail::SerializeOptional(obj, detail::kExperimental, v.experimental);
    return obj;
}

ClientCapabilities DeserializeClientCapabilities(const JsonValue& j) {
    if (!j.IsObject()) {
        throw McpError(McpErrorCode::DeserializeFailed,
            "client capabilities must be a JSON object");
    }
    ClientCapabilities v;
    auto* rt = j.Find(detail::kRoots);
    if (rt && rt->IsObject()) v.roots = DeserializeRootsCapability(*rt);
    auto* s = j.Find(detail::kSampling);
    if (s && s->IsObject()) v.sampling = DeserializeSamplingCapability(*s);
    auto* e = j.Find(detail::kElicitation);
    if (e && e->IsObject()) v.elicitation = DeserializeElicitationCapability(*e);
    auto* ext = j.Find(detail::kExtensions);
    if (ext && ext->IsObject()) v.extensions = ExtensionsMapFromObject(*ext);
    detail::DeserializeOptional(j, detail::kExperimental, v.experimental);
    return v;
}

} // namespace mcp
