#include <mcp/Content.hpp>
#include <mcp/Implementation.hpp>
#include <mcp/Meta.hpp>
#include <mcp/McpError.hpp>
#include <detail/JsonFields.hpp>
#include <detail/JsonSerializer.hpp>
#include <mcp/detail/TraceContext.hpp>

namespace mcp {

namespace {

bool RequestMetaFieldIsKnown(std::string_view key) {
    return key == detail::kProgressToken
        || key == detail::kMetaProtocolVersionKey
        || key == detail::kMetaClientInfoKey
        || key == detail::kMetaClientCapabilitiesKey
        || key == detail::kMetaLogLevelKey
        || key == detail::kMetaSubscriptionIdKey
        || key == detail::kTraceparent
        || key == detail::kTracestate
        || key == detail::kBaggage;
}

} // namespace

JsonValue SerializeIcon(const Icon& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kSrc] = JsonValue(v.src);
    detail::SerializeOptional(obj, detail::kMimeType, v.mime_type);
    if (v.sizes) {
        detail::SerializeVector(obj, detail::kSizes, *v.sizes,
            [](const std::string& s) { return JsonValue(s); });
    }
    detail::SerializeOptional(obj, detail::kTheme, v.theme);
    return obj;
}

Icon DeserializeIcon(const JsonValue& j) {
    Icon v;
    v.src = j[detail::kSrc].GetString();
    detail::DeserializeOptional(j, detail::kMimeType, v.mime_type);
    auto* sz = j.Find(detail::kSizes);
    if (sz && sz->IsArray()) {
        v.sizes = detail::DeserializeVector<std::string>(*sz,
            [](const JsonValue& s) { return s.GetString(); });
    }
    detail::DeserializeOptional(j, detail::kTheme, v.theme);
    return v;
}

JsonValue SerializeAnnotations(const Annotations& v) {
    JsonValue obj(JsonValue::object_tag);
    if (v.audience) {
        detail::SerializeVector(obj, detail::kAudience, *v.audience,
            [](const std::string& s) { return JsonValue(s); });
    }
    detail::SerializeOptional(obj, detail::kPriority, v.priority);
    detail::SerializeOptional(obj, detail::kLastModified, v.last_modified);
    return obj;
}

Annotations DeserializeAnnotations(const JsonValue& j) {
    Annotations v;
    auto* aud = j.Find(detail::kAudience);
    if (aud && aud->IsArray()) {
        v.audience = detail::DeserializeVector<std::string>(*aud,
            [](const JsonValue& s) { return s.GetString(); });
    }
    detail::DeserializeOptional(j, detail::kPriority, v.priority);
    detail::DeserializeOptional(j, detail::kLastModified, v.last_modified);
    return v;
}

JsonValue SerializeTextResourceContents(const TextResourceContents& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kUri] = JsonValue(v.uri);
    obj[detail::kText] = JsonValue(v.text);
    detail::SerializeOptional(obj, detail::kMimeType, v.mime_type);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

TextResourceContents DeserializeTextResourceContents(const JsonValue& j) {
    TextResourceContents v;
    v.uri = j[detail::kUri].GetString();
    v.text = j[detail::kText].GetString();
    detail::DeserializeOptional(j, detail::kMimeType, v.mime_type);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeBlobResourceContents(const BlobResourceContents& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kUri] = JsonValue(v.uri);
    obj[detail::kBlob] = JsonValue(v.blob);
    detail::SerializeOptional(obj, detail::kMimeType, v.mime_type);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

BlobResourceContents DeserializeBlobResourceContents(const JsonValue& j) {
    BlobResourceContents v;
    v.uri = j[detail::kUri].GetString();
    v.blob = j[detail::kBlob].GetString();
    detail::DeserializeOptional(j, detail::kMimeType, v.mime_type);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeResourceContents(const ResourceContents& rc) {
    return std::visit([](const auto& v) -> JsonValue {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, TextResourceContents>)
            return SerializeTextResourceContents(v);
        else
            return SerializeBlobResourceContents(v);
    }, rc);
}

ResourceContents DeserializeResourceContents(const JsonValue& j) {
    if (j.Find(detail::kText)) return DeserializeTextResourceContents(j);
    if (j.Find(detail::kBlob)) return DeserializeBlobResourceContents(j);
    throw McpError(McpErrorCode::DeserializeFailed,
        std::string("unknown ResourceContents type: neither 'text' nor 'blob' field present, got ") +
        detail::JsonValueTypeName(j));
}

JsonValue SerializeTextContent(const TextContent& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kText] = JsonValue(v.text);
    detail::SerializeOptional(obj, detail::kMimeType, v.mime_type);
    if (v.annotations) obj[detail::kAnnotations] = SerializeAnnotations(*v.annotations);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

TextContent DeserializeTextContent(const JsonValue& j) {
    TextContent v;
    v.type = j[detail::kType].GetString();
    v.text = j[detail::kText].GetString();
    detail::DeserializeOptional(j, detail::kMimeType, v.mime_type);
    auto* ann = j.Find(detail::kAnnotations);
    if (ann) v.annotations = DeserializeAnnotations(*ann);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeImageContent(const ImageContent& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kData] = JsonValue(v.data);
    obj[detail::kMimeType] = JsonValue(v.mime_type);
    if (v.annotations) obj[detail::kAnnotations] = SerializeAnnotations(*v.annotations);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

ImageContent DeserializeImageContent(const JsonValue& j) {
    ImageContent v;
    v.type = j[detail::kType].GetString();
    v.data = j[detail::kData].GetString();
    v.mime_type = j[detail::kMimeType].GetString();
    auto* ann = j.Find(detail::kAnnotations);
    if (ann) v.annotations = DeserializeAnnotations(*ann);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeAudioContent(const AudioContent& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kData] = JsonValue(v.data);
    obj[detail::kMimeType] = JsonValue(v.mime_type);
    if (v.annotations) obj[detail::kAnnotations] = SerializeAnnotations(*v.annotations);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

AudioContent DeserializeAudioContent(const JsonValue& j) {
    AudioContent v;
    v.type = j[detail::kType].GetString();
    v.data = j[detail::kData].GetString();
    v.mime_type = j[detail::kMimeType].GetString();
    auto* ann = j.Find(detail::kAnnotations);
    if (ann) v.annotations = DeserializeAnnotations(*ann);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeEmbeddedResource(const EmbeddedResource& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kResource] = SerializeResourceContents(v.resource);
    if (v.annotations) obj[detail::kAnnotations] = SerializeAnnotations(*v.annotations);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

EmbeddedResource DeserializeEmbeddedResource(const JsonValue& j) {
    EmbeddedResource v;
    v.type = j[detail::kType].GetString();
    auto* res = j.Find(detail::kResource);
    if (res) v.resource = DeserializeResourceContents(*res);
    auto* ann = j.Find(detail::kAnnotations);
    if (ann) v.annotations = DeserializeAnnotations(*ann);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeResourceLink(const ResourceLink& v) {
    if (v.name.empty())
        throw McpError(McpErrorCode::InvalidParams,
            "SerializeResourceLink: required field 'name' must not be empty");
    if (v.uri.empty())
        throw McpError(McpErrorCode::InvalidParams,
            "SerializeResourceLink: required field 'uri' must not be empty");
    if (v.size && *v.size < 0)
        throw McpError(McpErrorCode::InvalidParams,
            "SerializeResourceLink: field 'size' must be non-negative, got " +
            std::to_string(*v.size));
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kUri] = JsonValue(v.uri);
    obj[detail::kName] = JsonValue(v.name);
    detail::SerializeOptional(obj, detail::kTitle, v.title);
    detail::SerializeOptional(obj, detail::kDescription, v.description);
    detail::SerializeOptional(obj, detail::kMimeType, v.mime_type);
    detail::SerializeOptional(obj, detail::kSize, v.size);
    detail::SerializeVector(obj, detail::kIcons, v.icons,
        [](const Icon& icon) { return SerializeIcon(icon); });
    if (v.annotations) obj[detail::kAnnotations] = SerializeAnnotations(*v.annotations);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

ResourceLink DeserializeResourceLink(const JsonValue& j) {
    ResourceLink v;
    v.type = j[detail::kType].GetString();
    auto* name = j.Find(detail::kName);
    if (!name || !name->IsString() || name->GetString().empty())
        throw McpError(McpErrorCode::InvalidParams,
            "DeserializeResourceLink: required field 'name' is missing or empty");
    auto* uri = j.Find(detail::kUri);
    if (!uri || !uri->IsString() || uri->GetString().empty())
        throw McpError(McpErrorCode::InvalidParams,
            "DeserializeResourceLink: required field 'uri' is missing or empty");
    v.name = name->GetString();
    v.uri = uri->GetString();
    detail::DeserializeOptional(j, detail::kTitle, v.title);
    detail::DeserializeOptional(j, detail::kDescription, v.description);
    detail::DeserializeOptional(j, detail::kMimeType, v.mime_type);
    detail::DeserializeOptional(j, detail::kSize, v.size);
    if (v.size && *v.size < 0)
        throw McpError(McpErrorCode::InvalidParams,
            "DeserializeResourceLink: field 'size' must be non-negative, got " +
            std::to_string(*v.size));
    v.icons = detail::DeserializeVector<Icon>(j, detail::kIcons,
        [](const JsonValue& iv) { return DeserializeIcon(iv); });
    auto* ann = j.Find(detail::kAnnotations);
    if (ann) v.annotations = DeserializeAnnotations(*ann);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeToolUseContent(const ToolUseContent& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kId] = JsonValue(v.id);
    obj[detail::kName] = JsonValue(v.name);
    obj[detail::kInput] = v.input;
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

ToolUseContent DeserializeToolUseContent(const JsonValue& j) {
    ToolUseContent v;
    v.id = j[detail::kId].GetString();
    v.name = j[detail::kName].GetString();
    auto* input = j.Find(detail::kInput);
    if (!input || !input->IsObject())
        throw McpError(McpErrorCode::DeserializeFailed,
            "ToolUseContent: field 'input' expected object");
    v.input = *input;
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeToolResultContent(const ToolResultContent& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kType] = JsonValue(v.type);
    obj[detail::kToolUseId] = JsonValue(v.tool_use_id);
    JsonValue::Array arr;
    for (const auto& c : v.content) arr.push_back(SerializeContentVariant(c));
    obj[detail::kContent] = JsonValue(std::move(arr));
    detail::SerializeOptional(obj, detail::kIsError, v.is_error);
    detail::SerializeOptional(obj, detail::kStructuredContent, v.structured_content);
    detail::SerializeOptional(obj, detail::kMeta, v.meta);
    return obj;
}

ToolResultContent DeserializeToolResultContent(const JsonValue& j) {
    ToolResultContent v;
    v.tool_use_id = j[detail::kToolUseId].GetString();
    auto* content = j.Find(detail::kContent);
    if (!content || !content->IsArray())
        throw McpError(McpErrorCode::DeserializeFailed,
            "ToolResultContent: field 'content' expected array");
    for (const auto& c : content->GetArray())
        v.content.push_back(DeserializeContentVariant(c));
    detail::DeserializeOptional(j, detail::kIsError, v.is_error);
    detail::DeserializeOptional(j, detail::kStructuredContent, v.structured_content);
    detail::DeserializeOptional(j, detail::kMeta, v.meta);
    return v;
}

JsonValue SerializeContentVariant(const ContentVariant& content) {
    return std::visit([](const auto& v) -> JsonValue {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, TextContent>)
            return SerializeTextContent(v);
        else if constexpr (std::is_same_v<T, ImageContent>)
            return SerializeImageContent(v);
        else if constexpr (std::is_same_v<T, AudioContent>)
            return SerializeAudioContent(v);
        else if constexpr (std::is_same_v<T, EmbeddedResource>)
            return SerializeEmbeddedResource(v);
        else if constexpr (std::is_same_v<T, ResourceLink>)
            return SerializeResourceLink(v);
        else if constexpr (std::is_same_v<T, ToolUseContent>)
            return SerializeToolUseContent(v);
        else
            return SerializeToolResultContent(v);
    }, content);
}

ContentVariant DeserializeContentVariant(const JsonValue& j) {
    auto type = j[detail::kType].GetString();
    if (type == "text")          return DeserializeTextContent(j);
    if (type == "image")         return DeserializeImageContent(j);
    if (type == "audio")         return DeserializeAudioContent(j);
    if (type == "resource")      return DeserializeEmbeddedResource(j);
    if (type == "resource_link") return DeserializeResourceLink(j);
    if (type == "tool_use")      return DeserializeToolUseContent(j);
    if (type == "tool_result")   return DeserializeToolResultContent(j);
    throw McpError(McpErrorCode::DeserializeFailed,
        std::string("unknown Content type: ") + type);
}

JsonValue SerializeImplementation(const Implementation& v) {
    JsonValue obj(JsonValue::object_tag);
    obj[detail::kName] = JsonValue(v.name);
    obj[detail::kVersion] = JsonValue(v.version);
    detail::SerializeOptional(obj, detail::kTitle, v.title);
    detail::SerializeVector(obj, detail::kIcons, v.icons,
        [](const Icon& icon) { return SerializeIcon(icon); });
    detail::SerializeOptional(obj, detail::kDescription, v.description);
    detail::SerializeOptional(obj, detail::kWebsiteUrl, v.website_url);
    return obj;
}

Implementation DeserializeImplementation(const JsonValue& j) {
    Implementation v;
    v.name = j[detail::kName].GetString();
    v.version = j[detail::kVersion].GetString();
    detail::DeserializeOptional(j, detail::kTitle, v.title);
    v.icons = detail::DeserializeVector<Icon>(j, detail::kIcons,
        [](const JsonValue& iv) { return DeserializeIcon(iv); });
    detail::DeserializeOptional(j, detail::kDescription, v.description);
    detail::DeserializeOptional(j, detail::kWebsiteUrl, v.website_url);
    return v;
}

JsonValue SerializeProgressToken(const ProgressToken& pt) {
    return std::visit([](const auto& v) -> JsonValue {
        return JsonValue(v);
    }, pt);
}

ProgressToken DeserializeProgressToken(const JsonValue& j) {
    if (j.IsString()) return j.GetString();
    return j.GetInt();
}

static const char* kLoggingLevelNames[] = {
    "debug", "info", "notice", "warning", "error", "critical", "alert", "emergency"
};

JsonValue SerializeLoggingLevel(LoggingLevel l) {
    auto i = static_cast<int>(l);
    if (i < 0 || i >= 8)
        throw McpError(McpErrorCode::InvalidParams,
            "SerializeLoggingLevel: out of range value: " + std::to_string(i));
    return JsonValue(kLoggingLevelNames[i]);
}

LoggingLevel DeserializeLoggingLevel(const JsonValue& j) {
    auto s = j.GetString();
    for (int i = 0; i < 8; ++i) {
        if (s == kLoggingLevelNames[i]) return static_cast<LoggingLevel>(i);
    }
    throw McpError(McpErrorCode::InvalidParams,
        std::string("DeserializeLoggingLevel: unknown level string: '") + s + "'");
}

JsonValue SerializeCacheHint(const CacheHint& v) {
    JsonValue obj(JsonValue::object_tag);
    detail::SerializeOptional(obj, detail::kTTLMs, v.ttl_ms);
    detail::SerializeOptional(obj, detail::kCacheScope, v.cache_scope);
    return obj;
}

CacheHint DeserializeCacheHint(const JsonValue& j) {
    CacheHint v;
    detail::DeserializeOptional(j, detail::kTTLMs, v.ttl_ms);
    detail::DeserializeOptional(j, detail::kCacheScope, v.cache_scope);
    return v;
}

JsonValue SerializeRequestMeta(const RequestMeta& v) {
    JsonValue obj(JsonValue::object_tag);
    if (v.progress_token) obj[detail::kProgressToken] = SerializeProgressToken(*v.progress_token);
    obj[detail::kMetaProtocolVersionKey] = JsonValue(v.protocol_version);
    if (v.client_info) obj[detail::kMetaClientInfoKey] = SerializeImplementation(*v.client_info);
    if (v.client_capabilities) obj[detail::kMetaClientCapabilitiesKey] = SerializeClientCapabilities(*v.client_capabilities);
    if (v.log_level) obj[detail::kMetaLogLevelKey] = SerializeLoggingLevel(*v.log_level);
    if (v.extensions) {
        for (const auto& [k, val] : v.extensions->GetObject()) obj[k] = val;
    }
    if (v.traceparent && detail::IsValidTraceparent(*v.traceparent))
        obj[detail::kTraceparent] = JsonValue(*v.traceparent);
    if (v.tracestate && detail::IsValidTracestate(*v.tracestate))
        obj[detail::kTracestate] = JsonValue(*v.tracestate);
    if (v.baggage && detail::IsValidBaggage(*v.baggage))
        obj[detail::kBaggage] = JsonValue(*v.baggage);
    return obj;
}

RequestMeta DeserializeRequestMeta(const JsonValue& j) {
    RequestMeta v;
    auto* pt = j.Find(detail::kProgressToken);
    if (pt) v.progress_token = DeserializeProgressToken(*pt);
    auto* pv = j.Find(detail::kMetaProtocolVersionKey);
    if (pv) v.protocol_version = pv->GetString();
    auto* ci = j.Find(detail::kMetaClientInfoKey);
    if (ci) v.client_info = DeserializeImplementation(*ci);
    auto* cc = j.Find(detail::kMetaClientCapabilitiesKey);
    if (cc) v.client_capabilities = DeserializeClientCapabilities(*cc);
    auto* ll = j.Find(detail::kMetaLogLevelKey);
    if (ll) v.log_level = DeserializeLoggingLevel(*ll);
    if (auto* tp = j.Find(detail::kTraceparent);
        tp && tp->IsString() && detail::IsValidTraceparent(tp->GetString()))
        v.traceparent = tp->GetString();
    if (auto* ts = j.Find(detail::kTracestate);
        ts && ts->IsString() && detail::IsValidTracestate(ts->GetString()))
        v.tracestate = ts->GetString();
    if (auto* bg = j.Find(detail::kBaggage);
        bg && bg->IsString() && detail::IsValidBaggage(bg->GetString()))
        v.baggage = bg->GetString();

    JsonValue ext(JsonValue::object_tag);
    for (const auto& [k, val] : j.GetObject()) {
        if (!RequestMetaFieldIsKnown(k)) ext[k] = val;
    }
    if (!ext.Empty()) v.extensions = std::move(ext);
    return v;
}

} // namespace mcp
