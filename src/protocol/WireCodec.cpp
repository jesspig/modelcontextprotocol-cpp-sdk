#include <mcp/protocol/WireCodec.hpp>
#include <mcp/Content.hpp>
#include <mcp/Capabilities.hpp>
#include <mcp/ErrorCodes.hpp>
#include <mcp/Log.hpp>
#include <mcp/McpTypes.hpp>
#include <mcp/server/McpTaskStore.hpp>
#include <mcp/McpError.hpp>
#include <mcp/ProtocolVersion.hpp>
#include <detail/JsonFields.hpp>

#include <cassert>
#include <cstdint>
#include <unordered_set>

#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
#if defined(_MSC_VER)
#pragma warning(disable : 4996)
#endif

namespace mcp {
namespace {

inline const std::unordered_set<std::string_view> kCommonRequestMethods = {
    "tools/list", "tools/call",
    "resources/list", "resources/read", "resources/templates/list",
    "prompts/list", "prompts/get",
    "completion/complete",
    "server/extensions/list",
};

inline const std::unordered_set<std::string_view> k2025OnlyRequestMethods = {
    "initialize",
    "ping",
    "resources/subscribe", "resources/unsubscribe",
    "logging/setLevel", "roots/list", "sampling/createMessage",
    "elicitation/create",
    "tasks/get", "tasks/update", "tasks/cancel",
    "tasks/result", "tasks/list",
};

inline const std::unordered_set<std::string_view> k2026OnlyRequestMethods = {
    "server/discover",
    "subscriptions/listen",
    "tasks/get", "tasks/update", "tasks/cancel", "tasks/delete",
    "skills/list", "skills/get", "resources/directory/read",
    "events/list", "events/poll", "events/stream",
    "events/subscribe", "events/unsubscribe",
};

inline const std::unordered_set<std::string_view> kCommonNotifMethods = {
    "notifications/cancelled",
    "notifications/progress",
    "notifications/message",
    "notifications/resources/updated",
    "notifications/resources/list_changed",
    "notifications/tools/list_changed",
    "notifications/prompts/list_changed",
    "notifications/triggers/event",
};

inline const std::unordered_set<std::string_view> k2025OnlyNotifMethods = {
    "notifications/initialized",
    "notifications/elicitation/complete",
    "notifications/roots/list_changed",
    "notifications/tasks/status",
    "notifications/tasks/working",
    "notifications/tasks/completed",
    "notifications/tasks/failed",
    "notifications/tasks/cancelled",
    "notifications/tasks/input_required",
};

inline const std::unordered_set<std::string_view> k2026OnlyNotifMethods = {
    "notifications/subscriptions/acknowledged",
    "notifications/tasks",
    "notifications/events/active", "notifications/events/event",
    "notifications/events/heartbeat", "notifications/events/error",
    "notifications/events/terminated", "notifications/events/list_changed",
};

inline std::unordered_set<std::string_view> MakeEraMethods(
    const std::unordered_set<std::string_view>& common,
    const std::unordered_set<std::string_view>& only) {
    auto set = common;
    set.insert(only.begin(), only.end());
    return set;
}

inline bool IsTaskNameCheckedMethod(std::string_view method) {
    return method == "tasks/get" || method == "tasks/update" ||
        method == "tasks/cancel";
}

inline bool IsValidTaskIdsFilter(const JsonValue& raw) {
    const JsonValue* params = raw.Find(detail::kParams);
    if (!params || !params->IsObject()) return true;
    const JsonValue* notifications = params->Find(detail::kNotifications);
    if (!notifications || !notifications->IsObject()) return true;
    const JsonValue* ids = notifications->Find(detail::kTaskIds);
    if (!ids) return true;
    if (!ids->IsArray()) return false;
    const auto& values = ids->GetArray();
    if (values.size() > kMaxTaskIdsPerSubscription) return false;
    for (const auto& value : values) {
        if (!value.IsString() || value.GetString().empty()) return false;
    }
    return true;
}

WireMessageView BuildWireMessageView(std::string_view jsonrpc,
                                     std::string_view method,
                                     const std::optional<JsonValue>& params,
                                     const std::optional<JsonValue>& meta) {
    WireMessageView view;
    view.raw[detail::kJsonrpc] = JsonValue(std::string(jsonrpc));
    view.raw[detail::kMethod] = JsonValue(std::string(method));
    if (params) {
        view.raw[detail::kParams] = *params;
    }
    if (meta) {
        JsonValue& slot = view.raw[detail::kParams];
        if (!slot.IsObject()) {
            slot = JsonValue(JsonValue::object_tag);
        }
        slot[detail::kMeta] = *meta;
        view.meta_backfilled = true;
    }
    return view;
}

class Rev2025Codec : public WireCodec {
public:
    static constexpr std::string_view kEra = "2025-11-25";

    bool HasRequestMethod(std::string_view method) const override {
        static const auto methods = MakeEraMethods(
            kCommonRequestMethods, k2025OnlyRequestMethods);
        return methods.count(method) > 0;
    }

    bool HasNotificationMethod(std::string_view method) const override {
        static const auto notifs = MakeEraMethods(
            kCommonNotifMethods, k2025OnlyNotifMethods);
        return notifs.count(method) > 0;
    }

    WireValidation ValidateRequest(
        std::string_view method, const JsonValue& raw) const override {
        if (!HasRequestMethod(method)) {
            return WireValidation::NotInEra;
        }
        if (method == "initialize") {
            const JsonValue* params = raw.Find(detail::kParams);
            if (!params || !params->IsObject() ||
                !params->Contains(detail::kProtocolVersion) ||
                !params->Contains(detail::kCapabilities) ||
                !params->Contains(detail::kClientInfo)) {
                return WireValidation::Invalid;
            }
        }
        return WireValidation::Ok;
    }

    WireValidation ValidateResponse(
        std::string_view, const JsonValue&) const override {
        return WireValidation::Ok;
    }

    WireValidation ValidateNotification(
        std::string_view method, const JsonValue&) const override {
        if (!HasNotificationMethod(method)) {
            return WireValidation::NotInEra;
        }
        return WireValidation::Ok;
    }

    void StampOutgoingRequest(
        JsonValue&,
        const RequestMeta&) const override {
    }

    JsonValue EncodeResult(
        std::string_view, const JsonValue& result) const override {
        return result;
    }

    int32_t EncodeErrorCode(int32_t code) const override {
        return code;
    }

    std::string_view Era() const override { return kEra; }
};

class Rev2026Codec : public WireCodec {
public:
    static constexpr std::string_view kEra = "2026-07-28";

    bool HasRequestMethod(std::string_view method) const override {
        static const auto methods = MakeEraMethods(
            kCommonRequestMethods, k2026OnlyRequestMethods);
        return methods.count(method) > 0;
    }

    bool HasNotificationMethod(std::string_view method) const override {
        static const auto notifs = MakeEraMethods(
            kCommonNotifMethods, k2026OnlyNotifMethods);
        return notifs.count(method) > 0;
    }

    WireValidation ValidateRequest(
        std::string_view method, const JsonValue& raw) const override {
        return ValidateRequest(method, WireMessageView{raw, false});
    }

    WireValidation ValidateRequest(
        std::string_view method, const WireMessageView& view) const override {
        if (!HasRequestMethod(method)) {
            return WireValidation::NotInEra;
        }
        if (method != "server/discover") {
            const JsonValue* params = view.raw.Find(detail::kParams);
            if (!params || !params->IsObject()) {
                return WireValidation::Invalid;
            }
            const bool has_meta =
                params->Contains(detail::kMeta) || view.meta_backfilled;
            if (!has_meta) {
                return WireValidation::Invalid;
            }
            if (method == "subscriptions/listen" && !IsValidTaskIdsFilter(view.raw)) {
                return WireValidation::Invalid;
            }
        }
        return WireValidation::Ok;
    }

    WireValidation ValidateResponse(
        std::string_view method, const JsonValue& raw) const override {
        if (!raw.Contains(detail::kResultType)) {
            return WireValidation::Invalid;
        }
        static const std::unordered_set<std::string_view> kListMethods = {
            "tools/list", "resources/list", "resources/templates/list",
            "prompts/list", "skills/list", "server/extensions/list",
        };
        if (kListMethods.count(method) > 0) {
            auto* rt = raw.Find(detail::kResultType);
            if (rt && (!rt->IsString() || rt->GetString() != detail::kCompleteValue)) {
                return WireValidation::Invalid;
            }
        }
        return WireValidation::Ok;
    }

    WireValidation ValidateNotification(
        std::string_view method, const JsonValue& raw) const override {
        if (!HasNotificationMethod(method)) {
            return WireValidation::NotInEra;
        }
        if (raw.Contains("id") || raw.Contains("result") || raw.Contains("error")) {
            return WireValidation::Invalid;
        }
        if (method == "notifications/tasks") {
            const JsonValue* params = raw.Find(detail::kParams);
            if (!params || !IsValidDetailedTask(*params)) return WireValidation::Invalid;
        }
        return WireValidation::Ok;
    }

    void StampOutgoingRequest(
        JsonValue& body,
        const RequestMeta& meta) const override {
        JsonValue* params = body.Find(detail::kParams);
        if (!params || !params->IsObject()) {
            body[detail::kParams] = JsonValue(JsonValue::object_tag);
            params = body.Find(detail::kParams);
        }
        JsonValue meta_obj(JsonValue::object_tag);
        if (meta.client_info) {
            meta_obj[detail::kMetaClientInfoKey] =
                SerializeImplementation(*meta.client_info);
        }
        if (meta.client_capabilities) {
            meta_obj[detail::kMetaClientCapabilitiesKey] =
                SerializeClientCapabilities(*meta.client_capabilities);
        }
        meta_obj[detail::kMetaProtocolVersionKey] = JsonValue(meta.protocol_version);
        (*params)[detail::kMeta] = std::move(meta_obj);
    }

    JsonValue EncodeResult(
        std::string_view, const JsonValue& result) const override {
        JsonValue j = result;
        if (auto* ch = j.Find(detail::kCacheHint); ch && ch->IsObject()) {
            if (auto* ttl = ch->Find(detail::kTTLMs); ttl && ttl->IsInt())
                j[detail::kTTLMs] = *ttl;
            if (auto* scope = ch->Find(detail::kCacheScope); scope && scope->IsString())
                j[detail::kCacheScope] = *scope;
            j.GetObject().erase(std::string(detail::kCacheHint));
        }
        if (!j.Contains(detail::kResultType)) {
            j[detail::kResultType] = JsonValue(detail::kCompleteValue);
        }
        return j;
    }

    int32_t EncodeErrorCode(int32_t code) const override {
        switch (code) {
            case static_cast<int32_t>(McpErrorCode::ResourceNotFound):
                MCP_LOG(Warning,
                    "deprecated error code -32002 remapped to InvalidParams on the 2026 era");
                return static_cast<int32_t>(McpErrorCode::InvalidParams);
            case static_cast<int32_t>(McpErrorCode::RequestTimeout):
            case static_cast<int32_t>(McpErrorCode::ConnectionRefused):
            case static_cast<int32_t>(McpErrorCode::TlsHandshakeFailed):
                MCP_LOG(Warning,
                    "internal error code remapped to InternalError on the 2026 era: " +
                    std::to_string(code));
                return static_cast<int32_t>(McpErrorCode::InternalError);
            default:
                return code;
        }
    }

    std::string_view Era() const override { return kEra; }
};

} // anonymous namespace

WireMessageView MakeWireRequestView(const JsonRpcRequest& req) {
    return BuildWireMessageView(req.jsonrpc, req.method, req.params, req.meta);
}

WireMessageView MakeWireNotificationView(const JsonRpcNotification& notif) {
    return BuildWireMessageView(notif.jsonrpc, notif.method, notif.params, notif.meta);
}

void WireCodec::ValidateTaskHeaders(
    std::string_view method,
    const JsonValue& params,
    std::string_view mcp_name) const {
    if (!IsTaskNameCheckedMethod(method)) {
        return;
    }
    const JsonValue* task_id =
        params.IsObject() ? params.Find(detail::kTaskId) : nullptr;
    if (!task_id || !task_id->IsString() || task_id->GetString().empty()) {
        throw McpError(McpErrorCode::InvalidParams, "tasks request missing valid taskId");
    }
    if (std::string_view(task_id->GetString()) != mcp_name) {
        throw McpError(McpErrorCode::HeaderMismatch, "Mcp-Name header does not match body params taskId");
    }
}

std::unique_ptr<WireCodec> MakeWireCodec(std::string_view protocol_version) {
    if (protocol_version >= kLatestProtocolVersion) {
        auto codec = std::make_unique<Rev2026Codec>();
        assert(codec->Era() == kModernProtocolVersion);
        return codec;
    }
    auto codec = std::make_unique<Rev2025Codec>();
    assert(codec->Era() != kModernProtocolVersion);
    return codec;
}

} // namespace mcp
