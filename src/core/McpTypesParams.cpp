#include <mcp/McpTypes.hpp>
#include <mcp/McpError.hpp>
#include <mcp/ProtocolVersion.hpp>
#include <detail/JsonFields.hpp>
#include <detail/JsonSerializer.hpp>

#include <algorithm>
#include <string_view>

namespace mcp {

JsonValue SerializePaginatedRequestParams(const PaginatedRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, "cursor", v.cursor);
    if (v.meta) obj[detail::kMeta] = SerializeRequestMeta(*v.meta);
    return obj;
}

PaginatedRequestParams DeserializePaginatedRequestParams(const JsonValue& j) {
    PaginatedRequestParams v;
    detail::DeserializeOptional(j, "cursor", v.cursor);
    auto* m = j.Find(detail::kMeta);
    if (m) v.meta = DeserializeRequestMeta(*m);
    return v;
}

JsonValue SerializeResourceRequestParams(const ResourceRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kUri] = JsonValue(v.uri);
    if (v.meta) obj[detail::kMeta] = SerializeRequestMeta(*v.meta);
    detail::SerializeOptional(obj, detail::kInputResponses, v.input_responses);
    detail::SerializeOptional(obj, detail::kRequestState, v.request_state);
    return obj;
}

ResourceRequestParams DeserializeResourceRequestParams(const JsonValue& j) {
    ResourceRequestParams v;
    v.uri = j[detail::kUri].GetString();
    auto* m = j.Find(detail::kMeta);
    if (m) v.meta = DeserializeRequestMeta(*m);
    detail::DeserializeOptional(j, detail::kInputResponses, v.input_responses);
    detail::DeserializeOptional(j, detail::kRequestState, v.request_state);
    return v;
}

JsonValue SerializeCallToolRequestParams(const CallToolRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kName] = JsonValue(v.name);
    detail::SerializeOptional(obj, detail::kArguments, v.arguments);
    if (v.meta) obj[detail::kMeta] = SerializeRequestMeta(*v.meta);
    detail::SerializeOptional(obj, detail::kInputResponses, v.input_responses);
    detail::SerializeOptional(obj, detail::kRequestState, v.request_state);
    return obj;
}

CallToolRequestParams DeserializeCallToolRequestParams(const JsonValue& j) {
    CallToolRequestParams v;
    v.name = j[detail::kName].GetString();
    detail::DeserializeOptional(j, detail::kArguments, v.arguments);
    auto* m = j.Find(detail::kMeta);
    if (m) v.meta = DeserializeRequestMeta(*m);
    detail::DeserializeOptional(j, detail::kInputResponses, v.input_responses);
    detail::DeserializeOptional(j, detail::kRequestState, v.request_state);
    return v;
}

GetPromptRequestParams DeserializeGetPromptRequestParams(const JsonValue& j) {
    GetPromptRequestParams v;
    v.name = j[detail::kName].GetString();
    detail::DeserializeOptional(j, detail::kArguments, v.arguments);
    auto* m = j.Find(detail::kMeta);
    if (m) v.meta = DeserializeRequestMeta(*m);
    detail::DeserializeOptional(j, detail::kInputResponses, v.input_responses);
    detail::DeserializeOptional(j, detail::kRequestState, v.request_state);
    return v;
}

JsonValue SerializeCompleteRequestParams(const CompleteRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    obj["ref"] = v.ref;
    JsonValue argument(JsonValue::object_tag);
    argument["name"] = JsonValue(v.argument_name);
    argument["value"] = JsonValue(v.argument_value);
    obj["argument"] = std::move(argument);
    if (!v.context_arguments.empty()) {
        JsonValue arguments(JsonValue::object_tag);
        for (const auto& entry : v.context_arguments) {
            arguments[entry.first] = JsonValue(entry.second);
        }
        JsonValue context(JsonValue::object_tag);
        context[detail::kArguments] = std::move(arguments);
        obj["context"] = std::move(context);
    }
    if (v.meta) obj[detail::kMeta] = SerializeRequestMeta(*v.meta);
    return obj;
}

CompleteRequestParams DeserializeCompleteRequestParams(const JsonValue& j) {
    CompleteRequestParams v;
    if (auto* r = j.Find("ref")) v.ref = *r;
    if (auto* a = j.Find("argument"); a && a->IsObject()) {
        if (auto* n = a->Find("name"); n && n->IsString()) v.argument_name = n->GetString();
        if (auto* val = a->Find("value"); val && val->IsString()) v.argument_value = val->GetString();
    } else {
        if (auto* n = j.Find("argumentName"); n && n->IsString()) v.argument_name = n->GetString();
        if (auto* val = j.Find("argumentValue"); val && val->IsString()) v.argument_value = val->GetString();
    }
    if (auto* context = j.Find("context")) {
        if (!context->IsObject()) {
            throw McpError(McpErrorCode::InvalidParams,
                "DeserializeCompleteRequestParams: field 'context' expected an object, got "
                + context->Dump());
        }
        if (auto* arguments = context->Find(detail::kArguments)) {
            if (!arguments->IsObject()) {
                throw McpError(McpErrorCode::InvalidParams,
                    "DeserializeCompleteRequestParams: field 'context.arguments' expected an "
                    "object, got " + arguments->Dump());
            }
            for (const auto& entry : arguments->GetObject()) {
                if (!entry.second.IsString()) {
                    throw McpError(McpErrorCode::InvalidParams,
                        "DeserializeCompleteRequestParams: field 'context.arguments."
                        + entry.first + "' expected a string, got " + entry.second.Dump());
                }
                v.context_arguments.emplace(entry.first, entry.second.GetString());
            }
        }
    }
    auto* m = j.Find(detail::kMeta);
    if (m) v.meta = DeserializeRequestMeta(*m);
    return v;
}

JsonValue SerializeDiscoverRequestParams(const DiscoverRequestParams&) {
    return JsonValue(JsonValue::object_tag);
}

JsonValue SerializeInitializeRequestParams(const InitializeRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kProtocolVersion] = JsonValue(v.protocol_version);
    obj[detail::kCapabilities] = SerializeClientCapabilities(v.capabilities);
    obj["clientInfo"] = SerializeImplementation(v.client_info);
    return obj;
}

InitializeRequestParams DeserializeInitializeRequestParams(const JsonValue& j) {
    InitializeRequestParams v;
    v.protocol_version = j[detail::kProtocolVersion].GetString();
    v.capabilities = DeserializeClientCapabilities(j[detail::kCapabilities]);
    v.client_info = DeserializeImplementation(j["clientInfo"]);
    return v;
}

JsonValue SerializeElicitRequestParams(const ElicitRequestParams& v) {
    return SerializeElicitRequestParams(v, std::string_view{});
}

JsonValue SerializeElicitRequestParams(const ElicitRequestParams& v, std::string_view protocol_version) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kMessage] = JsonValue(v.message);
    detail::SerializeOptional(obj, detail::kRequestedSchema, v.requested_schema);
    if (v.mode != detail::kForm) {
        obj[detail::kMode] = JsonValue(v.mode);
        detail::SerializeOptional(obj, detail::kUrl, v.url);
        if (!IsModernProtocolVersion(protocol_version)) {
            detail::SerializeOptional(obj, "elicitationId", v.elicitation_id);
        }
    }
    return obj;
}

ElicitRequestParams DeserializeElicitRequestParams(const JsonValue& j) {
    ElicitRequestParams v;
    v.message = j[detail::kMessage].GetString();
    detail::DeserializeOptional(j, detail::kRequestedSchema, v.requested_schema);
    auto* mode = j.Find(detail::kMode);
    if (mode && mode->IsString()) v.mode = mode->GetString();
    detail::DeserializeOptional(j, detail::kUrl, v.url);
    detail::DeserializeOptional(j, "elicitationId", v.elicitation_id);
    return v;
}

JsonValue SerializeSamplingMessage(const SamplingMessage& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kRole] = JsonValue(v.role);
    if (v.contents) {
        JsonValue::Array arr;
        for (const auto& c : *v.contents) arr.push_back(SerializeContentVariant(c));
        obj[detail::kContent] = JsonValue(std::move(arr));
    } else {
        obj[detail::kContent] = SerializeContentVariant(v.content);
    }
    return obj;
}

SamplingMessage DeserializeSamplingMessage(const JsonValue& j) {
    SamplingMessage v;
    v.role = j[detail::kRole].GetString();
    const JsonValue& content = j[detail::kContent];
    if (content.IsArray()) {
        std::vector<ContentVariant> blocks;
        for (const auto& c : content.GetArray())
            blocks.push_back(DeserializeContentVariant(c));
        if (!blocks.empty()) v.content = blocks.front();
        v.contents = std::move(blocks);
    } else {
        v.content = DeserializeContentVariant(content);
    }
    return v;
}

JsonValue SerializeCreateMessageRequestParams(const CreateMessageRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    {
        JsonValue::Array arr;
        for (const auto& msg : v.messages) arr.push_back(SerializeSamplingMessage(msg));
        obj[detail::kMessages] = JsonValue(std::move(arr));
    }
    obj["maxTokens"] = JsonValue(v.max_tokens);
    detail::SerializeOptional(obj, detail::kStopReason, v.stop_reason);
    detail::SerializeOptional(obj, "modelPreference", v.model_preference);
    detail::SerializeOptional(obj, detail::kTools, v.tools);
    detail::SerializeOptional(obj, "toolChoice", v.tool_choice);
    detail::SerializeOptional(obj, "includeContext", v.include_context);
    return obj;
}

CreateMessageRequestParams DeserializeCreateMessageRequestParams(const JsonValue& j) {
    CreateMessageRequestParams v;
    auto* msgs = j.Find(detail::kMessages);
    if (msgs && msgs->IsArray()) {
        std::vector<SamplingMessage> vec;
        for (const auto& mv : msgs->GetArray()) vec.push_back(DeserializeSamplingMessage(mv));
        v.messages = std::move(vec);
    }
    const JsonValue& max_tokens_val = j["maxTokens"];
    if (!max_tokens_val.IsInt())
        throw McpError(McpErrorCode::DeserializeFailed,
            std::string("CreateMessageRequestParams: field 'maxTokens' expected int, got ") +
            detail::JsonValueTypeName(max_tokens_val));
    v.max_tokens = max_tokens_val.GetInt();
    detail::DeserializeOptional(j, detail::kStopReason, v.stop_reason);
    detail::DeserializeOptional(j, "modelPreference", v.model_preference);
    detail::DeserializeOptional(j, detail::kTools, v.tools);
    detail::DeserializeOptional(j, "toolChoice", v.tool_choice);
    detail::DeserializeOptional(j, "includeContext", v.include_context);
    return v;
}

JsonValue SerializeRoot(const Root& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kUri] = JsonValue(v.uri);
    detail::SerializeOptional(obj, detail::kName, v.name);
    return obj;
}

JsonValue SerializeListRootsRequestParams(const ListRootsRequestParams&) {
    return JsonValue(JsonValue::object_tag);
}

ListRootsRequestParams DeserializeListRootsRequestParams(const JsonValue&) {
    return ListRootsRequestParams{};
}

JsonValue SerializeSetLevelRequestParams(const SetLevelRequestParams& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kLevel] = SerializeLoggingLevel(v.level);
    return obj;
}

SetLevelRequestParams DeserializeSetLevelRequestParams(const JsonValue& j) {
    SetLevelRequestParams v;
    v.level = DeserializeLoggingLevel(j[detail::kLevel]);
    return v;
}

InputRequest MakeInputRequestForElicitation(const ElicitRequestParams& params) {
    InputRequest request;
    request.method = std::string(methods::kElicit);
    request.params = SerializeElicitRequestParams(params);
    return request;
}

void ValidateSamplingToolMessageBalance(const CreateMessageRequestParams& params) {
    std::vector<std::string> pending;
    bool saw_tool_content = false;
    for (const auto& msg : params.messages) {
        std::vector<ContentVariant> blocks = msg.contents
            ? *msg.contents : std::vector<ContentVariant>{msg.content};
        bool has_result = false;
        for (const auto& c : blocks) {
            if (std::holds_alternative<ToolUseContent>(c) ||
                std::holds_alternative<ToolResultContent>(c)) saw_tool_content = true;
            if (std::holds_alternative<ToolResultContent>(c)) has_result = true;
        }
        if (has_result) {
            for (const auto& c : blocks) {
                if (!std::holds_alternative<ToolResultContent>(c))
                    throw McpError(McpErrorCode::InvalidParams,
                        "SamplingMessage with ToolResultContent must not contain other content types");
            }
            if (blocks.size() != pending.size())
                throw McpError(McpErrorCode::InvalidParams,
                    "parallel ToolUseContent must be balanced in one user message");
            for (const auto& c : blocks) {
                const auto& id = std::get<ToolResultContent>(c).tool_use_id;
                auto found = std::find(pending.begin(), pending.end(), id);
                if (found == pending.end())
                    throw McpError(McpErrorCode::InvalidParams,
                        "ToolResultContent has no matching ToolUseContent: " + id);
                pending.erase(found);
            }
            continue;
        }
        if (msg.role != "assistant") continue;
        for (const auto& c : blocks) {
            auto* use = std::get_if<ToolUseContent>(&c);
            if (!use) continue;
            if (std::find(pending.begin(), pending.end(), use->id) != pending.end())
                throw McpError(McpErrorCode::InvalidParams,
                    "duplicate ToolUseContent id: " + use->id);
            pending.push_back(use->id);
        }
    }
    if (!saw_tool_content || pending.empty()) return;
    throw McpError(McpErrorCode::InvalidParams,
        "ToolUseContent has no matching ToolResultContent");
}

InputRequest MakeInputRequestForSampling(const CreateMessageRequestParams& params) {
    ValidateSamplingToolMessageBalance(params);
    InputRequest request;
    request.method = std::string(methods::kCreateMessage);
    request.params = SerializeCreateMessageRequestParams(params);
    return request;
}

InputRequest MakeInputRequestForRoots(const ListRootsRequestParams& params) {
    InputRequest request;
    request.method = std::string(methods::kListRoots);
    request.params = SerializeListRootsRequestParams(params);
    return request;
}

JsonValue MakeInputResponseFromElicitResult(const ElicitResult& result) {
    JsonValue obj(JsonValue::object_tag);
    obj["action"] = JsonValue(result.action.empty() ? std::string("cancel") : result.action);
    detail::SerializeOptional(obj, "content", result.content);
    return obj;
}

JsonValue MakeInputResponseFromCreateMessageResult(const CreateMessageResult& result) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kRole] = JsonValue(result.role);
    if (result.contents) {
        JsonValue::Array arr;
        for (const auto& c : *result.contents) arr.push_back(SerializeContentVariant(c));
        obj[detail::kContent] = JsonValue(std::move(arr));
    } else {
        obj[detail::kContent] = SerializeContentVariant(result.content);
    }
    obj["model"] = JsonValue(result.model);
    detail::SerializeOptional(obj, detail::kStopReason, result.stop_reason);
    return obj;
}

JsonValue MakeInputResponseFromListRootsResult(const ListRootsResult& result) {
    JsonValue obj(JsonValue::object_tag);
    JsonValue::Array arr;
    for (const auto& root : result.roots) arr.push_back(SerializeRoot(root));
    obj[detail::kRoots] = JsonValue(std::move(arr));
    return obj;
}

bool IsInputRequiredResult(const JsonValue& j) {
    if (!j.IsObject()) return false;
    auto* rt = j.Find(detail::kResultType);
    return rt && rt->IsString() && rt->GetString() == detail::kInputRequiredValue;
}

std::optional<InputRequests> ExtractInputRequests(const JsonValue& result) {
    if (!result.IsObject()) return std::nullopt;
    auto* ir = result.Find(detail::kInputRequests);
    if (!ir) return std::nullopt;
    return DeserializeInputRequests(*ir);
}

} // namespace mcp
