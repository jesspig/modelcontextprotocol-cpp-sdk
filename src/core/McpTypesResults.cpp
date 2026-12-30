#include <mcp/McpTypes.hpp>
#include <mcp/Log.hpp>
#include <mcp/McpError.hpp>
#include <mcp/detail/sha256.hpp>
#include <detail/JsonFields.hpp>
#include <detail/JsonSerializer.hpp>

#include <atomic>

namespace mcp {

namespace {

constexpr int64_t kDefaultTtlMs = 0;
constexpr char kDefaultCacheScope[] = "private";
constexpr char kEtagKey[] = "etag";
constexpr size_t kEtagMaxBytes = 8u * 1024u * 1024u;
constexpr size_t kMaxElicitMultiSelectOptions = 1000;

void ValidateElicitContent(const std::optional<JsonValue>& content) {
    if (!content || !content->IsObject()) return;
    for (const auto& [key, value] : content->GetObject()) {
        (void)key;
        if (!value.IsArray()) continue;
        if (value.Size() > kMaxElicitMultiSelectOptions) {
            throw McpError(McpErrorCode::InvalidParams,
                "elicitation multi-select content exceeds 1000 options");
        }
    }
}

std::atomic<bool>& EtagEnabledFlag() {
    static std::atomic<bool> flag{false};
    return flag;
}

std::string EtagToHex(std::string_view raw) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(raw.size() * 2);
    for (unsigned char c : raw) {
        out.push_back(kHex[c >> 4]);
        out.push_back(kHex[c & 0x0f]);
    }
    return out;
}

std::optional<CacheHint> DeserializeCacheHintCompat(const JsonValue& j) {
    auto* ttl = j.Find(detail::kTTLMs);
    auto* scope = j.Find(detail::kCacheScope);
    if (ttl || scope) {
        CacheHint hint;
        if (ttl && ttl->IsInt()) hint.ttl_ms = ttl->GetInt();
        if (scope && scope->IsString()) hint.cache_scope = scope->GetString();
        return hint;
    }
    auto* ch = j.Find(detail::kCacheHint);
    if (ch) return DeserializeCacheHint(*ch);
    return std::nullopt;
}

} // anonymous namespace

void SetEtagCacheEnabled(bool enabled) {
    EtagEnabledFlag().store(enabled);
}

bool IsEtagCacheEnabled() {
    return EtagEnabledFlag().load();
}

JsonValue SerializeResultType(ResultType v) {
    switch (v) {
        case ResultType::Complete:     return JsonValue(detail::kCompleteValue);
        case ResultType::InputRequired: return JsonValue(detail::kInputRequiredValue);
        case ResultType::Task:          return JsonValue(detail::kTaskValue);
        default:
            throw McpError(McpErrorCode::InvalidParams,
                "SerializeResultType: unknown value: " + std::to_string(static_cast<int>(v)));
    }
}

ResultType DeserializeResultType(const JsonValue& j) {
    auto s = j.GetString();
    if (s == detail::kInputRequiredValue) return ResultType::InputRequired;
    if (s == detail::kTaskValue) return ResultType::Task;
    if (s == detail::kCompleteValue) return ResultType::Complete;
    throw McpError(McpErrorCode::InvalidParams,
        std::string("DeserializeResultType: unknown string: '") + s + "'");
}

namespace {

template <typename T, typename SerializeFn>
void SerializeListItems(JsonValue& obj, const char* items_key,
                        const std::vector<T>& items, SerializeFn&& ser) {
    JsonValue::Array arr;
    for (const auto& item : items) arr.push_back(ser(item));
    obj[items_key] = JsonValue(std::move(arr));
}

void WriteListResultCommon(JsonValue& obj,
                           const std::optional<std::string>& next_cursor,
                           const std::optional<CacheHint>& cache_hint,
                           const std::optional<JsonValue>& meta,
                           ResultType result_type) {
    detail::SerializeOptional(obj, detail::kNextCursor, next_cursor);
    if (cache_hint) {
        obj[detail::kCacheHint] = SerializeCacheHint(*cache_hint);
        detail::SerializeOptional(obj, detail::kTTLMs, cache_hint->ttl_ms);
        detail::SerializeOptional(obj, detail::kCacheScope, cache_hint->cache_scope);
    } else {
        obj[detail::kTTLMs] = JsonValue(kDefaultTtlMs);
        obj[detail::kCacheScope] = JsonValue(kDefaultCacheScope);
    }
    detail::SerializeOptional(obj, detail::kMeta, meta);
    obj[detail::kResultType] = SerializeResultType(result_type);
    if (IsEtagCacheEnabled()) {
        std::string payload = obj.Dump();
        if (payload.size() <= kEtagMaxBytes) {
            obj[kEtagKey] = JsonValue(EtagToHex(detail::Sha256::Hash(payload)));
        }
    }
}

template <typename T, typename DeserializeFn>
std::vector<T> DeserializeListItems(const JsonValue& j, const char* items_key,
                                    DeserializeFn&& deser) {
    std::vector<T> result;
    auto* v = j.Find(items_key);
    if (v && v->IsArray()) {
        for (const auto& elem : v->GetArray()) result.push_back(deser(elem));
    }
    return result;
}

void ReadListResultCommon(const JsonValue& j,
                          std::optional<std::string>* next_cursor,
                          std::optional<CacheHint>& cache_hint,
                          std::optional<JsonValue>& meta,
                          ResultType& result_type) {
    if (next_cursor) detail::DeserializeOptional(j, detail::kNextCursor, *next_cursor);
    cache_hint = DeserializeCacheHintCompat(j);
    detail::DeserializeOptional(j, detail::kMeta, meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) result_type = DeserializeResultType(*rt);
}

std::optional<InputRequiredResult> ReadInputRequiredFields(const JsonValue& j,
                                                           ResultType& result_type) {
    auto* requests = j.Find(detail::kInputRequests);
    if (!requests && result_type != ResultType::InputRequired) return std::nullopt;
    InputRequiredResult ir;
    if (requests) ir.input_requests = DeserializeInputRequests(*requests);
    detail::DeserializeOptional(j, detail::kRequestState, ir.request_state);
    result_type = ResultType::InputRequired;
    return ir;
}

} // anonymous namespace

JsonValue SerializeEmptyResult(const EmptyResult& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

EmptyResult DeserializeEmptyResult(const JsonValue& j) {
    EmptyResult v;
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    return v;
}

JsonValue SerializeCacheableResult(const CacheableResult& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    detail::SerializeOptional(obj, kEtagKey, v.etag);
    return obj;
}

CacheableResult DeserializeCacheableResult(const JsonValue& j) {
    CacheableResult v;
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    detail::DeserializeOptional(j, kEtagKey, v.etag);
    return v;
}

JsonValue SerializeCallToolResult(const CallToolResult& v) {
    JsonValue obj(JsonValue::object_tag);
    {
        JsonValue::Array arr;
        for (const auto& c : v.content) arr.push_back(SerializeContentVariant(c));
        obj[detail::kContent] = JsonValue(std::move(arr));
    }
    obj["isError"] = JsonValue(v.is_error);
    detail::SerializeOptional(obj, detail::kStructuredContent, v.structured_content);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    if (v.input_required) {
        obj[detail::kInputRequests] = SerializeInputRequests(v.input_required->input_requests);
        obj[detail::kResultType] = JsonValue(detail::kInputRequiredValue);
        detail::SerializeOptional(obj, detail::kRequestState, v.input_required->request_state);
    } else {
        obj[detail::kResultType] = SerializeResultType(v.result_type);
    }
    return obj;
}

CallToolResult DeserializeCallToolResult(const JsonValue& j) {
    CallToolResult v;
    auto* content = j.Find(detail::kContent);
    if (content && content->IsArray()) {
        std::vector<ContentVariant> vec;
        for (const auto& cv : content->GetArray()) vec.push_back(DeserializeContentVariant(cv));
        v.content = std::move(vec);
    }
    auto* isErr = j.Find("isError");
    if (isErr && isErr->IsBool()) v.is_error = isErr->GetBool();
    detail::DeserializeOptional(j, detail::kStructuredContent, v.structured_content);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    v.input_required = ReadInputRequiredFields(j, v.result_type);
    return v;
}

JsonValue SerializeListToolsResult(const ListToolsResult& v) {
    JsonValue obj(JsonValue::object_tag);
    SerializeListItems(obj, detail::kTools, v.tools, SerializeTool);
    WriteListResultCommon(obj, v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return obj;
}

ListToolsResult DeserializeListToolsResult(const JsonValue& j) {
    ListToolsResult v;
    v.tools = DeserializeListItems<Tool>(j, detail::kTools, DeserializeTool);
    ReadListResultCommon(j, &v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return v;
}

JsonValue SerializeListResourcesResult(const ListResourcesResult& v) {
    JsonValue obj(JsonValue::object_tag);
    SerializeListItems(obj, detail::kResources, v.resources, SerializeResource);
    WriteListResultCommon(obj, v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return obj;
}

ListResourcesResult DeserializeListResourcesResult(const JsonValue& j) {
    ListResourcesResult v;
    v.resources = DeserializeListItems<Resource>(j, detail::kResources, DeserializeResource);
    ReadListResultCommon(j, &v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return v;
}

JsonValue SerializeListResourceTemplatesResult(const ListResourceTemplatesResult& v) {
    JsonValue obj(JsonValue::object_tag);
    SerializeListItems(obj, detail::kResourceTemplates, v.resource_templates, SerializeResourceTemplate);
    WriteListResultCommon(obj, v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return obj;
}

ListResourceTemplatesResult DeserializeListResourceTemplatesResult(const JsonValue& j) {
    ListResourceTemplatesResult v;
    v.resource_templates = DeserializeListItems<ResourceTemplate>(j, detail::kResourceTemplates, DeserializeResourceTemplate);
    ReadListResultCommon(j, &v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return v;
}

JsonValue SerializeReadResourceResult(const ReadResourceResult& v) {
    JsonValue obj(JsonValue::object_tag);
    SerializeListItems(obj, detail::kContents, v.contents, SerializeResourceContents);
    WriteListResultCommon(obj, std::nullopt, v.cache_hint, v.meta,
        v.input_required ? ResultType::InputRequired : v.result_type);
    if (v.input_required) {
        obj[detail::kInputRequests] = SerializeInputRequests(v.input_required->input_requests);
        detail::SerializeOptional(obj, detail::kRequestState, v.input_required->request_state);
    }
    return obj;
}

ReadResourceResult DeserializeReadResourceResult(const JsonValue& j) {
    ReadResourceResult v;
    v.contents = DeserializeListItems<ResourceContents>(j, detail::kContents, DeserializeResourceContents);
    ReadListResultCommon(j, nullptr, v.cache_hint, v.meta, v.result_type);
    v.input_required = ReadInputRequiredFields(j, v.result_type);
    return v;
}

JsonValue SerializeListPromptsResult(const ListPromptsResult& v) {
    JsonValue obj(JsonValue::object_tag);
    SerializeListItems(obj, detail::kPrompts, v.prompts, SerializePrompt);
    WriteListResultCommon(obj, v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return obj;
}

ListPromptsResult DeserializeListPromptsResult(const JsonValue& j) {
    ListPromptsResult v;
    v.prompts = DeserializeListItems<Prompt>(j, detail::kPrompts, DeserializePrompt);
    ReadListResultCommon(j, &v.next_cursor, v.cache_hint, v.meta, v.result_type);
    return v;
}

JsonValue SerializeGetPromptResult(const GetPromptResult& v) {
    JsonValue obj(JsonValue::object_tag);
    {
        JsonValue::Array arr;
        for (const auto& msg : v.messages) arr.push_back(SerializePromptMessage(msg));
        obj[detail::kMessages] = JsonValue(std::move(arr));
    }
    detail::SerializeOptional(obj, detail::kDescription, v.description);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    if (v.input_required) {
        obj[detail::kInputRequests] = SerializeInputRequests(v.input_required->input_requests);
        obj[detail::kResultType] = JsonValue(detail::kInputRequiredValue);
        detail::SerializeOptional(obj, detail::kRequestState, v.input_required->request_state);
    } else {
        obj[detail::kResultType] = SerializeResultType(v.result_type);
    }
    return obj;
}

GetPromptResult DeserializeGetPromptResult(const JsonValue& j) {
    GetPromptResult v;
    auto* msgs = j.Find(detail::kMessages);
    if (msgs && msgs->IsArray()) {
        std::vector<PromptMessage> vec;
        for (const auto& mv : msgs->GetArray()) vec.push_back(DeserializePromptMessage(mv));
        v.messages = std::move(vec);
    }
    detail::DeserializeOptional(j, detail::kDescription, v.description);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    v.input_required = ReadInputRequiredFields(j, v.result_type);
    return v;
}

JsonValue SerializeCompleteResult(const CompleteResult& v) {
    JsonValue obj(JsonValue::object_tag);
    obj["completion"] = v.completion;
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    return obj;
}

CompleteResult DeserializeCompleteResult(const JsonValue& j) {
    CompleteResult v;
    v.completion = j["completion"];
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    return v;
}

JsonValue SerializeInitializeResult(const InitializeResult& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kProtocolVersion] = JsonValue(v.protocol_version);
    obj[detail::kCapabilities] = SerializeServerCapabilities(v.capabilities);
    obj[detail::kServerInfo] = SerializeImplementation(v.server_info);
    detail::SerializeOptional(obj, detail::kInstructions, v.instructions);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    return obj;
}

InitializeResult DeserializeInitializeResult(const JsonValue& j) {
    InitializeResult v;
    v.protocol_version = j[detail::kProtocolVersion].GetString();
    v.capabilities = DeserializeServerCapabilities(j[detail::kCapabilities]);
    v.server_info = DeserializeImplementation(j[detail::kServerInfo]);
    detail::DeserializeOptional(j, detail::kInstructions, v.instructions);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    return v;
}

JsonValue SerializeDiscoverResult(const DiscoverResult& v) {
    JsonValue obj(JsonValue::object_tag);
    {
        JsonValue::Array arr;
        for (const auto& sv : v.supported_versions) arr.push_back(JsonValue(sv));
        obj[detail::kSupportedVersions] = JsonValue(std::move(arr));
    }
    obj[detail::kCapabilities] = SerializeServerCapabilities(v.capabilities);
    obj[detail::kServerInfo] = SerializeImplementation(v.server_info);
    detail::SerializeOptional(obj, detail::kInstructions, v.instructions);
    if (v.cache_hint) {
        obj[detail::kCacheHint] = SerializeCacheHint(*v.cache_hint);
        detail::SerializeOptional(obj, detail::kTTLMs, v.cache_hint->ttl_ms);
        detail::SerializeOptional(obj, detail::kCacheScope, v.cache_hint->cache_scope);
    } else {
        obj[detail::kTTLMs] = JsonValue(kDefaultTtlMs);
        obj[detail::kCacheScope] = JsonValue(kDefaultCacheScope);
    }
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    return obj;
}

DiscoverResult DeserializeDiscoverResult(const JsonValue& j) {
    DiscoverResult v;
    auto* sv = j.Find(detail::kSupportedVersions);
    if (sv && sv->IsArray()) {
        std::vector<std::string> versions;
        for (const auto& ve : sv->GetArray()) versions.push_back(ve.GetString());
        v.supported_versions = std::move(versions);
    }
    v.capabilities = DeserializeServerCapabilities(j[detail::kCapabilities]);
    if (auto* si = j.Find(detail::kServerInfo); si) {
        v.server_info = DeserializeImplementation(*si);
    } else if (auto* meta = j.Find(detail::kMeta); meta && meta->IsObject()) {
        if (auto* msi = meta->Find(detail::kMetaServerInfoKey); msi)
            v.server_info = DeserializeImplementation(*msi);
    }
    detail::DeserializeOptional(j, detail::kInstructions, v.instructions);
    v.cache_hint = DeserializeCacheHintCompat(j);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    return v;
}

JsonValue SerializeInputRequest(const InputRequest& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kMethod] = JsonValue(v.method);
    if (!v.params.IsObject() || !v.params.Empty()) {
        obj[detail::kParams] = v.params;
    }
    return obj;
}

InputRequest DeserializeInputRequest(const JsonValue& j) {
    if (!j.IsObject()) {
        throw McpError(McpErrorCode::InvalidParams,
            "DeserializeInputRequest: input request must be an object");
    }
    auto* method = j.Find(detail::kMethod);
    if (!method || !method->IsString() || method->GetString().empty()) {
        throw McpError(McpErrorCode::InvalidParams,
            "DeserializeInputRequest: missing non-empty string 'method'");
    }
    InputRequest v;
    v.method = method->GetString();
    auto* params = j.Find(detail::kParams);
    if (!params || params->IsNull()) {
        v.params = JsonValue(JsonValue::object_tag);
    } else {
        if (!params->IsObject()) {
            throw McpError(McpErrorCode::InvalidParams,
                "DeserializeInputRequest: method '" + method->GetString() +
                "' has a non-object 'params'");
        }
        v.params = *params;
    }
    return v;
}

JsonValue SerializeInputRequests(const InputRequests& v) {
    JsonValue obj(JsonValue::object_tag);
    for (const auto& [key, request] : v) obj[key] = SerializeInputRequest(request);
    return obj;
}

InputRequests DeserializeInputRequests(const JsonValue& j) {
    if (!j.IsObject()) {
        throw McpError(McpErrorCode::InvalidParams,
            "DeserializeInputRequests: inputRequests must be an object");
    }
    InputRequests v;
    for (const auto& [key, request] : j.GetObject())
        v[key] = DeserializeInputRequest(request);
    return v;
}

JsonValue SerializeInputRequiredResult(const InputRequiredResult& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kInputRequests] = SerializeInputRequests(v.input_requests);
    obj[detail::kResultType] = JsonValue(detail::kInputRequiredValue);
    detail::SerializeOptional(obj, detail::kRequestState, v.request_state);
    return obj;
}

InputRequiredResult DeserializeInputRequiredResult(const JsonValue& j) {
    InputRequiredResult v;
    if (auto* requests = j.Find(detail::kInputRequests); requests)
        v.input_requests = DeserializeInputRequests(*requests);
    detail::DeserializeOptional(j, detail::kRequestState, v.request_state);
    return v;
}

JsonValue SerializeElicitResult(const ElicitResult& v) {
    ValidateElicitContent(v.content);
    JsonValue obj(JsonValue::object_tag);
    if (v.action.empty()) {
        MCP_LOG(Warning,
            "elicitation result without action serialized as cancel until 0.4.0");
        obj["action"] = JsonValue("cancel");
    } else {
        obj["action"] = JsonValue(v.action);
    }
    detail::SerializeOptional(obj, "content", v.content);
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

ElicitResult DeserializeElicitResult(const JsonValue& j) {
    ElicitResult v;
    auto* action = j.Find("action");
    if (action && action->IsString()) v.action = action->GetString();
    detail::DeserializeOptional(j, "content", v.content);
    ValidateElicitContent(v.content);
    auto* rt = j.Find(detail::kResultType);
    if (rt) v.result_type = DeserializeResultType(*rt);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeCreateMessageResult(const CreateMessageResult& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kRole] = JsonValue(v.role);
    if (v.contents) {
        JsonValue::Array arr;
        for (const auto& c : *v.contents) arr.push_back(SerializeContentVariant(c));
        obj[detail::kContent] = JsonValue(std::move(arr));
    } else {
        obj[detail::kContent] = SerializeContentVariant(v.content);
    }
    obj["model"] = JsonValue(v.model);
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    detail::SerializeOptional(obj, detail::kStopReason, v.stop_reason);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

JsonValue SerializeListRootsResult(const ListRootsResult& v) {
    JsonValue obj(JsonValue::object_tag);
    {
        JsonValue::Array arr;
        for (const auto& r : v.roots) arr.push_back(SerializeRoot(r));
        obj[detail::kRoots] = JsonValue(std::move(arr));
    }
    obj[detail::kResultType] = SerializeResultType(v.result_type);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

} // namespace mcp
