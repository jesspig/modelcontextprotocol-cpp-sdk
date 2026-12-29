#include <mcp/ext/ExtensionRegistry.hpp>

#include <algorithm>
#include <utility>

namespace mcp {
namespace ext {
namespace registry_internal {

JsonValue MakeObject() {
    return JsonValue(JsonValue::object_tag);
}

JsonValue MakeArray() {
    return JsonValue(JsonValue::array_tag);
}

bool ValidIdentifierChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
}

void ValidateExtensionId(std::string_view id) {
    if (id.empty() || id.size() > 128 || id.find('/') == std::string_view::npos ||
        id.find('/') != id.rfind('/')) {
        throw McpError(McpErrorCode::InvalidParams, "invalid extension identifier");
    }
    const auto slash = id.find('/');
    const auto vendor = id.substr(0, slash);
    const auto name = id.substr(slash + 1);
    if (vendor.empty() || name.empty() || vendor.find('.') == std::string_view::npos ||
        vendor.front() == '.' || vendor.back() == '.') {
        throw McpError(McpErrorCode::InvalidParams, "invalid extension identifier");
    }
    for (char c : id) {
        if (!ValidIdentifierChar(c) && c != '/') {
            throw McpError(McpErrorCode::InvalidParams, "invalid extension identifier");
        }
    }
}

void ValidateMethodName(std::string_view name) {
    if (name.empty() || name.size() > 128 || name.front() == '/' || name.back() == '/' ||
        name.find("//") != std::string_view::npos || name.find('/') == std::string_view::npos) {
        throw McpError(McpErrorCode::InvalidParams, "invalid extension method name");
    }
    for (char c : name) {
        if (!ValidIdentifierChar(c) && c != '/') {
            throw McpError(McpErrorCode::InvalidParams, "invalid extension method name");
        }
    }
}

const char* StageName(ExtensionStage stage) {
    switch (stage) {
        case ExtensionStage::kExperimental: return "experimental";
        case ExtensionStage::kBeta: return "beta";
        case ExtensionStage::kStable: return "stable";
    }
    return "experimental";
}

void ValidateSchemaType(const JsonValue& schema, const JsonValue& value) {
    const JsonValue* type = schema.Find("type");
    if (type == nullptr || !type->IsString()) return;
    const std::string& expected = type->GetString();
    bool matches = false;
    if (expected == "object") matches = value.IsObject();
    else if (expected == "string") matches = value.IsString();
    else if (expected == "boolean") matches = value.IsBool();
    else if (expected == "integer") matches = value.IsInt();
    else if (expected == "number") matches = value.IsNumber();
    else if (expected == "array") matches = value.IsArray();
    else if (expected == "null") matches = value.IsNull();
    if (!matches) {
        throw McpError(McpErrorCode::InvalidParams, "parameter does not match schema type: " + expected);
    }
    if (expected == "object" && value.IsObject()) {
        const JsonValue* properties = schema.Find("properties");
        if (properties != nullptr && properties->IsObject()) {
            for (const auto& [key, entry] : value.GetObject()) {
                const JsonValue* property = properties->Find(key);
                if (property != nullptr && property->IsObject()) {
                    ValidateSchemaType(*property, entry);
                }
            }
        }
    }
}

void ValidateParamsAgainstSchema(const JsonValue& schema, const JsonValue& params) {
    if (!schema.IsObject() || !params.IsObject()) {
        throw McpError(McpErrorCode::InvalidParams, "params must be an object");
    }
    ValidateSchemaType(schema, params);
    const JsonValue* required = schema.Find("required");
    if (required != nullptr && required->IsArray()) {
        for (const auto& item : required->GetArray()) {
            if (item.IsString() && params.Find(item.GetString()) == nullptr) {
                throw McpError(McpErrorCode::InvalidParams,
                    "missing required parameter: " + item.GetString());
            }
        }
    }
}

} // namespace registry_internal

void ExtensionRegistry::Register(ExtensionDescriptor descriptor) {
    registry_internal::ValidateExtensionId(descriptor.id);
    for (const auto& dependency : descriptor.dependencies) {
        registry_internal::ValidateExtensionId(dependency);
        if (dependency == descriptor.id) {
            throw McpError(McpErrorCode::InvalidParams, "extension cannot depend on itself");
        }
    }
    const std::set<std::string> unique_deps(descriptor.dependencies.begin(),
                                            descriptor.dependencies.end());
    if (unique_deps.size() != descriptor.dependencies.size()) {
        throw McpError(McpErrorCode::InvalidParams, "duplicate extension dependency");
    }
    std::set<std::string> local_methods;
    for (const auto& method : descriptor.methods) {
        registry_internal::ValidateMethodName(method.name);
        if (!local_methods.insert(method.name).second) {
            throw ExtensionConflict("duplicate extension method: " + method.name);
        }
    }
    if (descriptor.capability_settings.has_value() && !descriptor.capability_settings->IsObject()) {
        throw McpError(McpErrorCode::InvalidParams, "capability settings must be an object");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (frozen_) {
        throw McpError(McpErrorCode::InvalidParams, "extension registry is frozen");
    }
    if (extensions_.count(descriptor.id) > 0) {
        throw ExtensionConflict("duplicate extension: " + descriptor.id);
    }
    for (const auto& method : descriptor.methods) {
        if (methods_.count(method.name) > 0) {
            throw ExtensionConflict("duplicate extension method: " + method.name);
        }
    }
    Entry entry;
    entry.descriptor = descriptor;
    for (const auto& method : descriptor.methods) {
        ExtensionMethod stored = method;
        stored.extension_id = descriptor.id;
        entry.methods.push_back(stored.name);
        methods_.emplace(stored.name, std::move(stored));
    }
    std::sort(entry.methods.begin(), entry.methods.end());
    extensions_.emplace(descriptor.id, std::move(entry));
}

void ExtensionRegistry::Freeze() {
    std::lock_guard<std::mutex> lock(mutex_);
    (void)ResolveOrderLocked();
    capability_snapshot_ = registry_internal::MakeObject();
    for (const auto& [id, entry] : extensions_) {
        (*capability_snapshot_)[id] = entry.descriptor.capability_settings.value_or(
            registry_internal::MakeObject());
    }
    frozen_ = true;
}

bool ExtensionRegistry::IsFrozen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return frozen_;
}

std::vector<std::string> ExtensionRegistry::ResolveOrderLocked() const {
    std::map<std::string, int> color;
    std::vector<std::string> order;
    auto visit = [&](const std::string& id, auto& self) -> void {
        const int state = color[id];
        if (state == 1) {
            throw McpError(McpErrorCode::InvalidParams, "extension dependency cycle");
        }
        if (state == 2) return;
        color[id] = 1;
        const auto it = extensions_.find(id);
        if (it == extensions_.end()) {
            throw McpError(McpErrorCode::InvalidParams, "unknown extension dependency");
        }
        for (const auto& dependency : it->second.descriptor.dependencies) {
            self(dependency, self);
        }
        color[id] = 2;
        order.push_back(id);
    };
    for (const auto& [id, entry] : extensions_) {
        (void)entry;
        visit(id, visit);
    }
    return order;
}

std::vector<std::string> ExtensionRegistry::ResolveOrder() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ResolveOrderLocked();
}

JsonValue ExtensionRegistry::BuildCapabilitySettings() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (capability_snapshot_.has_value()) return *capability_snapshot_;
    JsonValue out = registry_internal::MakeObject();
    for (const auto& [id, entry] : extensions_) {
        out[id] = entry.descriptor.capability_settings.value_or(registry_internal::MakeObject());
    }
    return out;
}

JsonValue ExtensionRegistry::BuildExtensionsListResult() const {
    std::lock_guard<std::mutex> lock(mutex_);
    JsonValue items = registry_internal::MakeArray();
    for (const auto& [id, entry] : extensions_) {
        JsonValue item = registry_internal::MakeObject();
        item["id"] = JsonValue(id);
        item["version"] = JsonValue(entry.descriptor.version);
        item["stage"] = JsonValue(registry_internal::StageName(entry.descriptor.stage));
        JsonValue dependencies = registry_internal::MakeArray();
        for (const auto& dependency : entry.descriptor.dependencies) {
            dependencies.PushBack(JsonValue(dependency));
        }
        item["dependencies"] = std::move(dependencies);
        JsonValue methods = registry_internal::MakeArray();
        for (const auto& name : entry.methods) {
            methods.PushBack(JsonValue(name));
        }
        item["methods"] = std::move(methods);
        if (entry.descriptor.capability_settings.has_value()) {
            item["capabilities"] = *entry.descriptor.capability_settings;
        }
        items.PushBack(std::move(item));
    }
    JsonValue result = registry_internal::MakeObject();
    result["resultType"] = JsonValue("complete");
    result["extensions"] = std::move(items);
    return result;
}

JsonValue ExtensionRegistry::HandleExtensionsList(const JsonRpcRequest& req,
                                                  std::string_view protocol_version) const {
    if (protocol_version < "2026-07-28" || req.method != "server/extensions/list") {
        throw McpError(McpErrorCode::MethodNotFound, "method not found: " + req.method);
    }
    return BuildExtensionsListResult();
}

std::optional<ExtensionMethod> ExtensionRegistry::FindMethod(std::string_view name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = methods_.find(std::string(name));
    if (it == methods_.end()) return std::nullopt;
    return it->second;
}

std::vector<std::string> ExtensionRegistry::Methods() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    out.reserve(methods_.size());
    for (const auto& [name, method] : methods_) {
        (void)method;
        out.push_back(name);
    }
    return out;
}

std::vector<std::string> ExtensionRegistry::MethodsFor(std::string_view extension_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = extensions_.find(std::string(extension_id));
    if (it == extensions_.end()) return {};
    return it->second.methods;
}

JsonValue ExtensionRegistry::BuildServerMethodDefinition(std::string_view name) const {
    const auto method = FindMethod(name);
    if (!method.has_value()) {
        throw McpError(McpErrorCode::MethodNotFound, "method not found: " + std::string(name));
    }
    JsonValue out = registry_internal::MakeObject();
    out["name"] = JsonValue(method->name);
    out["paramsSchema"] = method->params_schema;
    out["resultSchema"] = method->result_schema;
    return out;
}

JsonValue ExtensionRegistry::BuildClientCall(std::string_view name, JsonValue params) const {
    if (!ValidateParams(name, params)) {
        throw McpError(McpErrorCode::InvalidParams, "params do not match method schema");
    }
    JsonValue out = registry_internal::MakeObject();
    out["method"] = JsonValue(std::string(name));
    out["params"] = std::move(params);
    return out;
}

bool ExtensionRegistry::ValidateParams(std::string_view name, const JsonValue& params) const {
    const auto method = FindMethod(name);
    if (!method.has_value()) return false;
    try {
        registry_internal::ValidateParamsAgainstSchema(method->params_schema, params);
    } catch (const McpError&) {
        return false;
    }
    return true;
}

size_t ExtensionRegistry::ExtensionCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return extensions_.size();
}

} // namespace ext
} // namespace mcp
