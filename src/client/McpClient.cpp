#include <detail/JsonFields.hpp>
#include <detail/ResponseCache.hpp>
#include <detail/SchemaValidation.hpp>
#include <mcp/client/McpClient.hpp>
#include <mcp/client/SkillVerify.hpp>
#include <mcp/client/auth/OAuthFlowClient.hpp>
#include <mcp/ext/ExtensionRegistry.hpp>
#include <mcp/ext/Middleware.hpp>
#include <mcp/McpError.hpp>
#include <mcp/Log.hpp>
#include <mcp/Transport.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iterator>
#include <mutex>
#include <thread>
#include <type_traits>
#include <typeinfo>

namespace mcp {

namespace {
    constexpr std::chrono::seconds kTaskRequestTimeout(600);
    constexpr std::chrono::seconds kPingTimeout(10);
    constexpr std::chrono::milliseconds kSubscriptionAckTimeout(5000);
    constexpr std::chrono::milliseconds kSubscriptionAckPollInterval(50);
    constexpr std::chrono::milliseconds kMaxServerPollInterval(300000);

    constexpr std::chrono::milliseconds kMrtrStateOnlyBackoffBase(50);
    constexpr std::chrono::milliseconds kMrtrStateOnlyBackoffMax(250);

    std::atomic<int64_t> g_subscription_counter{0};

    static std::string GenerateSubscriptionId() {
        auto now = std::chrono::system_clock::now().time_since_epoch().count();
        return "client-sub-" + std::to_string(now) +
               "-" + std::to_string(g_subscription_counter.fetch_add(1));
    }

    static void ApplyExtensions(
        ClientCapabilities& caps, const std::optional<JsonValue>& extensions)
    {
        if (!extensions) return;
        if (extensions->IsObject()) {
            std::map<std::string, JsonValue> exts;
            for (const auto& [k, v] : extensions->GetObject())
                exts[k] = v;
            caps.extensions = std::move(exts);
        } else {
            caps.extensions = std::nullopt;
        }
    }

    constexpr size_t kMaxListPages = 64;

    constexpr size_t kMaxEtagEntries = 1024;

    struct ProtocolErrorInfo {
        bool is_error{false};
        McpErrorCode code{McpErrorCode::InternalError};
        std::string message;
    };

    ProtocolErrorInfo ExtractProtocolError(const JsonValue& result) {
        ProtocolErrorInfo info;
        if (result.Contains(detail::kCode) && result[detail::kCode].GetInt() < 0) {
            info.is_error = true;
            info.code = static_cast<McpErrorCode>(result[detail::kCode].GetInt());
            info.message = result.Contains(detail::kMessage)
                ? result[detail::kMessage].GetString()
                : std::string("request failed");
        }
        return info;
    }

    static JsonValue DoSendRequest(
        McpSessionHandler& handler,
        std::string_view method,
        JsonValue params,
        const RequestMeta& meta,
        std::chrono::milliseconds timeout)
    {
        auto future = handler.SendRequest(method, std::move(params), meta, timeout);
        auto result = future.get();

        auto error = ExtractProtocolError(result);
        if (error.is_error) {
            throw McpError(error.code, std::move(error.message));
        }

        return result;
    }

    static std::optional<JsonValue> ExtractCacheHint(const JsonValue& result) {
        auto* ttl = result.Find(detail::kTTLMs);
        auto* scope = result.Find(detail::kCacheScope);
        if (ttl || scope) {
            JsonValue hint(JsonValue::object_tag);
            if (ttl) hint[detail::kTTLMs] = *ttl;
            if (scope) hint[detail::kCacheScope] = *scope;
            return hint;
        }
        if (auto* hint = result.Find(detail::kCacheHint); hint && hint->IsObject())
            return *hint;
        return std::nullopt;
    }

    static std::string CacheKey(std::string_view method, std::string_view context) {
        std::string key(method);
        if (!context.empty()) {
            key.push_back('\x1F');
            key += context;
        }
        return key;
    }

    constexpr char kEtagField[] = "etag";
    constexpr char kNotModifiedField[] = "notModified";
    constexpr char kIfNoneMatchField[] = "ifNoneMatch";

    static bool IsNotModifiedResult(const JsonValue& result) {
        auto* nm = result.Find(kNotModifiedField);
        return nm && nm->IsBool() && nm->GetBool();
    }

    JsonValue ListPages(
        McpSessionHandler& handler,
        std::string_view method,
        std::string_view result_key,
        const RequestMeta& meta,
        const std::optional<std::string>& cursor)
    {
        if (cursor) {
            PaginatedRequestParams params;
            params.cursor = cursor;
            return DoSendRequest(handler, method,
                SerializePaginatedRequestParams(params), meta, kDefaultRequestTimeout);
        }

        JsonValue::Array merged;
        std::optional<std::string> current;
        std::optional<JsonValue> first_hint;
        std::optional<std::string> first_etag;
        bool first_not_modified = false;
        for (size_t page = 0; page < kMaxListPages; ++page) {
            PaginatedRequestParams params;
            params.cursor = current;
            auto result = DoSendRequest(handler, method,
                SerializePaginatedRequestParams(params), meta, kDefaultRequestTimeout);
            if (page == 0) {
                if (auto hint = ExtractCacheHint(result))
                    first_hint = std::move(hint);
                if (auto* et = result.Find(kEtagField); et && et->IsString())
                    first_etag = et->GetString();
                if (IsNotModifiedResult(result)) first_not_modified = true;
            }
            if (auto* arr = result.Find(std::string(result_key)); arr && arr->IsArray()) {
                for (const auto& item : arr->GetArray()) merged.push_back(item);
            }
            auto* nc = result.Find(detail::kNextCursor);
            if (!nc || !nc->IsString() || nc->GetString().empty()) {
                JsonValue out(JsonValue::object_tag);
                out[std::string(result_key)] = JsonValue(std::move(merged));
                if (first_hint) out[detail::kCacheHint] = std::move(*first_hint);
                if (first_etag) out[kEtagField] = JsonValue(*first_etag);
                if (first_not_modified) out[kNotModifiedField] = JsonValue(true);
                return out;
            }
            current = nc->GetString();
        }
        throw McpError(McpErrorCode::ProtocolViolation,
            "list pagination did not converge within " +
            std::to_string(kMaxListPages) + " pages");
    }

    static bool IsStdioLikeTransport(const ITransport& transport)
    {
        const char* type_name = typeid(transport).name();
        return std::strstr(type_name, "InMemoryTransportImpl") != nullptr ||
               std::strstr(type_name, "StdioClientSessionTransport") != nullptr;
    }

    static bool DeclaresTasksExtension(const ClientOptions& options)
    {
        if (!options.enable_tasks_extension) return false;
        if (options.capabilities && options.capabilities->extensions) {
            if (options.capabilities->extensions->count(
                    std::string(kTasksExtensionId)) > 0)
                return true;
        }
        if (options.extensions && options.extensions->IsObject()) {
            if (options.extensions->Contains(kTasksExtensionId))
                return true;
        }
        return false;
    }

    static std::optional<std::vector<std::string>> ExtractSupportedVersions(
        const JsonValue& result)
    {
        auto* data = result.Find("data");
        if (!data || !data->IsObject()) return std::nullopt;
        auto* supported = data->Find("supported");
        if (!supported || !supported->IsArray()) return std::nullopt;
        std::vector<std::string> versions;
        for (const auto& item : supported->GetArray()) {
            if (!item.IsString()) return std::nullopt;
            versions.push_back(item.GetString());
        }
        return versions;
    }

    static bool IsErrorResponse(const JsonValue& result)
    {
        return ExtractProtocolError(result).is_error;
    }

    static bool DeclaresSharedClientVersion(
        const JsonValue& response, const std::vector<std::string>& parsed_versions)
    {
        auto* sv = response.Find(detail::kSupportedVersions);
        if (!sv || !sv->IsArray()) return true;
        for (const auto& v : parsed_versions) {
            for (const auto& cv : kProtocolVersions)
                if (cv == v) return true;
        }
        return false;
    }

    static std::string SelectSharedVersion(const std::vector<std::string>& supported)
    {
        for (auto it = std::rbegin(kProtocolVersions);
             it != std::rend(kProtocolVersions); ++it) {
            if (std::find(supported.begin(), supported.end(), std::string(*it))
                != supported.end())
                return std::string(*it);
        }
        return std::string(kLatestProtocolVersion);
    }

    static void MaybeApplyElicitationDefaults(
        ElicitResult& result,
        const ElicitRequestParams& params,
        const ClientOptions& options)
    {
        try {
            if (params.mode != "form") return;
            if (result.action != "accept") return;
            if (!result.content || !result.content->IsObject()) return;
            if (!params.requested_schema || !params.requested_schema->IsObject())
                return;
            bool enabled = false;
            if (options.capabilities && options.capabilities->elicitation &&
                options.capabilities->elicitation->form &&
                options.capabilities->elicitation->form->IsObject()) {
                auto* flag =
                    options.capabilities->elicitation->form->Find("applyDefaults");
                enabled = flag && flag->IsBool() && flag->GetBool();
            }
            if (!enabled) return;
            std::function<void(const JsonValue&, JsonValue&)> fill =
                [&](const JsonValue& schema, JsonValue& content) {
                    if (!schema.IsObject() || !content.IsObject()) return;
                    for (const char* key : {"anyOf", "oneOf"}) {
                        auto* subs = schema.Find(key);
                        if (!subs || !subs->IsArray()) continue;
                        for (const auto& sub : subs->GetArray()) fill(sub, content);
                    }
                    auto* props = schema.Find("properties");
                    if (!props || !props->IsObject()) return;
                    for (const auto& [name, prop] : props->GetObject()) {
                        if (!prop.IsObject()) continue;
                        auto* existing = content.Find(name);
                        if (!existing) {
                            auto* def = prop.Find("default");
                            if (def) content[name] = *def;
                        } else if (existing->IsObject()) {
                            fill(prop, *existing);
                        }
                    }
                };
            fill(*params.requested_schema, *result.content);
        } catch (...) {
        }
    }

    static ElicitResult ValidateUrlElicitationResult(ElicitResult result) {
        if (result.action != "accept" && result.action != "decline" &&
            result.action != "cancel") {
            const std::string action =
                result.action.empty() ? std::string("<empty>") : result.action;
            throw McpError(McpErrorCode::HandlerError,
                "invalid url elicitation action: " + action);
        }
        return result;
    }

    static ElicitResult InvokeUrlElicitationHandler(
        const std::optional<UrlElicitationHandler>& handler,
        const ElicitRequestParams& params)
    {
        if (!handler) {
            ElicitResult result;
            result.action = "decline";
            return result;
        }
        return ValidateUrlElicitationResult((*handler)(params));
    }

    class ScopedProgressCleanup {
    public:
        explicit ScopedProgressCleanup(std::function<void()> cleanup)
            : cleanup_(std::move(cleanup)) {}
        ~ScopedProgressCleanup() {
            if (cleanup_) cleanup_();
        }
        ScopedProgressCleanup(const ScopedProgressCleanup&) = delete;
        ScopedProgressCleanup& operator=(const ScopedProgressCleanup&) = delete;
    private:
        std::function<void()> cleanup_;
    };

    class CancelSubscription {
    public:
        void Attach(const CancelToken& token,
                    std::function<void(std::string_view)> handler) {
            token_ = token;
            const std::size_t handler_id = token_.AddCancelHandler(std::move(handler));
            bool remove_now = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (completed_) {
                    remove_now = handler_id != 0;
                } else if (handler_id != 0) {
                    handler_id_ = handler_id;
                }
            }
            if (remove_now) token_.RemoveCancelHandler(handler_id);
        }

        void Complete() {
            std::optional<std::size_t> handler_id;
            CancelToken token;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                completed_ = true;
                handler_id = handler_id_;
                handler_id_.reset();
                token = token_;
            }
            if (handler_id) token.RemoveCancelHandler(*handler_id);
        }

    private:
        std::mutex mutex_;
        CancelToken token_;
        std::optional<std::size_t> handler_id_;
        bool completed_{false};
    };
}

std::optional<ClientCapabilities> DeriveClientCapabilities(
    const ClientOptions& options)
{
    if (!options.capabilities &&
        !options.elicitation_handler &&
        !options.url_elicitation_handler &&
        !options.sampling_handler &&
        !options.roots_handler) {
        return std::nullopt;
    }

    ClientCapabilities caps = options.capabilities.value_or(ClientCapabilities{});

    if (options.elicitation_handler) {
        if (!caps.elicitation) caps.elicitation = ElicitationCapability{};
        if (!caps.elicitation->form.has_value())
            caps.elicitation->form = JsonValue(JsonValue::object_tag);
    }
    if (options.url_elicitation_handler) {
        if (!caps.elicitation) caps.elicitation = ElicitationCapability{};
        if (!caps.elicitation->url.has_value())
            caps.elicitation->url = JsonValue(JsonValue::object_tag);
    }
    if (options.sampling_handler && !caps.sampling) {
        caps.sampling = SamplingCapability{};
    }
    if (options.roots_handler) {
        if (!caps.roots) caps.roots = RootsCapability{};
        if (!caps.roots->list_changed.has_value())
            caps.roots->list_changed = true;
    }
    return caps;
}

static RequestMeta BuildClientMeta(
    const ClientOptions& options, const std::string& version)
{
    RequestMeta meta;
    meta.protocol_version = version;
    meta.client_info = options.client_info;
    if (options.capabilities) {
        meta.client_capabilities = options.capabilities;
    }
    if (options.extensions) {
        if (!meta.client_capabilities)
            meta.client_capabilities = ClientCapabilities{};
        ApplyExtensions(*meta.client_capabilities, options.extensions);
    }
    return meta;
}

NegotiationResult VersionNegotiation::Negotiate(
    McpSessionHandler& handler, const ClientOptions& options)
{
    if (options.connect_mode == ConnectMode::Legacy) {
        auto init = HandshakeInitialize(
            handler, options.client_info, options.capabilities,
            options.initialization_timeout);
        NegotiationResult result;
        result.is_modern = false;
        result.negotiated_version = init.protocol_version;
        result.initialize = std::move(init);
        result.capabilities = result.initialize->capabilities;
        result.server_info = result.initialize->server_info;
        result.instructions = result.initialize->instructions;
        handler.SetNegotiatedProtocolVersion(result.negotiated_version);
        return result;
    }

    if (options.connect_mode == ConnectMode::Pin) {
        NegotiationResult result;
        result.is_modern = true;
        result.negotiated_version = options.pin_protocol_version.value_or(
            std::string(kLatestProtocolVersion));
        handler.SetNegotiatedProtocolVersion(result.negotiated_version);

        DiscoverResult disc;
        disc.supported_versions = {result.negotiated_version};
        disc.capabilities = ServerCapabilities{};
        result.discover = std::move(disc);
        return result;
    }

    auto discover = ProbeDiscover(
        handler, std::string(kLatestProtocolVersion),
        options.discover_probe_timeout, options);

    if (discover.has_value()) {
        NegotiationResult result;
        result.is_modern = true;
        result.discover = std::move(discover);
        result.negotiated_version =
            SelectSharedVersion(result.discover->supported_versions);
        result.capabilities = result.discover->capabilities;
        result.server_info = result.discover->server_info;
        result.instructions = result.discover->instructions;
        handler.SetNegotiatedProtocolVersion(result.negotiated_version);
        return result;
    }

    auto init = HandshakeInitialize(
        handler, options.client_info, options.capabilities,
        options.initialization_timeout);
    NegotiationResult result;
    result.is_modern = false;
    result.negotiated_version = init.protocol_version;
    result.initialize = std::move(init);
    result.capabilities = result.initialize->capabilities;
    result.server_info = result.initialize->server_info;
    result.instructions = result.initialize->instructions;
    handler.SetNegotiatedProtocolVersion(result.negotiated_version);
    return result;
}

std::optional<DiscoverResult> VersionNegotiation::ProbeDiscover(
    McpSessionHandler& handler,
    std::string_view preferred_version,
    std::chrono::seconds timeout,
    const ClientOptions& options)
{
    const bool stdio_like = IsStdioLikeTransport(handler.GetTransport());

    auto send_probe = [&handler, &options, timeout](std::string_view version) {
        RequestMeta meta;
        meta.protocol_version = std::string(version);
        meta.client_info = options.client_info;
        meta.client_capabilities = options.capabilities.value_or(ClientCapabilities{});
        ApplyExtensions(*meta.client_capabilities, options.extensions);
        return handler.SendRequest(
            methods::kDiscover, JsonValue(JsonValue::object_tag), meta, timeout);
    };

    auto await_probe = [stdio_like, timeout](std::future<JsonValue>& future)
        -> std::optional<JsonValue>
    {
        if (future.wait_for(timeout) == std::future_status::timeout) {
            if (!stdio_like) {
                throw McpError(McpErrorCode::RequestTimeout,
                    "server/discover timed out");
            }
            return std::nullopt;
        }
        try {
            return future.get();
        } catch (const std::exception& e) {
            if (!stdio_like) {
                throw McpError(McpErrorCode::ConnectionClosed,
                    std::string("server/discover failed: ") + e.what());
            }
            return std::nullopt;
        } catch (...) {
            if (!stdio_like) {
                throw McpError(McpErrorCode::ConnectionClosed,
                    "server/discover failed");
            }
            return std::nullopt;
        }
    };

    auto first_probe = send_probe(preferred_version);
    auto first = await_probe(first_probe);
    if (!first) return std::nullopt;

    if (IsErrorResponse(*first)) {
        auto code = static_cast<int32_t>((*first)[detail::kCode].GetInt());

        if (code == static_cast<int32_t>(McpErrorCode::UnsupportedProtocolVersion)) {
            auto supported = ExtractSupportedVersions(*first);
            if (!supported) return std::nullopt;

            bool shares_latest = false;
            bool has_modern = false;
            for (const auto& v : *supported) {
                if (v == kLatestProtocolVersion) shares_latest = true;
                if (IsModernProtocolVersion(v)) has_modern = true;
            }

            if (shares_latest) {
                auto retry = send_probe(kLatestProtocolVersion);
                auto retried = await_probe(retry);
                if (!retried) {
                    throw McpError(McpErrorCode::UnsupportedProtocolVersion,
                        "server/discover retry timed out for " +
                        std::string(kLatestProtocolVersion));
                }
                if (IsErrorResponse(*retried)) {
                    throw McpError(McpErrorCode::UnsupportedProtocolVersion,
                        "server/discover rejected the shared protocol version " +
                        std::string(kLatestProtocolVersion));
                }
                DiscoverResult parsed;
                try {
                    parsed = DeserializeDiscoverResult(*retried);
                } catch (...) {
                    throw McpError(McpErrorCode::UnsupportedProtocolVersion,
                        "server/discover retry result could not be parsed for " +
                        std::string(kLatestProtocolVersion));
                }
                if (!DeclaresSharedClientVersion(*retried, parsed.supported_versions)) {
                    throw McpError(McpErrorCode::UnsupportedProtocolVersion,
                        "server/discover retry listed no client-supported protocol version");
                }
                return parsed;
            }

            if (!has_modern) return std::nullopt;

            throw McpError(McpErrorCode::UnsupportedProtocolVersion,
                "server does not support the client protocol version " +
                std::string(kLatestProtocolVersion));
        }

        return std::nullopt;
    }

    DiscoverResult parsed;
    try {
        parsed = DeserializeDiscoverResult(*first);
    } catch (...) {
        return std::nullopt;
    }
    if (!DeclaresSharedClientVersion(*first, parsed.supported_versions))
        return std::nullopt;
    return parsed;
}

InitializeResult VersionNegotiation::HandshakeInitialize(
    McpSessionHandler& handler,
    const Implementation& client_info,
    const std::optional<ClientCapabilities>& capabilities,
    std::chrono::seconds timeout)
{
    InitializeRequestParams params;
    params.protocol_version = std::string(kLegacyProtocolVersion);
    params.client_info = client_info;
    params.capabilities = capabilities.value_or(ClientCapabilities{});

    RequestMeta handshake_meta;
    handshake_meta.protocol_version = params.protocol_version;
    auto future = handler.SendRequest(
        methods::kInitialize, SerializeInitializeRequestParams(params),
        handshake_meta, timeout);

    auto result = future.get();

    handler.SendNotification(notifications::kInitialized, JsonValue(JsonValue::object_tag));

    return DeserializeInitializeResult(result);
}

McpClient::McpClient(
    std::shared_ptr<ITransport> transport,
    ClientOptions options)
    : transport_(std::move(transport))
    , options_(std::move(options))
    , response_cache_(std::make_unique<detail::ResponseCache>())
{
    sampling_handler_ = options_.sampling_handler;
    roots_handler_ = options_.roots_handler;
    elicitation_handler_ = options_.elicitation_handler;
    url_elicitation_handler_ = options_.url_elicitation_handler;
    options_.capabilities = DeriveClientCapabilities(options_);
    if (options.connect_mode != ConnectMode::Auto) {
        if (auto* control = dynamic_cast<ITransportFallbackControl*>(transport_.get())) {
            control->SetFallbackEnabled(false);
        }
    }

    if (options_.events_options) {
        events_extension_ = std::make_shared<ext::events::EventsClientExtension>(
            *options_.events_options);
    }
    std::shared_ptr<FilterPipeline> incoming = options_.incoming_filters;
    if (options_.middleware_chain) {
        auto combined = std::make_shared<FilterPipeline>();
        if (incoming) {
            auto legacy = incoming;
            combined->AddFilter(std::make_shared<MessageFilterFuncAdapter>(
                [legacy](const JsonRpcMessage& msg, MessageFilterNext next) {
                    legacy->Execute(msg, std::move(next));
                }));
        }
        combined->AddFilter(ext::MakeMiddlewareFilter(options_.middleware_chain,
            [this](const JsonRpcMessage& message, const McpError& error) {
                if (const auto* req = AsRequest(message)) {
                    handler_->SendErrorResponse(req->id, error.Code(),
                        error.what(), std::nullopt, req->session_id);
                }
            },
            [this](const JsonRpcMessage& message) {
                const auto* req = AsRequest(message);
                const std::string session = req ? req->session_id : std::string{};
                return ext::MiddlewareContext::FromMessage(message,
                    "",
                    CurrentNegotiation()->negotiated_version);
            }));
        incoming = std::move(combined);
    }
    auto codec = MakeWireCodec(std::string(kLatestProtocolVersion));
    handler_ = std::make_shared<McpSessionHandler>(
        transport_, std::move(codec), std::move(incoming), options_.outgoing_filters);
    handler_->SetMaxTotalTimeout(options_.max_total_timeout);
    if (options_.span_handler) {
        handler_->SetSpanHandler(std::move(options_.span_handler));
    }
    WireTransportCallbacks();
    handler_->Start();
    WireClientHandlers();
    if (sampling_handler_) InstallSamplingHandler();
    if (roots_handler_) InstallRootsHandler();
}

McpClient::~McpClient() {
    Close();
    DetachTransportCallbacks();
}

void McpClient::WireTransportCallbacks() {
    auto* base = dynamic_cast<TransportBase*>(transport_.get());
    if (!base) {
        if (options_.on_transport_close || options_.on_transport_error) {
            MCP_LOG(Warning, "client: transport does not support error/close callbacks");
        }
        return;
    }
    auto user_close = options_.on_transport_close;
    base->SetOnClose([this, user_close]() {
        ClearPendingSubscriptionAck();
        MCP_LOG(Warning, "client: transport closed");
        if (user_close) {
            try {
                user_close();
            } catch (...) {
            }
        }
    });
    if (options_.on_transport_error) {
        auto handler = options_.on_transport_error;
        base->SetOnError([handler](std::string_view message) {
            MCP_LOG(Error, "client: transport error: " + std::string(message));
            try {
                handler(message);
            } catch (...) {
            }
        });
    }
}

void McpClient::DetachTransportCallbacks() {
    auto* base = dynamic_cast<TransportBase*>(transport_.get());
    if (!base) return;
    base->SetOnClose(nullptr);
    base->SetOnError(nullptr);
}

std::unique_ptr<McpClient> McpClient::Create(
    std::shared_ptr<ITransport> transport,
    const ClientOptions& options)
{
    auto client = std::unique_ptr<McpClient>(
        new McpClient(std::move(transport), options));
    client->PublishNegotiation(client->NegotiateProtocol());
    return client;
}

NegotiationResult McpClient::NegotiateProtocol() {
    return VersionNegotiation::Negotiate(*handler_, options_);
}

void McpClient::PublishNegotiation(NegotiationResult result) {
    auto snapshot = std::make_shared<const NegotiationResult>(std::move(result));
    std::lock_guard<std::mutex> lock(negotiation_mutex_);
    negotiation_history_.push_back(snapshot);
    negotiation_snapshot_ = std::move(snapshot);
}

std::shared_ptr<const NegotiationResult> McpClient::CurrentNegotiation() const {
    std::lock_guard<std::mutex> lock(negotiation_mutex_);
    return negotiation_snapshot_;
}

std::shared_ptr<const NegotiationResult> McpClient::CurrentNegotiationSnapshot() const {
    return CurrentNegotiation();
}

void McpClient::ClearPendingSubscriptionAck() {
    std::lock_guard<std::mutex> lk(ack_mutex_);
    pending_ack_id_.reset();
    ack_cv_.notify_all();
}

void McpClient::Close() {
    ClearPendingSubscriptionAck();
    if (handler_) handler_->Close();
    std::lock_guard<std::mutex> lock(cache_auth_mutex_);
    response_cache_->ClearPrivate();
    last_cache_auth_context_.clear();
    ClearEtag();
}

void McpClient::WireClientHandlers() {
    handler_->SetRequestHandler(methods::kElicit,
        [this](const JsonRpcRequest& req, std::promise<JsonValue> p) {
            ElicitRequestParams params;
            if (req.params) params = DeserializeElicitRequestParams(*req.params);
            if (params.mode == "url") {
                const bool modern_era =
                    IsModernProtocolVersion(CurrentNegotiation()->negotiated_version);
                if (!modern_era && !params.elicitation_id) {
                    p.set_exception(std::make_exception_ptr(
                        McpError(McpErrorCode::InvalidParams,
                            "url elicitation missing elicitationId")));
                    return;
                }
                ElicitResult elicit_result;
                try {
                    elicit_result =
                        InvokeUrlElicitationHandler(url_elicitation_handler_, params);
                } catch (...) {
                    p.set_exception(std::current_exception());
                    return;
                }
                JsonValue result = SerializeElicitResult(elicit_result);
                if (!modern_era) {
                    JsonValue complete_params(JsonValue::object_tag);
                    complete_params["elicitationId"] = JsonValue(*params.elicitation_id);
                    try {
                        handler_->SendNotification(
                            notifications::kElicitationComplete,
                            std::move(complete_params));
                    } catch (...) {
                        MCP_LOG(Error, "failed to send elicitation/complete notification");
                    }
                }
                p.set_value(std::move(result));
                return;
            }
            if (!elicitation_handler_) {
                p.set_exception(std::make_exception_ptr(
                    McpError(McpErrorCode::MethodNotFound, "elicitation not supported")));
                return;
            }
            try {
                auto result = (*elicitation_handler_)(params);
                if (!result.action.empty() && result.action != "accept" &&
                    result.action != "decline" && result.action != "cancel") {
                    throw McpError(McpErrorCode::InvalidParams,
                        "invalid elicitation action: " + result.action);
                }
                MaybeApplyElicitationDefaults(result, params, options_);
                if (result.action == "accept" && params.requested_schema) {
                    if (!result.content || !result.content->IsObject()) {
                        throw McpError(McpErrorCode::InvalidParams,
                            "elicitation content must be an object");
                    }
                    std::string schema_error;
                    if (!detail::ValidateJsonSchema(*result.content,
                            *params.requested_schema, schema_error,
                            detail::SchemaMode::Modern2020)) {
                        throw McpError(McpErrorCode::InvalidParams,
                            "elicitation content does not match requestedSchema: " +
                            schema_error);
                    }
                }
                p.set_value(SerializeElicitResult(result));
            } catch (...) {
                p.set_exception(std::current_exception());
            }
        });

    handler_->SetNotificationHandler(notifications::kToolListChanged,
        [this](const JsonRpcNotification&) {
            response_cache_->Clear();
            ClearEtag();
        });
    handler_->SetNotificationHandler(notifications::kResourceListChanged,
        [this](const JsonRpcNotification&) {
            response_cache_->Clear();
            ClearEtag();
        });
    handler_->SetNotificationHandler(notifications::kPromptListChanged,
        [this](const JsonRpcNotification&) {
            response_cache_->Clear();
            ClearEtag();
        });
    handler_->SetNotificationHandler(notifications::kResourceUpdated,
        [this](const JsonRpcNotification& notif) {
            if (notif.params && notif.params->IsObject()) {
                if (auto* uri = notif.params->Find(detail::kUri);
                    uri && uri->IsString()) {
                    const auto key = CacheKey(methods::kReadResource, uri->GetString());
                    response_cache_->Invalidate(key);
                    InvalidateEtagKey(key);
                }
            }
        });

    handler_->SetNotificationHandler(notifications::kProgress,
        [this](const JsonRpcNotification& notif) {
            if (!notif.params || !notif.params->IsObject()) return;
            ProgressNotificationParams params;
            try {
                params = DeserializeProgressNotificationParams(*notif.params);
            } catch (...) {
                return;
            }
            auto key = std::visit([](const auto& v) -> std::string {
                using T = std::decay_t<decltype(v)>;
                if constexpr (std::is_same_v<T, std::string>) return v;
                else return std::to_string(v);
            }, params.progress_token);
            handler_->ResetTimeoutByProgressToken(key);
            ProgressCallback callback;
            {
                std::lock_guard<std::mutex> lk(progress_callbacks_mutex_);
                auto it = progress_callbacks_.find(key);
                if (it == progress_callbacks_.end()) return;
                callback = it->second;
            }
            try {
                callback(params);
            } catch (...) {
                MCP_LOG(Error, "progress notification handler threw");
            }
        });
    handler_->SetNotificationHandler(notifications::kSubscriptionsAcknowledged,
        [this](const JsonRpcNotification& notif) {
            std::string sid;
            if (notif.meta) {
                if (auto* v = notif.meta->Find(detail::kMetaSubscriptionIdKey);
                    v && v->IsString()) {
                    sid = v->GetString();
                }
            }
            std::optional<ClientNotificationHandler> user;
            {
                std::lock_guard<std::mutex> lk(ack_mutex_);
                if (pending_ack_id_ && *pending_ack_id_ == sid) {
                    pending_ack_id_.reset();
                    ack_cv_.notify_all();
                }
                user = user_ack_notification_handler_;
            }
            if (user) (*user)(notif);
        });
}

const ServerCapabilities& McpClient::GetServerCapabilities() const {
    return CurrentNegotiation()->capabilities;
}

const Implementation& McpClient::GetServerInfo() const {
    return CurrentNegotiation()->server_info;
}

std::optional<std::string> McpClient::GetInstructions() const {
    return CurrentNegotiation()->instructions;
}

std::string_view McpClient::GetNegotiatedProtocolVersion() const {
    return CurrentNegotiation()->negotiated_version;
}

bool McpClient::IsModernProtocol() const {
    return CurrentNegotiation()->is_modern;
}

void McpClient::SetSamplingHandler(SamplingHandler handler) {
    sampling_handler_ = std::move(handler);
    InstallSamplingHandler();
}

void McpClient::InstallSamplingHandler() {
    handler_->SetRequestHandler(methods::kCreateMessage,
        [this](const JsonRpcRequest& req, std::promise<JsonValue> p) {
            if (!sampling_handler_) {
                p.set_exception(std::make_exception_ptr(
                    McpError(McpErrorCode::MethodNotFound, "sampling not supported")));
                return;
            }
            CreateMessageRequestParams params;
            if (req.params) params = DeserializeCreateMessageRequestParams(*req.params);
            if (params.tools || params.tool_choice) {
                const auto& caps = options_.capabilities;
                if (!caps || !caps->sampling || !caps->sampling->tools) {
                    JsonValue sampling(JsonValue::object_tag);
                    sampling[detail::kTools] = JsonValue(JsonValue::object_tag);
                    JsonValue required(JsonValue::object_tag);
                    required[detail::kSampling] = std::move(sampling);
                    JsonValue data(JsonValue::object_tag);
                    data[detail::kRequiredCapabilities] = std::move(required);
                    p.set_exception(std::make_exception_ptr(
                        McpError(McpErrorCode::MissingRequiredClientCapability,
                            "Missing required client capability: sampling.tools",
                            std::move(data))));
                    return;
                }
            }
            try {
                ValidateSamplingToolMessageBalance(params);
                auto result = (*sampling_handler_)(params);
                p.set_value(SerializeCreateMessageResult(result));
            } catch (...) {
                p.set_exception(std::current_exception());
            }
        });
}

void McpClient::SetRootsHandler(RootsHandler handler) {
    roots_handler_ = std::move(handler);
    InstallRootsHandler();
}

void McpClient::InstallRootsHandler() {
    handler_->SetRequestHandler(methods::kListRoots,
        [this](const JsonRpcRequest& req, std::promise<JsonValue> p) {
            (void)req;
            if (!roots_handler_) {
                p.set_exception(std::make_exception_ptr(
                    McpError(McpErrorCode::MethodNotFound, "roots not supported")));
                return;
            }
            try {
                auto result = (*roots_handler_)(ListRootsRequestParams{});
                p.set_value(SerializeListRootsResult(result));
            } catch (...) {
                p.set_exception(std::current_exception());
            }
        });
}

void McpClient::SetElicitationHandler(ElicitationHandler handler) {
    elicitation_handler_ = std::move(handler);
}

void McpClient::SetUrlElicitationHandler(UrlElicitationHandler handler) {
    url_elicitation_handler_ = std::move(handler);
}

void McpClient::SetLegacyUrlElicitationHandler(
    std::function<void(const ElicitRequestParams&)> handler)
{
    url_elicitation_handler_ = [handler = std::move(handler)](
        const ElicitRequestParams& params) {
        handler(params);
        ElicitResult result;
        result.action = "accept";
        return result;
    };
}

void McpClient::SetNotificationHandler(
    std::string_view method, ClientNotificationHandler handler)
{
    if (method == notifications::kSubscriptionsAcknowledged) {
        std::lock_guard<std::mutex> lk(ack_mutex_);
        user_ack_notification_handler_ = std::move(handler);
        return;
    }
    auto nh = std::move(handler);
    handler_->SetNotificationHandler(method,
        [nh](const JsonRpcNotification& notif) {
            nh(notif);
        });
}

void McpClient::SetLoggingHandler(
    std::function<void(const LoggingMessageNotificationParams&)> handler)
{
    logging_handler_ = std::move(handler);
    handler_->SetNotificationHandler(notifications::kMessage,
        [this](const JsonRpcNotification& notif) {
            if (!logging_handler_) return;
            if (!notif.params || !notif.params->IsObject()) return;
            try {
                (*logging_handler_)(
                    DeserializeLoggingMessageNotificationParams(*notif.params));
            } catch (...) {
                MCP_LOG(Error, "logging notification handler threw");
            }
        });
}

std::optional<std::string> McpClient::AttachProgressCallback(
    const RequestOptions& options, RequestMeta& meta)
{
    if (!options.on_progress) return std::nullopt;

    std::string key;
    bool explicit_token = false;
    if (options.meta && options.meta->IsObject()) {
        if (auto* pt = options.meta->Find(detail::kProgressToken)) {
            if (pt->IsString()) {
                key = pt->GetString();
                meta.progress_token = key;
                explicit_token = true;
            } else if (pt->IsInt()) {
                key = std::to_string(pt->GetInt());
                meta.progress_token = pt->GetInt();
                explicit_token = true;
            }
        }
    }
    if (!explicit_token) {
        auto token = next_progress_token_.fetch_add(1);
        key = std::to_string(token);
        meta.progress_token = token;
    }

    {
        std::lock_guard<std::mutex> lk(progress_callbacks_mutex_);
        progress_callbacks_[key] = options.on_progress;
    }
    return key;
}

void McpClient::DetachProgressCallback(const std::string& key) {
    std::lock_guard<std::mutex> lk(progress_callbacks_mutex_);
    progress_callbacks_.erase(key);
}

static bool TryFulfillInputRequired(
    const JsonValue& result_json,
    const ClientOptions& options,
    const std::optional<ElicitationHandler>& elicitation_handler,
    const std::optional<UrlElicitationHandler>& url_elicitation_handler,
    const std::optional<SamplingHandler>& sampling_handler,
    const std::optional<RootsHandler>& roots_handler,
    JsonValue& out_input_responses,
    std::optional<std::string>& out_request_state,
    bool& out_state_only)
{
    auto* rt = result_json.Find("resultType");
    if (!rt || rt->GetString() != "input_required") {
        return false;
    }

    if (!options.input_required_config || !options.input_required_config->auto_fulfill) {
        return false;
    }

    auto input_req = DeserializeInputRequiredResult(result_json);

    for (const auto& entry : input_req.input_requests) {
        const auto& request = entry.second;
        if (request.method == methods::kElicit) {
            auto params = DeserializeElicitRequestParams(request.params);
            if (params.mode != "url" && !elicitation_handler) {
                return false;
            }
        } else if (request.method == methods::kCreateMessage) {
            if (!sampling_handler) return false;
        } else if (request.method == methods::kListRoots) {
            if (!roots_handler) return false;
        }
    }

    out_request_state = input_req.request_state;

    if (input_req.input_requests.empty()) {
        out_state_only = true;
        return true;
    }
    out_state_only = false;

    JsonValue responses(JsonValue::object_tag);

    for (const auto& [key, request] : input_req.input_requests) {
        if (request.method == methods::kElicit) {
            auto elicit_params = DeserializeElicitRequestParams(request.params);
            if (elicit_params.mode == "url") {
                auto url_result = InvokeUrlElicitationHandler(
                    url_elicitation_handler, elicit_params);
                responses[key] = MakeInputResponseFromElicitResult(url_result);
            } else {
                auto elicit_result = (*elicitation_handler)(elicit_params);
                MaybeApplyElicitationDefaults(elicit_result, elicit_params, options);
                responses[key] = MakeInputResponseFromElicitResult(elicit_result);
            }
        } else if (request.method == methods::kCreateMessage) {
            auto sampling_result = (*sampling_handler)(
                DeserializeCreateMessageRequestParams(request.params));
            responses[key] = MakeInputResponseFromCreateMessageResult(sampling_result);
        } else if (request.method == methods::kListRoots) {
            auto roots_result = (*roots_handler)(
                DeserializeListRootsRequestParams(request.params));
            responses[key] = MakeInputResponseFromListRootsResult(roots_result);
        } else {
            throw McpError(McpErrorCode::HandlerError,
                "unsupported input request method: " + request.method);
        }
    }

    out_input_responses = std::move(responses);
    return true;
}

JsonValue McpClient::SendRequestWithMrtr(
    std::string_view method,
    JsonValue params_json,
    const RequestMeta& meta,
    std::chrono::milliseconds timeout)
{
    try {
        return SendRequestWithMrtrOnce(method, params_json, meta, timeout);
    } catch (const McpError& e) {
        if (e.Code() != McpErrorCode::SessionExpired ||
            !options_.reinit_on_expired_session) {
            throw;
        }
        RecoverExpiredSession();
        return SendRequestWithMrtrOnce(method, params_json, meta, timeout);
    }
}

JsonValue McpClient::SendRequestWithMrtrOnce(
    std::string_view method,
    JsonValue params_json,
    const RequestMeta& meta,
    std::chrono::milliseconds timeout)
{
    auto& cfg = options_.input_required_config;
    int max_rounds = cfg ? cfg->max_rounds : 0;
    auto round_timeout = cfg
        ? (std::min)(
            std::chrono::duration_cast<std::chrono::milliseconds>(cfg->round_timeout),
            timeout)
        : timeout;
    auto total_budget = cfg ? cfg->max_total_timeout : std::chrono::seconds(0);
    auto flow_start = std::chrono::steady_clock::now();
    int state_only_rounds = 0;

    for (int round = 0; round <= max_rounds; ++round) {
        auto effective_timeout = round_timeout;
        if (total_budget.count() > 0) {
            auto elapsed = std::chrono::steady_clock::now() - flow_start;
            auto remaining = total_budget - elapsed;
            if (remaining <= std::chrono::seconds(0)) {
                throw McpError(McpErrorCode::RequestTimeout,
                    "MRTR: exceeded max_total_timeout");
            }
            if (remaining < effective_timeout)
                effective_timeout = std::chrono::duration_cast<std::chrono::seconds>(remaining);
        }
        auto future = handler_->SendRequest(method, params_json, meta, effective_timeout);
        auto result_json = future.get();

        auto error = ExtractProtocolError(result_json);
        if (error.is_error) {
            std::optional<JsonValue> error_data;
            if (auto* data_value = result_json.Find(detail::kData))
                error_data = *data_value;
            throw McpError(error.code, std::move(error.message),
                std::move(error_data));
        }

        JsonValue input_responses(JsonValue::object_tag);
        std::optional<std::string> request_state;
        bool state_only = false;
        if (TryFulfillInputRequired(result_json, options_, elicitation_handler_,
                url_elicitation_handler_, sampling_handler_, roots_handler_,
                input_responses, request_state, state_only)) {
            if (state_only) {
                int64_t delay_ms = kMrtrStateOnlyBackoffBase.count()
                    << (std::min)(state_only_rounds, 3);
                delay_ms = (std::min)(delay_ms, kMrtrStateOnlyBackoffMax.count());
                std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                ++state_only_rounds;
            } else {
                state_only_rounds = 0;
                params_json[detail::kInputResponses] = std::move(input_responses);
            }
            if (request_state) params_json[detail::kRequestState] = JsonValue(*request_state);
            continue;
        }

        return result_json;
    }

    throw McpError(McpErrorCode::InternalError,
        "MRTR: exceeded max_rounds (" + std::to_string(max_rounds) + ")");
}

void McpClient::RecoverExpiredSession() {
    uint64_t observed = session_generation_.load();
    std::lock_guard<std::mutex> lk(reinit_mutex_);
    if (session_generation_.load() != observed) return;
    PublishNegotiation(NegotiateProtocol());
    session_generation_.fetch_add(1);
}

void McpClient::CacheIfHinted(std::string_view key, const JsonValue& result,
    std::string_view auth_context)
{
    auto* hint = result.Find(detail::kCacheHint);
    auto* ttl = result.Find(detail::kTTLMs);
    if (!ttl && hint && hint->IsObject()) ttl = hint->Find(detail::kTTLMs);
    if (!ttl || !ttl->IsInt() || ttl->GetInt() <= 0) return;
    auto* scope = result.Find(detail::kCacheScope);
    if (!scope && hint && hint->IsObject()) scope = hint->Find(detail::kCacheScope);
    auto entry_scope = scope && scope->IsString() &&
            scope->GetString() == detail::kCacheScopePrivate
        ? detail::ResponseCache::Scope::Private
        : detail::ResponseCache::Scope::Public;
    response_cache_->Store(
        key, entry_scope, result,
        std::chrono::milliseconds(ttl->GetInt()), auth_context);
}

std::string McpClient::CurrentCacheAuthContext() {
    std::string current = options_.cache_auth_context
        ? options_.cache_auth_context()
        : std::string();
    std::lock_guard<std::mutex> lock(cache_auth_mutex_);
    if (current != last_cache_auth_context_) {
        response_cache_->ClearPrivate();
        last_cache_auth_context_ = current;
    }
    return current;
}

std::string McpClient::EtagKey(
    std::string_view auth_context, std::string_view key)
{
    if (auth_context.empty()) return std::string(key);
    std::string out(auth_context);
    out.push_back(detail::kCacheAuthContextSeparator);
    out.append(key);
    return out;
}

std::optional<std::string> McpClient::GetStoredEtag(
    const std::string& key, std::string_view auth_context)
{
    if (!IsEtagCacheEnabled() || !options_.enable_etag_cache) return std::nullopt;
    std::lock_guard<std::mutex> lk(etag_mutex_);
    auto it = etag_entries_.find(EtagKey(auth_context, key));
    if (it == etag_entries_.end()) return std::nullopt;
    return it->second.etag;
}

std::optional<JsonValue> McpClient::GetStoredEtagBody(
    const std::string& key, std::string_view auth_context)
{
    std::lock_guard<std::mutex> lk(etag_mutex_);
    auto it = etag_entries_.find(EtagKey(auth_context, key));
    if (it == etag_entries_.end()) return std::nullopt;
    return it->second.body;
}

void McpClient::StoreEtagBody(const std::string& key, const JsonValue& result,
    std::string_view auth_context)
{
    if (!IsEtagCacheEnabled() || !options_.enable_etag_cache) return;
    auto* et = result.Find(kEtagField);
    if (!et || !et->IsString() || et->GetString().empty()) return;
    const auto qualified = EtagKey(auth_context, key);
    std::lock_guard<std::mutex> lk(etag_mutex_);
    if (etag_entries_.find(qualified) == etag_entries_.end()) {
        etag_order_.push_back(qualified);
    }
    etag_entries_[qualified] = EtagEntry{et->GetString(), result};
    while (etag_entries_.size() > kMaxEtagEntries && !etag_order_.empty()) {
        auto oldest = etag_order_.front();
        etag_order_.pop_front();
        etag_entries_.erase(oldest);
    }
}

void McpClient::MaybeAttachEtag(
    const std::string& key, RequestMeta& meta, std::string_view auth_context)
{
    auto etag = GetStoredEtag(key, auth_context);
    if (!etag) return;
    if (!meta.extensions) meta.extensions = JsonValue(JsonValue::object_tag);
    (*meta.extensions)[kIfNoneMatchField] = JsonValue(*etag);
}

void McpClient::InvalidateEtagKey(std::string_view key) {
    const std::string suffix =
        std::string(1, detail::kCacheAuthContextSeparator) + std::string(key);
    std::lock_guard<std::mutex> lk(etag_mutex_);
    for (auto it = etag_entries_.begin(); it != etag_entries_.end();) {
        const auto& stored = it->first;
        if (stored == key ||
            (stored.size() >= suffix.size() &&
             stored.compare(stored.size() - suffix.size(),
                 suffix.size(), suffix) == 0)) {
            it = etag_entries_.erase(it);
        } else {
            ++it;
        }
    }
    etag_order_.erase(
        std::remove_if(etag_order_.begin(), etag_order_.end(),
            [this](const std::string& k) {
                return etag_entries_.find(k) == etag_entries_.end();
            }),
        etag_order_.end());
}

void McpClient::ClearEtag() {
    std::lock_guard<std::mutex> lk(etag_mutex_);
    etag_entries_.clear();
    etag_order_.clear();
}

ListToolsResult McpClient::ListTools(
    std::optional<std::string> cursor)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto key = CacheKey(methods::kListTools,
        cursor ? std::string_view(*cursor) : std::string_view());
    auto auth_context = CurrentCacheAuthContext();
    if (auto cached = response_cache_->GetAny(
            key, std::nullopt, auth_context)) {
        return DeserializeListToolsResult(*cached);
    }
    MaybeAttachEtag(key, meta, auth_context);
    auto result = ListPages(*handler_, methods::kListTools, "tools", meta, cursor);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeListToolsResult(*cached);
    }
    StoreEtagBody(key, result, auth_context);
    CacheIfHinted(key, result, auth_context);
    return DeserializeListToolsResult(result);
}

ListToolsResult McpClient::ListToolsAll() {
    ListToolsResult all;
    std::optional<std::string> cursor;
    for (size_t page = 0; page < kMaxListPages; ++page) {
        auto page_result = ListTools(cursor);
        for (auto& tool : page_result.tools) all.tools.push_back(std::move(tool));
        if (!page_result.next_cursor || page_result.next_cursor->empty())
            return all;
        cursor = std::move(page_result.next_cursor);
    }
    throw McpError(McpErrorCode::ProtocolViolation,
        "list pagination did not converge within " +
        std::to_string(kMaxListPages) + " pages");
}

ListToolsResult McpClient::SearchTools(
    std::optional<std::string> query,
    std::optional<int64_t> page_size)
{
    ListToolsResult all;
    std::optional<std::string> cursor;
    for (size_t page = 0; page < kMaxListPages; ++page) {
        auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
        PaginatedRequestParams params;
        params.cursor = cursor;
        JsonValue req_json = SerializePaginatedRequestParams(params);
        if (options_.enable_progressive_discovery) {
            if (query && !query->empty()) req_json["query"] = JsonValue(*query);
            if (page_size) req_json["pageSize"] = JsonValue(*page_size);
        }
        auto result_json = DoSendRequest(*handler_, methods::kListTools,
            std::move(req_json), meta, kDefaultRequestTimeout);
        auto page_result = DeserializeListToolsResult(result_json);
        for (auto& tool : page_result.tools) all.tools.push_back(std::move(tool));
        if (!page_result.next_cursor || page_result.next_cursor->empty())
            return all;
        cursor = std::move(page_result.next_cursor);
    }
    throw McpError(McpErrorCode::ProtocolViolation,
        "list pagination did not converge within " +
        std::to_string(kMaxListPages) + " pages");
}

static std::optional<JsonValue> ResolveTaskResult(
    McpClient& client, const ClientOptions& options, const JsonValue& result_json)
{
    auto* rt = result_json.Find("resultType");
    if (!rt || rt->GetString() != "task") return std::nullopt;

    if (!DeclaresTasksExtension(options) &&
        IsModernProtocolVersion(client.GetNegotiatedProtocolVersion())) {
        throw McpError(McpErrorCode::HandlerError,
            "received task result without declaring tasks extension io.modelcontextprotocol/tasks");
    }

    auto* tid = result_json.Find(detail::kTaskId);
    if (!tid || !tid->IsString()) {
        throw McpError(McpErrorCode::InvalidParams,
            "task result missing valid taskId");
    }
    auto task_id = tid->GetString();
    auto task_result = client.PollTaskToCompletion(task_id);

    if (task_result.status == "failed") {
        throw McpError(McpErrorCode::InternalError,
            "Task failed: " + task_id +
            (task_result.error_message ? ": " + *task_result.error_message : ""));
    }
    if (task_result.status == "cancelled") {
        throw McpError(McpErrorCode::InternalError,
            "Task cancelled: " + task_id);
    }
    return task_result.result;
}

CallToolResult McpClient::CallTool(
    std::string_view name,
    std::optional<JsonValue> arguments,
    const RequestOptions& options)
{
    CallToolRequestParams params;
    params.name = std::string(name);
    params.arguments = std::move(arguments);

    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;
    auto progress_key = AttachProgressCallback(options, meta);
    std::optional<ScopedProgressCleanup> progress_cleanup;
    if (progress_key) {
        progress_cleanup.emplace([this, key = *progress_key] {
            DetachProgressCallback(key);
        });
    }

    JsonValue req_json(JsonValue::object_tag);
    req_json[detail::kName] = JsonValue(params.name);
    req_json["arguments"] = params.arguments.value_or(JsonValue(JsonValue::object_tag));

    auto round_timeout = options_.input_required_config
        ? options_.input_required_config->round_timeout
        : kTaskRequestTimeout;
    JsonValue retry_params = req_json;
    JsonValue result_json;
    try {
        result_json = SendRequestWithMrtr(
            methods::kCallTool, std::move(req_json), meta, round_timeout);
    } catch (const McpError& e) {
        if (e.Code() != McpErrorCode::HeaderMismatch) throw;
        response_cache_->Clear();
        (void)ListTools();
        result_json = SendRequestWithMrtr(
            methods::kCallTool, std::move(retry_params), meta, round_timeout);
    }

    if (auto task_payload = ResolveTaskResult(*this, options_, result_json)) {
        return task_payload->IsNull()
            ? CallToolResult{}
            : DeserializeCallToolResult(*task_payload);
    }
    return DeserializeCallToolResult(result_json);
}

ListResourcesResult McpClient::ListResources(
    std::optional<std::string> cursor)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto key = CacheKey(methods::kListResources,
        cursor ? std::string_view(*cursor) : std::string_view());
    auto auth_context = CurrentCacheAuthContext();
    if (auto cached = response_cache_->GetAny(
            key, std::nullopt, auth_context)) {
        return DeserializeListResourcesResult(*cached);
    }
    MaybeAttachEtag(key, meta, auth_context);
    auto result = ListPages(*handler_, methods::kListResources, "resources", meta, cursor);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeListResourcesResult(*cached);
    }
    StoreEtagBody(key, result, auth_context);
    CacheIfHinted(key, result, auth_context);
    return DeserializeListResourcesResult(result);
}

ListResourcesResult McpClient::ListResourcesAll() {
    ListResourcesResult all;
    std::optional<std::string> cursor;
    for (size_t page = 0; page < kMaxListPages; ++page) {
        auto page_result = ListResources(cursor);
        for (auto& resource : page_result.resources)
            all.resources.push_back(std::move(resource));
        if (!page_result.next_cursor || page_result.next_cursor->empty())
            return all;
        cursor = std::move(page_result.next_cursor);
    }
    throw McpError(McpErrorCode::ProtocolViolation,
        "list pagination did not converge within " +
        std::to_string(kMaxListPages) + " pages");
}

ListResourceTemplatesResult McpClient::ListResourceTemplates(
    std::optional<std::string> cursor)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto key = CacheKey(methods::kListResourceTemplates,
        cursor ? std::string_view(*cursor) : std::string_view());
    auto auth_context = CurrentCacheAuthContext();
    if (auto cached = response_cache_->GetAny(
            key, std::nullopt, auth_context)) {
        return DeserializeListResourceTemplatesResult(*cached);
    }
    MaybeAttachEtag(key, meta, auth_context);
    auto result = ListPages(*handler_, methods::kListResourceTemplates, "resourceTemplates", meta, cursor);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeListResourceTemplatesResult(*cached);
    }
    StoreEtagBody(key, result, auth_context);
    CacheIfHinted(key, result, auth_context);
    return DeserializeListResourceTemplatesResult(result);
}

ListResourceTemplatesResult McpClient::ListResourceTemplatesAll() {
    ListResourceTemplatesResult all;
    std::optional<std::string> cursor;
    for (size_t page = 0; page < kMaxListPages; ++page) {
        auto page_result = ListResourceTemplates(cursor);
        for (auto& tmpl : page_result.resource_templates)
            all.resource_templates.push_back(std::move(tmpl));
        if (!page_result.next_cursor || page_result.next_cursor->empty())
            return all;
        cursor = std::move(page_result.next_cursor);
    }
    throw McpError(McpErrorCode::ProtocolViolation,
        "list pagination did not converge within " +
        std::to_string(kMaxListPages) + " pages");
}

ReadResourceResult McpClient::ReadResource(
    std::string_view uri, const CacheableRequestOptions& options)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;

    auto mode = options.cache_mode.value_or("use");
    auto key = CacheKey(methods::kReadResource, uri);
    auto auth_context = CurrentCacheAuthContext();
    if (mode != "bypass" && mode != "refresh") {
        std::optional<std::chrono::milliseconds> max_age;
        if (options.max_age_ms)
            max_age = std::chrono::milliseconds(*options.max_age_ms);
        if (auto cached = response_cache_->GetAny(
                key, max_age, auth_context)) {
            return DeserializeReadResourceResult(*cached);
        }
    }

    JsonValue req_json(JsonValue::object_tag);
    req_json["uri"] = JsonValue(std::string(uri));

    auto timeout = options.read_timeout_ms
        ? std::chrono::milliseconds(*options.read_timeout_ms)
        : kDefaultRequestTimeout;
    MaybeAttachEtag(key, meta, auth_context);
    auto result_json = SendRequestWithMrtr(
        methods::kReadResource, std::move(req_json), meta, timeout);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result_json)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeReadResourceResult(*cached);
    }
    StoreEtagBody(key, result_json, auth_context);
    if (mode != "bypass") CacheIfHinted(key, result_json, auth_context);
    return DeserializeReadResourceResult(result_json);
}

EmptyResult McpClient::SubscribeResource(std::string_view uri) {
    SubscribeRequestParams params;
    params.uri = std::string(uri);
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto result = DoSendRequest(*handler_, methods::kSubscribeResource,
        SerializeResourceRequestParams(params), meta, kDefaultRequestTimeout);
    return DeserializeEmptyResult(result);
}

EmptyResult McpClient::UnsubscribeResource(std::string_view uri) {
    UnsubscribeRequestParams params;
    params.uri = std::string(uri);
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto result = DoSendRequest(*handler_, methods::kUnsubscribeResource,
        SerializeResourceRequestParams(params), meta, kDefaultRequestTimeout);
    return DeserializeEmptyResult(result);
}

ListPromptsResult McpClient::ListPrompts(
    std::optional<std::string> cursor)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto key = CacheKey(methods::kListPrompts,
        cursor ? std::string_view(*cursor) : std::string_view());
    auto auth_context = CurrentCacheAuthContext();
    if (auto cached = response_cache_->GetAny(
            key, std::nullopt, auth_context)) {
        return DeserializeListPromptsResult(*cached);
    }
    MaybeAttachEtag(key, meta, auth_context);
    auto result = ListPages(*handler_, methods::kListPrompts, "prompts", meta, cursor);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeListPromptsResult(*cached);
    }
    StoreEtagBody(key, result, auth_context);
    CacheIfHinted(key, result, auth_context);
    return DeserializeListPromptsResult(result);
}

ListPromptsResult McpClient::ListPromptsAll() {
    ListPromptsResult all;
    std::optional<std::string> cursor;
    for (size_t page = 0; page < kMaxListPages; ++page) {
        auto page_result = ListPrompts(cursor);
        for (auto& prompt : page_result.prompts) all.prompts.push_back(std::move(prompt));
        if (!page_result.next_cursor || page_result.next_cursor->empty())
            return all;
        cursor = std::move(page_result.next_cursor);
    }
    throw McpError(McpErrorCode::ProtocolViolation,
        "list pagination did not converge within " +
        std::to_string(kMaxListPages) + " pages");
}

GetPromptResult McpClient::GetPrompt(
    std::string_view name,
    std::optional<JsonValue> arguments,
    const RequestOptions& options)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;
    auto progress_key = AttachProgressCallback(options, meta);
    std::optional<ScopedProgressCleanup> progress_cleanup;
    if (progress_key) {
        progress_cleanup.emplace([this, key = *progress_key] {
            DetachProgressCallback(key);
        });
    }

    JsonValue req_json(JsonValue::object_tag);
    req_json[detail::kName] = JsonValue(std::string(name));
    req_json["arguments"] = arguments.value_or(JsonValue(JsonValue::object_tag));

    auto timeout = options.read_timeout_ms
        ? std::chrono::milliseconds(*options.read_timeout_ms)
        : kDefaultRequestTimeout;
    auto result_json = SendRequestWithMrtr(
        methods::kGetPrompt, std::move(req_json), meta, timeout);

    if (auto task_payload = ResolveTaskResult(*this, options_, result_json)) {
        return task_payload->IsNull()
            ? GetPromptResult{}
            : DeserializeGetPromptResult(*task_payload);
    }
    return DeserializeGetPromptResult(result_json);
}

SkillsListResult McpClient::ListSkills(
    std::optional<std::string> cursor)
{
    if (!options_.enable_skills_extension) {
        throw McpError(McpErrorCode::MethodNotFound, "skills extension is disabled");
    }
    if (ResolveSkillRoute(CurrentNegotiation()->negotiated_version, CurrentNegotiation()->capabilities) ==
        SkillRoute::Legacy) {
        throw McpError(McpErrorCode::MethodNotFound,
            "skills extension requires a modern protocol version");
    }
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto key = CacheKey(methods::kListSkills,
        cursor ? std::string_view(*cursor) : std::string_view());
    auto auth_context = CurrentCacheAuthContext();
    if (auto cached = response_cache_->GetAny(
            key, std::nullopt, auth_context)) {
        return DeserializeSkillsListResult(*cached);
    }
    MaybeAttachEtag(key, meta, auth_context);
    auto result = ListPages(*handler_, methods::kListSkills, "skills", meta, cursor);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeSkillsListResult(*cached);
    }
    if (auto* hint = result.Find(detail::kCacheHint); hint && hint->IsObject()) {
        if (!result.Contains(detail::kTTLMs)) {
            if (auto* ttl = hint->Find(detail::kTTLMs)) result[detail::kTTLMs] = *ttl;
        }
        if (!result.Contains(detail::kCacheScope)) {
            if (auto* scope = hint->Find(detail::kCacheScope))
                result[detail::kCacheScope] = *scope;
        }
    }
    StoreEtagBody(key, result, auth_context);
    CacheIfHinted(key, result, auth_context);
    return DeserializeSkillsListResult(result);
}

SkillsGetResult McpClient::GetSkill(
    std::string_view uri, const CacheableRequestOptions& options)
{
    if (!options_.enable_skills_extension) {
        throw McpError(McpErrorCode::MethodNotFound, "skills extension is disabled");
    }
    if (ResolveSkillRoute(CurrentNegotiation()->negotiated_version, CurrentNegotiation()->capabilities) ==
        SkillRoute::Legacy) {
        throw McpError(McpErrorCode::MethodNotFound,
            "skills extension requires a modern protocol version");
    }
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;

    auto mode = options.cache_mode.value_or("use");
    auto key = CacheKey(methods::kGetSkill, uri);
    auto auth_context = CurrentCacheAuthContext();
    if (mode != "bypass" && mode != "refresh") {
        std::optional<std::chrono::milliseconds> max_age;
        if (options.max_age_ms)
            max_age = std::chrono::milliseconds(*options.max_age_ms);
        if (auto cached = response_cache_->GetAny(
                key, max_age, auth_context)) {
            return DeserializeSkillsGetResult(*cached);
        }
    }

    JsonValue req_json(JsonValue::object_tag);
    req_json["uri"] = JsonValue(std::string(uri));

    auto timeout = options.read_timeout_ms
        ? std::chrono::milliseconds(*options.read_timeout_ms)
        : kDefaultRequestTimeout;
    MaybeAttachEtag(key, meta, auth_context);
    auto result_json = SendRequestWithMrtr(
        methods::kGetSkill, std::move(req_json), meta, timeout);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result_json)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeSkillsGetResult(*cached);
    }
    StoreEtagBody(key, result_json, auth_context);
    if (mode != "bypass") CacheIfHinted(key, result_json, auth_context);
    return DeserializeSkillsGetResult(result_json);
}

ReadDirectoryResult McpClient::ReadDirectory(
    std::string_view uri, std::optional<std::string> cursor,
    const CacheableRequestOptions& options)
{
    if (!options_.enable_skills_extension) {
        throw McpError(McpErrorCode::MethodNotFound, "skills extension is disabled");
    }
    if (ResolveSkillRoute(CurrentNegotiation()->negotiated_version, CurrentNegotiation()->capabilities) ==
        SkillRoute::Legacy) {
        throw McpError(McpErrorCode::MethodNotFound,
            "skills extension requires a modern protocol version");
    }
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;

    auto mode = options.cache_mode.value_or("use");
    std::string context(uri);
    if (cursor) {
        context.push_back('\x1F');
        context += *cursor;
    }
    auto key = CacheKey(methods::kReadDirectory, context);
    auto auth_context = CurrentCacheAuthContext();
    if (mode != "bypass" && mode != "refresh") {
        std::optional<std::chrono::milliseconds> max_age;
        if (options.max_age_ms)
            max_age = std::chrono::milliseconds(*options.max_age_ms);
        if (auto cached = response_cache_->GetAny(
                key, max_age, auth_context)) {
            return DeserializeReadDirectoryResult(*cached);
        }
    }

    JsonValue req_json(JsonValue::object_tag);
    req_json["uri"] = JsonValue(std::string(uri));
    if (cursor) req_json["cursor"] = JsonValue(*cursor);

    auto timeout = options.read_timeout_ms
        ? std::chrono::milliseconds(*options.read_timeout_ms)
        : kDefaultRequestTimeout;
    MaybeAttachEtag(key, meta, auth_context);
    auto result_json = SendRequestWithMrtr(
        methods::kReadDirectory, std::move(req_json), meta, timeout);
    if (IsEtagCacheEnabled() && options_.enable_etag_cache &&IsNotModifiedResult(result_json)) {
        if (auto cached = GetStoredEtagBody(key, auth_context))
            return DeserializeReadDirectoryResult(*cached);
    }
    StoreEtagBody(key, result_json, auth_context);
    if (mode != "bypass") CacheIfHinted(key, result_json, auth_context);
    return DeserializeReadDirectoryResult(result_json);
}

SkillReadResult McpClient::ReadSkill(
    std::string_view uri, const CacheableRequestOptions& options)
{
    return ReadSkill(uri, options, SkillReadParts::All);
}

SkillReadResult McpClient::ReadSkill(
    std::string_view uri, const CacheableRequestOptions& options, SkillReadParts parts)
{
    SkillReadResult result;
    auto get = GetSkill(uri, options);
    result.skill = std::move(get.skill);

    std::string limits_error;
    if (!CheckSkillLimits(result.skill, limits_error)) {
        SkillDiagnostic diagnostic;
        diagnostic.uri = result.skill.uri;
        diagnostic.reason = "size_mismatch";
        result.diagnostics.push_back(std::move(diagnostic));
        return result;
    }

    const bool need_body = parts != SkillReadParts::FrontmatterOnly;
    const bool need_frontmatter = parts != SkillReadParts::BodyOnly;

    auto load_bytes = [&](const SkillResource& file, std::string& bytes,
                          std::string& error_out) -> bool {
        auto read = ReadResource(file.uri, options);
        std::string raw;
        bool is_blob = false;
        for (const auto& content : read.contents) {
            if (auto* text = std::get_if<TextResourceContents>(&content)) {
                raw = text->text;
                break;
            }
            if (auto* blob = std::get_if<BlobResourceContents>(&content)) {
                raw = blob->blob;
                is_blob = true;
                break;
            }
        }
        std::string prep_error;
        SkillBlob blob = is_blob
            ? SkillBlob::FromEncoded(std::move(raw), prep_error)
            : SkillBlob::FromText(std::move(raw), prep_error);
        if (!prep_error.empty()) {
            error_out = prep_error;
            return false;
        }
        if (!blob.Decode(error_out)) return false;
        bytes = blob.Decoded();
        return true;
    };

    auto* manifest = std::get_if<std::vector<SkillResource>>(&result.skill.resources);
    std::optional<std::string> entry_bytes;
    bool entry_failed = false;
    if (manifest && need_body) {
        for (const auto& file : *manifest) {
            std::string bytes;
            std::string load_error;
            if (!load_bytes(file, bytes, load_error)) {
                SkillDiagnostic diagnostic;
                diagnostic.uri = file.uri;
                diagnostic.reason = "invalid_encoding";
                result.diagnostics.push_back(std::move(diagnostic));
                if (file.uri == result.skill.uri) entry_failed = true;
                continue;
            }
            std::string file_error;
            if (!VerifyFileBytes(file, bytes, file_error)) {
                SkillDiagnostic diagnostic;
                diagnostic.uri = file.uri;
                diagnostic.reason = file_error.find("size") != std::string::npos
                    ? "size_mismatch" : "digest_mismatch";
                result.diagnostics.push_back(std::move(diagnostic));
                if (file.uri == result.skill.uri) entry_failed = true;
                continue;
            }
            if (file.uri == result.skill.uri) entry_bytes = bytes;
            SkillFileContent content;
            content.uri = file.uri;
            content.bytes = std::move(bytes);
            result.files.push_back(std::move(content));
        }
    }

    if (need_frontmatter && !entry_failed) {
        const SkillResource* entry = nullptr;
        if (manifest) {
            for (const auto& file : *manifest) {
                if (file.uri == result.skill.uri) {
                    entry = &file;
                    break;
                }
            }
            if (!entry) {
                constexpr std::string_view kSuffix = "/SKILL.md";
                for (const auto& file : *manifest) {
                    if (file.uri.size() >= kSuffix.size() &&
                        file.uri.compare(file.uri.size() - kSuffix.size(),
                            kSuffix.size(), kSuffix) == 0) {
                        entry = &file;
                        break;
                    }
                }
            }
        }
        std::string bytes;
        bool ready = false;
        if (entry) {
            if (entry_bytes.has_value()) {
                bytes = *entry_bytes;
                ready = true;
            } else {
                std::string load_error;
                if (load_bytes(*entry, bytes, load_error)) {
                    std::string file_error;
                    ready = VerifyFileBytes(*entry, bytes, file_error);
                    if (!ready) {
                        SkillDiagnostic diagnostic;
                        diagnostic.uri = entry->uri;
                        diagnostic.reason = file_error.find("size") != std::string::npos
                            ? "size_mismatch" : "digest_mismatch";
                        result.diagnostics.push_back(std::move(diagnostic));
                    }
                } else {
                    SkillDiagnostic diagnostic;
                    diagnostic.uri = entry->uri;
                    diagnostic.reason = "invalid_encoding";
                    result.diagnostics.push_back(std::move(diagnostic));
                }
            }
        }
        std::string frontmatter_error;
        const bool verified = ready
            ? VerifyFrontmatterBytes(result.skill, bytes, frontmatter_error)
            : VerifyFrontmatter(result.skill, result.skill.frontmatter, frontmatter_error);
        if (!verified) {
            const bool invalid = frontmatter_error.find("yaml") != std::string::npos ||
                frontmatter_error.find("encoded") != std::string::npos ||
                frontmatter_error.find("decoded") != std::string::npos ||
                frontmatter_error.find("unterminated") != std::string::npos;
            SkillDiagnostic diagnostic;
            diagnostic.uri = result.skill.uri;
            diagnostic.reason = invalid ? "frontmatter_invalid" : "frontmatter_mismatch";
            result.diagnostics.push_back(std::move(diagnostic));
        }
    }
    return result;
}

SkillDirectoryReadResult McpClient::ReadSkillDirectory(
    std::string_view uri, const CacheableRequestOptions& options)
{
    SkillDirectoryReadResult result;
    std::optional<std::string> cursor;
    for (size_t page = 0; page < kMaxListPages; ++page) {
        auto directory = ReadDirectory(uri, cursor, options);
        for (const auto& child : directory.resources) {
            constexpr std::string_view kSkillSuffix = "/SKILL.md";
            if (child.uri.size() < kSkillSuffix.size() ||
                child.uri.compare(child.uri.size() - kSkillSuffix.size(),
                    kSkillSuffix.size(), kSkillSuffix) != 0) {
                continue;
            }
            auto skill = ReadSkill(child.uri, options);
            if (skill.diagnostics.empty()) {
                result.skills.push_back(std::move(skill));
            } else {
                for (auto& diagnostic : skill.diagnostics)
                    result.diagnostics.push_back(std::move(diagnostic));
            }
        }
        if (!directory.next_cursor || directory.next_cursor->empty())
            return result;
        cursor = std::move(directory.next_cursor);
    }
    throw McpError(McpErrorCode::ProtocolViolation,
        "skill directory pagination did not converge within " +
        std::to_string(kMaxListPages) + " pages");
}

GetTaskResult McpClient::CallToolAsTask(
    std::string_view name,
    std::optional<JsonValue> arguments,
    const RequestOptions& options)
{
    CallToolRequestParams params;
    params.name = std::string(name);
    params.arguments = std::move(arguments);

    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;
    auto progress_key = AttachProgressCallback(options, meta);
    std::optional<ScopedProgressCleanup> progress_cleanup;
    if (progress_key) {
        progress_cleanup.emplace([this, key = *progress_key] {
            DetachProgressCallback(key);
        });
    }

    JsonValue req_json(JsonValue::object_tag);
    req_json[detail::kName] = JsonValue(params.name);
    req_json["arguments"] = params.arguments.value_or(JsonValue(JsonValue::object_tag));

    auto round_timeout = options_.input_required_config
        ? options_.input_required_config->round_timeout
        : kTaskRequestTimeout;
    auto result_json = SendRequestWithMrtr(
        methods::kCallTool, std::move(req_json), meta, round_timeout);

    auto* result_type = result_json.Find(detail::kResultType);
    if (result_type && result_type->IsString() &&
        result_type->GetString() == "task") {
        if (!DeclaresTasksExtension(options_) &&
            IsModernProtocolVersion(GetNegotiatedProtocolVersion())) {
            throw McpError(McpErrorCode::HandlerError,
                "received task result without declaring tasks extension io.modelcontextprotocol/tasks");
        }
        auto created = DeserializeCreateTaskResult(result_json);
        if (created.task_id.empty() || created.status.empty()) {
            throw McpError(McpErrorCode::InvalidParams,
                "task result missing valid taskId/status");
        }
        GetTaskResult handle;
        handle.task_id = std::move(created.task_id);
        handle.status = std::move(created.status);
        return handle;
    }

    (void)DeserializeCallToolResult(result_json);
    GetTaskResult degraded;
    degraded.task_id = "<none>";
    degraded.status = "completed";
    degraded.result = std::move(result_json);
    return degraded;
}

GetTaskResult McpClient::GetTask(std::string_view task_id) {
    GetTaskRequestParams params;
    params.task_id = std::string(task_id);
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto result = DoSendRequest(*handler_, methods::kGetTask,
        SerializeGetTaskRequestParams(params), meta, kTaskRequestTimeout);
    return DeserializeGetTaskResult(result);
}

UpdateTaskResult McpClient::UpdateTask(
    std::string_view task_id,
    std::optional<JsonValue> result,
    std::optional<JsonValue> input_responses)
{
    if (!options_.enable_tasks_extension) {
        throw McpError(McpErrorCode::MethodNotFound, "tasks extension is disabled");
    }
    UpdateTaskRequestParams params;
    params.task_id = std::string(task_id);
    params.result = std::move(result);
    params.input_responses = std::move(input_responses);
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto res = DoSendRequest(*handler_, methods::kUpdateTask,
        SerializeUpdateTaskRequestParams(params), meta, kTaskRequestTimeout);
    return DeserializeEmptyResult(res);
}

CancelTaskResult McpClient::CancelTask(
    std::string_view task_id,
    std::optional<std::string> reason)
{
    CancelTaskRequestParams params;
    params.task_id = std::string(task_id);
    params.reason = std::move(reason);
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto result = DoSendRequest(*handler_, methods::kCancelTask,
        SerializeCancelTaskRequestParams(params), meta, kTaskRequestTimeout);
    return DeserializeEmptyResult(result);
}

GetTaskResult McpClient::PollTaskToCompletion(
    const std::string& task_id,
    std::chrono::milliseconds poll_interval,
    std::chrono::seconds timeout)
{
    if (!options_.enable_tasks_extension) {
        throw McpError(McpErrorCode::MethodNotFound, "tasks extension is disabled");
    }
    auto deadline = std::chrono::steady_clock::now() + timeout;
    auto interval = poll_interval;

    while (std::chrono::steady_clock::now() < deadline) {
        auto task = GetTask(task_id);

        if (task.status == "completed" ||
            task.status == "failed" ||
            task.status == "cancelled")
        {
            return task;
        }

        if (task.poll_interval_ms && *task.poll_interval_ms > 0) {
            auto server_interval = std::chrono::milliseconds(*task.poll_interval_ms);
            interval = server_interval < kMaxServerPollInterval
                ? server_interval : kMaxServerPollInterval;
        }

        if (std::chrono::steady_clock::now() + interval >= deadline) {
            break;
        }

        std::this_thread::sleep_for(interval);
    }

    throw McpError(McpErrorCode::InternalError,
        "Task polling timed out for task: " + task_id);
}

CompleteResult McpClient::Complete(const CompleteRequestParams& params) {
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    auto result = DoSendRequest(*handler_, methods::kComplete,
        SerializeCompleteRequestParams(params), meta, kDefaultRequestTimeout);
    return DeserializeCompleteResult(result);
}

EmptyResult McpClient::Ping() {
    RequestMeta ping_meta;
    ping_meta.protocol_version = CurrentNegotiation()->negotiated_version;
    auto result = DoSendRequest(*handler_, methods::kPing,
        JsonValue(JsonValue::object_tag), ping_meta, kPingTimeout);
    (void)result;
    return EmptyResult{};
}

DiscoverResult McpClient::Discover() {
    auto result = DoSendRequest(*handler_, methods::kDiscover,
        JsonValue(JsonValue::object_tag), RequestMeta{}, kDefaultRequestTimeout);
    return DeserializeDiscoverResult(result);
}

static bool HasExplicitRequestMeta(const RequestMeta& meta) {
    return meta.progress_token || meta.client_info || meta.client_capabilities ||
           meta.log_level || meta.extensions || meta.traceparent ||
           meta.tracestate || meta.baggage ||
           meta.protocol_version != std::string(kLatestProtocolVersion);
}

RequestHandle McpClient::SendRequest(
    std::string_view method,
    JsonValue params,
    const RequestOptions& options)
{
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options.meta) meta.extensions = options.meta;
    auto progress_key = AttachProgressCallback(options, meta);

    auto promise = std::make_shared<std::promise<RequestOutcome>>();
    auto future = promise->get_future();
    auto cancellation = std::make_shared<CancelSubscription>();

    const RequestId request_id = handler_->SendRequestWithOutcome(
        method, std::move(params), meta, options.timeout,
        [this, promise, progress_key, cancellation](RequestOutcome outcome) {
            if (progress_key) DetachProgressCallback(*progress_key);
            cancellation->Complete();
            promise->set_value(std::move(outcome));
        },
        options.cancel_on_timeout);

    std::weak_ptr<McpSessionHandler> weak_handler = handler_;
    cancellation->Attach(options.cancel_token,
        [weak_handler, request_id](std::string_view reason) {
            if (auto handler = weak_handler.lock()) {
                handler->CancelRequest(request_id, reason);
            }
        });

    return RequestHandle{
        request_id,
        std::move(future),
        [weak_handler, request_id](std::string_view reason) {
            if (auto handler = weak_handler.lock()) {
                handler->CancelRequest(request_id, reason);
            }
        }};
}

std::future<JsonValue> McpClient::SendRequest(
    std::string_view method,
    JsonValue params,
    const RequestMeta& meta,
    std::chrono::milliseconds timeout)
{
    return SendRequestRaw(method, std::move(params), meta, timeout);
}

std::future<JsonValue> McpClient::SendRequestRaw(
    std::string_view method,
    JsonValue params,
    const RequestMeta& meta,
    std::chrono::milliseconds timeout)
{
    auto effective_meta = HasExplicitRequestMeta(meta)
        ? meta
        : BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    if (options_.middleware_chain && options_.middleware_chain->Size() > 0) {
        JsonRpcRequest outgoing;
        outgoing.method = std::string(method);
        outgoing.params = params;
        outgoing.meta = SerializeRequestMeta(effective_meta);
        const auto result = options_.middleware_chain->Run(
            ext::MiddlewareContext::FromMessage(outgoing, {},
                CurrentNegotiation()->negotiated_version));
        const auto* edited = AsRequest(result.message);
        if (!edited) {
            throw McpError(McpErrorCode::HandlerError,
                "client middleware replaced the outgoing request");
        }
        if (edited->meta && edited->meta->Dump() != outgoing.meta->Dump()) {
            effective_meta = DeserializeRequestMeta(*edited->meta);
        }
        params = edited->params.value_or(JsonValue(JsonValue::object_tag));
    }
    return handler_->SendRequest(method, std::move(params), effective_meta, timeout);
}

void McpClient::SendNotification(std::string_view method, JsonValue params) {
    handler_->SendNotification(method, std::move(params));
}

void McpClient::CancelRequest(const RequestId& id, std::string_view reason) {
    handler_->CancelRequest(id, reason);
}

void McpClient::SetLoggingLevel(LoggingLevel level) {
    if (IsModernProtocolVersion(CurrentNegotiation()->negotiated_version)) {
        throw McpError(McpErrorCode::ProtocolViolation,
            "logging/setLevel is not available in protocol version " +
            CurrentNegotiation()->negotiated_version +
            "; use a per-request logLevel instead");
    }
    SetLevelRequestParams params;
    params.level = level;
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    (void)DoSendRequest(*handler_, methods::kSetLoggingLevel,
        SerializeSetLevelRequestParams(params), meta, kDefaultRequestTimeout);
}

void McpClient::SubscribeAsync(const SubscriptionsListenRequestParams& params) {
    auto meta = BuildClientMeta(options_, CurrentNegotiation()->negotiated_version);
    std::string subscription_id;
    if (params.meta && params.meta->extensions) {
        if (auto* v = params.meta->extensions->Find(detail::kMetaSubscriptionIdKey);
            v && v->IsString()) {
            subscription_id = v->GetString();
        }
    }
    if (subscription_id.empty()) {
        subscription_id = GenerateSubscriptionId();
    }
    if (!meta.extensions) {
        meta.extensions = JsonValue(JsonValue::object_tag);
    }
    (*meta.extensions)[detail::kMetaSubscriptionIdKey] =
        JsonValue(subscription_id);

    {
        std::lock_guard<std::mutex> lk(ack_mutex_);
        pending_ack_id_ = subscription_id;
    }

    std::future<JsonValue> future;
    try {
        future = handler_->SendRequest(methods::kSubscribe,
            SerializeSubscriptionsListenRequestParams(params),
            std::move(meta), kDefaultRequestTimeout);
    } catch (...) {
        std::lock_guard<std::mutex> lk(ack_mutex_);
        pending_ack_id_.reset();
        throw;
    }

    const auto deadline =
        std::chrono::steady_clock::now() + kSubscriptionAckTimeout;
    std::unique_lock<std::mutex> lk(ack_mutex_);
    while (true) {
        if (future.wait_for(std::chrono::milliseconds(0)) ==
            std::future_status::ready) {
            pending_ack_id_.reset();
            lk.unlock();
            auto response = future.get();
            auto error = ExtractProtocolError(response);
            if (error.is_error) {
                throw McpError(error.code, std::move(error.message));
            }
            return;
        }
        if (!pending_ack_id_) return;
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            pending_ack_id_.reset();
            throw McpError(McpErrorCode::InternalError,
                "subscriptions/listen: acknowledged frame not received within " +
                std::to_string(kSubscriptionAckTimeout.count()) + "ms");
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
        ack_cv_.wait_for(lk,
            std::min(remaining, kSubscriptionAckPollInterval),
            [this] { return !pending_ack_id_; });
    }
}

void McpClient::SendRootsListChanged() {
    static constexpr std::string_view kMinVersion = "2025-06-18";
    const std::string_view negotiated = CurrentNegotiation()->negotiated_version;
    if (IsModernProtocolVersion(negotiated)) {
        throw McpError(McpErrorCode::ProtocolViolation,
            "notifications/roots/list_changed was removed in protocol version " +
            std::string(kLatestProtocolVersion) + ", negotiated: " +
            std::string(negotiated));
    }
    std::optional<size_t> negotiated_index;
    std::optional<size_t> min_index;
    size_t i = 0;
    for (std::string_view v : kProtocolVersions) {
        if (v == negotiated) negotiated_index = i;
        if (v == kMinVersion) min_index = i;
        ++i;
    }
    if (!negotiated_index || !min_index || *negotiated_index < *min_index) {
        throw McpError(McpErrorCode::ProtocolViolation,
            "notifications/roots/list_changed requires protocol version >= " +
            std::string(kMinVersion) + ", negotiated: " +
            std::string(negotiated));
    }
    handler_->SendNotification(notifications::kRootsListChanged, {});
}

void McpClient::RequireEventsExtension() const {
    if (!events_extension_) {
        throw McpError(McpErrorCode::HandlerError, "events extension is not enabled");
    }
    if (!IsModernProtocol()) {
        throw McpError(McpErrorCode::ProtocolViolation,
            "events extension requires protocol version " +
            std::string(kModernProtocolVersion));
    }
}

std::shared_ptr<ext::events::EventsClientExtension> McpClient::GetEventsExtension() const {
    return events_extension_;
}

std::shared_ptr<ext::ExtensionRegistry> McpClient::GetExtensionRegistry() const {
    return options_.extension_registry;
}

JsonValue McpClient::ListEvents(const JsonValue& params) {
    RequireEventsExtension();
    JsonValue request_params = params.IsObject() ? params : JsonValue(JsonValue::object_tag);
    return SendRequest(std::string(ext::events::kEventsList),
        std::move(request_params)).get();
}

std::vector<JsonValue> McpClient::PollEvents(
    std::string_view name, const JsonValue& arguments) {
    RequireEventsExtension();
    JsonValue params = events_extension_->BuildPollParams(name, arguments);
    if (const auto cursor = events_extension_->CursorFor(name, arguments)) {
        params["cursor"] = JsonValue(*cursor);
    }
    JsonValue result = SendRequest(std::string(ext::events::kEventsPoll),
        std::move(params)).get();
    return events_extension_->ApplyPollResult(name, arguments, result);
}

OAuthRecoveryOutcome McpClient::RecoverAuthChallenge(
    int status_code, std::string_view www_authenticate) {
    if (!options_.oauth_flow_client) {
        throw McpError(McpErrorCode::HandlerError, "oauth flow client is not configured");
    }
    return options_.oauth_flow_client->RecoverFromChallenge(status_code, www_authenticate);
}

std::function<std::string(std::string_view)> McpClient::MakeAuthChallengeHandler() {
    return [this](std::string_view www_authenticate) -> std::string {
        try {
            std::string lower;
            lower.reserve(www_authenticate.size());
            for (char c : www_authenticate) {
                lower.push_back(c >= 'A' && c <= 'Z'
                    ? static_cast<char>(c - 'A' + 'a') : c);
            }
            const int status_code =
                lower.find("insufficient_scope") != std::string::npos ? 403 : 401;
            const auto outcome = RecoverAuthChallenge(status_code, www_authenticate);
            if (outcome.action == OAuthRecoveryAction::Rejected ||
                outcome.action == OAuthRecoveryAction::Failed) {
                return {};
            }
            auto header = options_.oauth_flow_client->GetAuthorizationHeader();
            if (!header.empty()) return header;
            return outcome.access_token.empty() ? std::string{}
                : "Bearer " + outcome.access_token;
        } catch (...) {
            return {};
        }
    };
}

} // namespace mcp
