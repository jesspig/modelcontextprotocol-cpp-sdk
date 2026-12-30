#include <mcp/ext/EventsServer.hpp>

#include <mcp/McpError.hpp>
#include <mcp/detail/Base64Url.hpp>
#include <mcp/detail/sha256.hpp>
#include <mcp/ext/DPoP.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <utility>

namespace mcp {
namespace ext {
namespace events {

namespace {

[[noreturn]] void ThrowEventError(int32_t code, std::string message,
                                  std::optional<JsonValue> data = std::nullopt) {
    throw McpError(static_cast<McpErrorCode>(code), std::move(message), std::move(data));
}

JsonValue MakeObject() {
    return JsonValue(JsonValue::object_tag);
}

JsonValue MakeArray() {
    return JsonValue(JsonValue::array_tag);
}

JsonValue MakeMeta(const RequestId& id) {
    JsonValue meta = MakeObject();
    if (const auto* numeric = std::get_if<int64_t>(&id)) {
        meta[kSubscriptionIdMetaKey] = JsonValue(*numeric);
    } else {
        meta[kSubscriptionIdMetaKey] = JsonValue(std::get<std::string>(id));
    }
    return meta;
}

int64_t NowMilliseconds() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::optional<int64_t> ParseIso8601Ms(std::string_view text) {
    if (text.size() != 20 || text[19] != 'Z') return std::nullopt;
    auto digits = [&](size_t pos, size_t len) -> std::optional<int> {
        int value = 0;
        for (size_t i = 0; i < len; ++i) {
            char c = text[pos + i];
            if (c < '0' || c > '9') return std::nullopt;
            value = value * 10 + (c - '0');
        }
        return value;
    };
    auto year = digits(0, 4);
    auto month = digits(5, 2);
    auto day = digits(8, 2);
    auto hour = digits(11, 2);
    auto minute = digits(14, 2);
    auto second = digits(17, 2);
    if (!year || !month || !day || !hour || !minute || !second) return std::nullopt;
    std::tm utc{};
    utc.tm_year = *year - 1900;
    utc.tm_mon = *month - 1;
    utc.tm_mday = *day;
    utc.tm_hour = *hour;
    utc.tm_min = *minute;
    utc.tm_sec = *second;
#if defined(_WIN32)
    std::time_t seconds = _mkgmtime(&utc);
#else
    std::time_t seconds = timegm(&utc);
#endif
    if (seconds == static_cast<std::time_t>(-1)) return std::nullopt;
    return static_cast<int64_t>(seconds) * 1000;
}

std::string FormatIso8601(int64_t ms) {
    std::time_t seconds = static_cast<std::time_t>(ms / 1000);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    std::ostringstream out;
    out << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return out.str();
}

std::string HexOf(const std::array<uint8_t, 32>& bytes, size_t count) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(count * 2);
    for (size_t i = 0; i < count; ++i) {
        out.push_back(kHex[bytes[i] >> 4]);
        out.push_back(kHex[bytes[i] & 0x0f]);
    }
    return out;
}

const JsonValue& RequireObject(const JsonValue& value, std::string_view what) {
    if (!value.IsObject()) {
        ThrowEventError(-32602, std::string(what) + " must be an object");
    }
    return value;
}

const JsonValue* OptionalField(const JsonValue& params, std::string_view key) {
    const JsonValue* value = params.Find(key);
    if (value == nullptr || value->IsNull()) return nullptr;
    return value;
}

std::string RequireString(const JsonValue& params, std::string_view key) {
    const JsonValue* value = params.Find(key);
    if (value == nullptr || !value->IsString() || value->GetString().empty()) {
        ThrowEventError(-32602, std::string("invalid or missing ") + std::string(key));
    }
    return value->GetString();
}

int64_t RequirePositiveInt(const JsonValue& params, std::string_view key, int64_t ceiling) {
    const JsonValue* value = OptionalField(params, key);
    if (value == nullptr) return 0;
    if (!value->IsInt() || value->GetInt() <= 0 || value->GetInt() > ceiling) {
        ThrowEventError(-32602, std::string("invalid ") + std::string(key));
    }
    return value->GetInt();
}

int64_t RequireNonNegativeInt(const JsonValue& params, std::string_view key, int64_t ceiling) {
    const JsonValue* value = OptionalField(params, key);
    if (value == nullptr) return 0;
    if (!value->IsInt() || value->GetInt() < 0 || value->GetInt() > ceiling) {
        ThrowEventError(-32602, std::string("invalid ") + std::string(key));
    }
    return value->GetInt();
}

bool ValidEventName(std::string_view name) {
    if (name.empty() || name.size() > kMaxNameBytes) return false;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

std::string DecodeNonce8() {
    auto raw = detail::Base64UrlDecode(dpop::GenerateNonce(8));
    return raw ? *raw : std::string(8, '\0');
}

std::string AppendUInt64(std::string raw, uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        raw.push_back(static_cast<char>((value >> shift) & 0xff));
    }
    return raw;
}

std::optional<uint64_t> ReadUInt64(std::string_view raw) {
    if (raw.size() != 8) return std::nullopt;
    uint64_t value = 0;
    for (char c : raw) {
        value = (value << 8) | static_cast<uint8_t>(c);
    }
    return value;
}

void ValidateSchemaValue(const JsonValue& schema, const JsonValue& value) {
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
        ThrowEventError(-32602, "argument does not match inputSchema type: " + expected);
    }
    if (expected == "object" && value.IsObject()) {
        const JsonValue* properties = schema.Find("properties");
        if (properties != nullptr && properties->IsObject()) {
            for (const auto& [key, entry] : value.GetObject()) {
                const JsonValue* property = properties->Find(key);
                if (property != nullptr && property->IsObject()) {
                    ValidateSchemaValue(*property, entry);
                }
            }
        }
    }
}

JsonValue SerializeDescriptor(const EventTypeDescriptor& descriptor) {
    JsonValue out = MakeObject();
    out["name"] = JsonValue(descriptor.name);
    if (descriptor.description) {
        out["description"] = JsonValue(*descriptor.description);
    }
    JsonValue delivery = MakeArray();
    for (const auto& mode : descriptor.delivery) {
        delivery.PushBack(JsonValue(mode));
    }
    out["delivery"] = std::move(delivery);
    out["inputSchema"] = descriptor.input_schema;
    out["payloadSchema"] = descriptor.payload_schema;
    if (descriptor.meta) out["_meta"] = *descriptor.meta;
    return out;
}


bool ArgumentsMatch(const JsonValue& arguments, const JsonValue& data) {
    if (arguments.IsNull() || !arguments.IsObject()) return true;
    if (!data.IsObject()) return false;
    for (const auto& [key, value] : arguments.GetObject()) {
        const JsonValue* actual = data.Find(key);
        if (!actual || actual->Dump() != value.Dump()) return false;
    }
    return true;
}

} // namespace

InMemoryEventStore::InMemoryEventStore(size_t capacity)
    : capacity_(capacity == 0 ? 1 : capacity) {}

uint64_t InMemoryEventStore::Append(std::string_view name, JsonValue data,
                                    std::optional<std::string> event_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t sequence = next_sequence_++;
    StoredEvent event;
    event.sequence = sequence;
    event.occurrence.event_id = event_id ? *event_id : dpop::GenerateNonce(16);
    event.occurrence.name = std::string(name);
    event.occurrence.timestamp = FormatIso8601(NowMilliseconds());
    event.occurrence.data = std::move(data);
    events_.push_back(std::move(event));
    while (events_.size() > capacity_) {
        events_.pop_front();
    }
    return sequence;
}

std::vector<StoredEvent> InMemoryEventStore::EventsAfter(uint64_t after_seq,
                                                         size_t limit) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<StoredEvent> result;
    for (const auto& event : events_) {
        if (event.sequence > after_seq) {
            result.push_back(event);
            if (result.size() >= limit) break;
        }
    }
    return result;
}

uint64_t InMemoryEventStore::OldestSequence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return events_.empty() ? next_sequence_ : events_.front().sequence;
}

uint64_t InMemoryEventStore::CurrentSequence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return next_sequence_ - 1;
}

EventsServer::EventsServer(EventsOptions options, std::shared_ptr<IEventStore> store)
    : options_(std::move(options))
    , store_(store ? std::move(store)
                   : std::make_shared<InMemoryEventStore>(options_.max_buffered_events))
    , cursor_nonce_(DecodeNonce8()) {}

void EventsServer::RegisterEventType(EventTypeDescriptor descriptor) {
    if (!ValidEventName(descriptor.name)) {
        ThrowEventError(-32602, "invalid event type name");
    }
    if (descriptor.delivery.empty() || descriptor.delivery.size() > 3) {
        ThrowEventError(-32602, "event type delivery must be a non-empty subset");
    }
    for (const auto& mode : descriptor.delivery) {
        if (mode != "poll" && mode != "push" && mode != "webhook") {
            ThrowEventError(-32602, "unknown delivery mode: " + mode);
        }
    }
    if (!descriptor.input_schema.IsObject() || !descriptor.payload_schema.IsObject()) {
        ThrowEventError(-32602, "event type schemas must be objects");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (event_types_.size() >= kMaxEventTypes && event_types_.count(descriptor.name) == 0) {
        ThrowEventError(-32602, "event type limit reached");
    }
    event_types_[descriptor.name] = std::move(descriptor);
}

std::optional<JsonValue> EventsServer::CapabilitySettings() const {
    if (!options_.enabled) return std::nullopt;
    JsonValue settings = MakeObject();
    settings["listChanged"] = JsonValue(options_.list_changed);
    settings["argumentsFiltering"] = JsonValue(options_.filter_arguments.value_or(false));
    return settings;
}

std::vector<std::string> EventsServer::SupportedMethods() const {
    return {
        std::string(kEventsList),
        std::string(kEventsPoll),
        std::string(kEventsStream),
        std::string(kEventsSubscribe),
        std::string(kEventsUnsubscribe),
    };
}

const EventTypeDescriptor& EventsServer::RequireEventType(std::string_view name,
                                                          std::string_view mode) const {
    if (!options_.enabled) {
        ThrowEventError(static_cast<int32_t>(McpErrorCode::MethodNotFound),
            "events extension is not enabled");
    }
    auto it = event_types_.find(std::string(name));
    if (it == event_types_.end()) {
        JsonValue data = MakeObject();
        data["kind"] = JsonValue("event");
        ThrowEventError(kNotFound, "unknown event type", std::move(data));
    }
    if (std::find(it->second.delivery.begin(), it->second.delivery.end(),
                  std::string(mode)) == it->second.delivery.end()) {
        JsonValue data = MakeObject();
        data["feature"] = JsonValue("deliveryMode");
        data["value"] = JsonValue(std::string(mode));
        ThrowEventError(kUnsupported, "delivery mode not supported", std::move(data));
    }
    return it->second;
}

JsonValue EventsServer::ValidateArguments(const EventTypeDescriptor& descriptor,
                                          const JsonValue& arguments) const {
    const std::string canonical = arguments.Dump();
    if (canonical.size() > kMaxArgumentsBytes) {
        ThrowEventError(-32602, "arguments exceed size limit");
    }
    const JsonValue* schema = descriptor.input_schema.Find("properties");
    if (schema != nullptr && schema->IsObject()) {
        for (const auto& [key, property] : arguments.GetObject()) {
            const JsonValue* prop_schema = schema->Find(key);
            if (prop_schema != nullptr && prop_schema->IsObject()) {
                ValidateSchemaValue(*prop_schema, property);
            }
        }
    }
    const JsonValue* required = descriptor.input_schema.Find("required");
    if (required != nullptr && required->IsArray()) {
        for (const auto& item : required->GetArray()) {
            if (item.IsString() && arguments.Find(item.GetString()) == nullptr) {
                ThrowEventError(-32602, "missing required argument: " + item.GetString());
            }
        }
    }
    return JsonValue(canonical);
}

std::string EventsServer::MakeCursor(uint64_t sequence) const {
    return "ev_" + detail::Base64UrlEncode(AppendUInt64(cursor_nonce_, sequence));
}

std::optional<uint64_t> EventsServer::ParseCursor(std::string_view cursor) const {
    if (cursor.size() != 3 + 22) return std::nullopt;
    if (cursor.substr(0, 3) != "ev_") return std::nullopt;
    auto raw = detail::Base64UrlDecode(cursor.substr(3));
    if (!raw || raw->size() != 16) return std::nullopt;
    if (raw->compare(0, cursor_nonce_.size(), cursor_nonce_) != 0) return std::nullopt;
    return ReadUInt64(std::string_view(*raw).substr(8));
}

std::string EventsServer::SubscriptionKey(std::string_view principal,
                                          std::string_view url,
                                          std::string_view name,
                                          std::string_view arguments_canonical) const {
    std::string payload;
    auto append = [&](std::string_view part) {
        payload += std::to_string(part.size());
        payload.push_back(':');
        payload.append(part);
    };
    append(principal);
    append(url);
    append(name);
    append(arguments_canonical);
    detail::Sha256 hash;
    hash.Update(payload);
    return "sub_" + HexOf(hash.Final(), 16);
}

JsonValue EventsServer::ListEvents(const JsonRpcRequest& req) const {
    size_t offset = 0;
    size_t limit = 50;
    const JsonValue params = req.params.value_or(JsonValue(JsonValue::object_tag));
    if (const JsonValue* cursor = OptionalField(params, "cursor")) {
        if (!cursor->IsString() || cursor->GetString().size() != 3 + 22 ||
            cursor->GetString().compare(0, 3, "pg_") != 0) {
            ThrowEventError(-32602, "invalid list cursor");
        }
        auto raw = detail::Base64UrlDecode(std::string_view(cursor->GetString()).substr(3));
        auto parsed = raw ? ReadUInt64(std::string_view(*raw).substr(8)) : std::nullopt;
        if (!parsed || raw->compare(0, cursor_nonce_.size(), cursor_nonce_) != 0) {
            ThrowEventError(-32602, "invalid list cursor");
        }
        offset = static_cast<size_t>(*parsed);
    }
    if (const JsonValue* value = OptionalField(params, "limit")) {
        if (!value->IsInt() || value->GetInt() <= 0 ||
            static_cast<size_t>(value->GetInt()) > kMaxEventsPerPage) {
            ThrowEventError(-32602, "invalid limit");
        }
        limit = static_cast<size_t>(value->GetInt());
    }
    JsonValue events = MakeArray();
    size_t total = 0;
    for (const auto& [name, descriptor] : event_types_) {
        if (total >= offset && events.GetArray().size() < limit) {
            events.PushBack(SerializeDescriptor(descriptor));
        }
        ++total;
    }
    JsonValue result = MakeObject();
    result["resultType"] = JsonValue("complete");
    result["events"] = std::move(events);
    if (offset + limit < total) {
        result["nextCursor"] = JsonValue(
            "pg_" + detail::Base64UrlEncode(AppendUInt64(cursor_nonce_, offset + limit)));
    }
    return result;
}

JsonValue EventsServer::PollEvents(const JsonRpcRequest& req, int64_t now_ms) {
    const JsonValue owned_params = req.params.value_or(JsonValue(JsonValue::object_tag));
    const JsonValue& params = RequireObject(owned_params, "params");
    const std::string name = RequireString(params, "name");
    const EventTypeDescriptor& descriptor = RequireEventType(name, "poll");
    JsonValue arguments = MakeObject();
    if (const JsonValue* provided = OptionalField(params, "arguments")) {
        arguments = *provided;
        RequireObject(arguments, "arguments");
    }
    (void)ValidateArguments(descriptor, arguments);
    const int64_t max_events = RequirePositiveInt(params, "maxEvents",
        static_cast<int64_t>(options_.max_events_per_page));
    const int64_t max_age_ms = RequireNonNegativeInt(params, "maxAgeMs", kMaxTtlMs);
    const size_t limit = max_events > 0
        ? static_cast<size_t>(max_events) : options_.max_events_per_page;

    uint64_t after_seq = store_->CurrentSequence();
    bool truncated = false;
    if (const JsonValue* cursor = OptionalField(params, "cursor")) {
        if (!cursor->IsString()) {
            ThrowEventError(-32602, "invalid cursor");
        }
        auto parsed = ParseCursor(cursor->GetString());
        if (!parsed) ThrowEventError(-32602, "invalid cursor");
        after_seq = *parsed;
        const uint64_t oldest = store_->OldestSequence();
        if (after_seq + 1 < oldest) {
            after_seq = oldest - 1;
            truncated = true;
        }
    }

    JsonValue events = MakeArray();
    bool has_more = false;
    uint64_t last_seq = after_seq;
    if (!OptionalField(params, "cursor")) {
        last_seq = store_->CurrentSequence();
    } else {
        auto stored = store_->EventsAfter(after_seq, limit + 1);
        has_more = stored.size() > limit;
        if (has_more) stored.resize(limit);
        const int64_t floor_ms = max_age_ms > 0 ? now_ms - max_age_ms : 0;
        for (const auto& item : stored) {
            last_seq = item.sequence;
            if (options_.filter_arguments.value_or(false) &&
                !ArgumentsMatch(arguments, item.occurrence.data)) continue;
            if (floor_ms > 0) {
                auto event_ms = ParseIso8601Ms(item.occurrence.timestamp);
                if (!event_ms || *event_ms < floor_ms) {
                    truncated = true;
                    continue;
                }
            }
            JsonValue occurrence = MakeObject();
            occurrence["eventId"] = JsonValue(item.occurrence.event_id);
            occurrence["name"] = JsonValue(item.occurrence.name);
            occurrence["timestamp"] = JsonValue(item.occurrence.timestamp);
            occurrence["data"] = item.occurrence.data;
            if (item.occurrence.meta) occurrence["_meta"] = *item.occurrence.meta;
            events.PushBack(std::move(occurrence));
        }
    }
    JsonValue result = MakeObject();
    result["resultType"] = JsonValue("complete");
    result["events"] = std::move(events);
    result["cursor"] = JsonValue(MakeCursor(last_seq));
    result["truncated"] = JsonValue(truncated);
    result["hasMore"] = JsonValue(has_more);
    result["nextPollMs"] = JsonValue(kDefaultNextPollMs);
    return result;
}

JsonValue EventsServer::HandleRequest(const JsonRpcRequest& req,
                                      std::string_view principal,
                                      std::string_view protocol_version) {
    if (!options_.enabled || protocol_version < "2026-07-28") {
        ThrowEventError(static_cast<int32_t>(McpErrorCode::MethodNotFound),
            "method not found: " + req.method);
    }
    const int64_t now_ms = NowMilliseconds();
    if (req.method == kEventsList) return ListEvents(req);
    if (req.method == kEventsPoll) return PollEvents(req, now_ms);
    if (req.method == kEventsSubscribe) return SubscribeWebhook(req, principal, now_ms);
    if (req.method == kEventsUnsubscribe) return UnsubscribeWebhook(req, principal);
    ThrowEventError(static_cast<int32_t>(McpErrorCode::MethodNotFound),
        "method not found: " + req.method);
}

JsonValue EventsServer::StartStream(const JsonRpcRequest& req,
                                    std::string_view principal,
                                    EventsStreamCallbacks callbacks,
                                    CancelToken cancel_token,
                                    std::string_view protocol_version) {
    if (!options_.enabled || protocol_version < "2026-07-28") {
        ThrowEventError(static_cast<int32_t>(McpErrorCode::MethodNotFound),
            "method not found: " + req.method);
    }
    if (cancel_token.IsCancelled()) {
        JsonValue result = MakeObject();
        result["resultType"] = JsonValue("complete");
        result["_meta"] = MakeMeta(req.id);
        return result;
    }
    (void)principal;
    const JsonValue owned_params = req.params.value_or(JsonValue(JsonValue::object_tag));
    const JsonValue& params = RequireObject(owned_params, "params");
    const std::string name = RequireString(params, "name");
    const EventTypeDescriptor& descriptor = RequireEventType(name, "push");
    JsonValue arguments = MakeObject();
    if (const JsonValue* provided = OptionalField(params, "arguments")) {
        arguments = *provided;
        RequireObject(arguments, "arguments");
    }
    const std::string canonical_arguments = ValidateArguments(descriptor, arguments).GetString();
    (void)RequireNonNegativeInt(params, "maxAgeMs", kMaxTtlMs);
    int64_t heartbeat_ms = options_.default_heartbeat_ms;
    if (const JsonValue* suggested = OptionalField(params, "heartbeatMs")) {
        if (!suggested->IsInt() || suggested->GetInt() <= 0) {
            ThrowEventError(-32602, "invalid heartbeatMs");
        }
        heartbeat_ms = std::clamp<int64_t>(suggested->GetInt(),
            kMinHeartbeatMs, kMaxHeartbeatMs);
    }

    uint64_t after_seq = store_->CurrentSequence();
    bool truncated = false;
    if (const JsonValue* cursor = OptionalField(params, "cursor")) {
        if (!cursor->IsString()) ThrowEventError(-32602, "invalid cursor");
        auto parsed = ParseCursor(cursor->GetString());
        if (!parsed) ThrowEventError(-32602, "invalid cursor");
        after_seq = *parsed;
        const uint64_t oldest = store_->OldestSequence();
        if (after_seq + 1 < oldest) {
            after_seq = oldest - 1;
            truncated = true;
        }
    }

    auto send_notification = callbacks.send_notification;
    std::string key;
    JsonValue active;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (streams_.size() >= options_.max_subscriptions) {
            JsonValue data = MakeObject();
            data["limit"] = JsonValue("streams");
            data["max"] = JsonValue(static_cast<int64_t>(options_.max_subscriptions));
            ThrowEventError(kResourceExhausted, "stream limit reached", std::move(data));
        }
        key = "stream_" + std::to_string(next_stream_id_++);
        StreamState state;
        state.subscription_id = req.id;
        state.name = name;
        state.arguments_canonical = canonical_arguments;
        state.callbacks = std::move(callbacks);
        state.cancel_token = cancel_token;
        streams_.emplace(key, std::move(state));
        JsonValue active_params = MakeObject();
        active_params["cursor"] = JsonValue(MakeCursor(after_seq));
        active_params["truncated"] = JsonValue(truncated);
        active_params["heartbeatMs"] = JsonValue(heartbeat_ms);
        active_params["_meta"] = MakeMeta(req.id);
        active = MakeObject();
        active["jsonrpc"] = JsonValue("2.0");
        active["method"] = JsonValue(std::string(kNotificationActive));
        active["params"] = std::move(active_params);
    }
    cancel_token.AddCancelHandler([this, key](std::string_view) {
        std::lock_guard<std::mutex> guard(mutex_);
        streams_.erase(key);
    });
    if (send_notification) send_notification(active);

    JsonValue result = MakeObject();
    result["resultType"] = JsonValue("complete");
    result["_meta"] = MakeMeta(req.id);
    return result;
}

std::string EventsServer::Emit(std::string_view name, JsonValue data,
                               std::optional<std::string_view> event_id) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (event_types_.count(std::string(name)) == 0) {
            JsonValue data = MakeObject();
            data["kind"] = JsonValue("event");
            ThrowEventError(kNotFound, "unknown event type", std::move(data));
        }
    }
    const std::string body = data.Dump();
    if (body.size() > kMaxDataBytes) {
        ThrowEventError(-32602, "event data exceeds size limit");
    }
    const std::string identifier = event_id ? std::string(*event_id) : dpop::GenerateNonce(16);
    const uint64_t sequence = store_->Append(name, std::move(data), identifier);
    std::vector<StoredEvent> stored = store_->EventsAfter(sequence - 1, 1);
    if (!stored.empty()) {
        DeliverToStreams(stored.front().occurrence, sequence);
    }
    return identifier;
}

void EventsServer::DeliverToStreams(const EventOccurrence& occurrence, uint64_t sequence) {
    struct DropAction {
        EventsStreamCallbacks callbacks;
        CancelToken cancel;
        JsonValue notification;
    };
    std::vector<DropAction> drops;
    std::vector<std::string> drop_keys;
    std::vector<std::string> ready_keys;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [key, stream] : streams_) {
            if (stream.cancel_token.IsCancelled() || stream.name != occurrence.name) {
                continue;
            }
            if (options_.filter_arguments.value_or(false)) {
                JsonValue stream_arguments;
                try {
                    stream_arguments = JsonValue::Parse(stream.arguments_canonical);
                } catch (...) {
                    continue;
                }
                if (!ArgumentsMatch(stream_arguments, occurrence.data)) continue;
            }
            if (stream.pending.size() >= options_.max_stream_queue) {
                JsonValue error = MakeObject();
                error["code"] = JsonValue(kResourceExhausted);
                error["message"] = JsonValue("stream queue exhausted");
                JsonValue params = MakeObject();
                params["error"] = std::move(error);
                params["_meta"] = MakeMeta(stream.subscription_id);
                JsonValue terminated = MakeObject();
                terminated["jsonrpc"] = JsonValue("2.0");
                terminated["method"] = JsonValue(std::string(kNotificationTerminated));
                terminated["params"] = std::move(params);
                drops.push_back(DropAction{stream.callbacks, stream.cancel_token,
                                           std::move(terminated)});
                drop_keys.push_back(key);
                continue;
            }
            JsonValue params = MakeObject();
            params["eventId"] = JsonValue(occurrence.event_id);
            params["name"] = JsonValue(occurrence.name);
            params["timestamp"] = JsonValue(occurrence.timestamp);
            params["data"] = occurrence.data;
            params["cursor"] = JsonValue(MakeCursor(sequence));
            params["_meta"] = MakeMeta(stream.subscription_id);
            JsonValue notification = MakeObject();
            notification["jsonrpc"] = JsonValue("2.0");
            notification["method"] = JsonValue(std::string(kNotificationEvent));
            notification["params"] = std::move(params);
            stream.pending.push_back(std::move(notification));
            ready_keys.push_back(key);
        }
        for (const auto& key : drop_keys) streams_.erase(key);
    }
    for (auto& drop : drops) {
        if (drop.callbacks.send_notification) {
            (void)drop.callbacks.send_notification(drop.notification);
        }
        drop.cancel.Cancel("stream queue exhausted");
    }
    for (const auto& key : ready_keys) {
        while (true) {
            JsonValue next;
            EventsStreamCallbacks callbacks;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                auto it = streams_.find(key);
                if (it == streams_.end() || it->second.pending.empty()) break;
                next = std::move(it->second.pending.front());
                it->second.pending.pop_front();
                callbacks = it->second.callbacks;
            }
            if (!callbacks.send_notification || callbacks.send_notification(next)) continue;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                auto it = streams_.find(key);
                if (it != streams_.end()) {
                    it->second.pending.push_front(std::move(next));
                }
            }
            break;
        }
    }
}

void EventsServer::SendHeartbeat(const RequestId& subscription_id,
                                 std::optional<std::string> cursor) {
    EventsStreamCallbacks callbacks;
    JsonValue heartbeat;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& [key, stream] : streams_) {
            if (stream.subscription_id != subscription_id) continue;
            JsonValue params = MakeObject();
            params["cursor"] = cursor ? JsonValue(*cursor) : JsonValue(nullptr);
            params["_meta"] = MakeMeta(subscription_id);
            heartbeat = MakeObject();
            heartbeat["jsonrpc"] = JsonValue("2.0");
            heartbeat["method"] = JsonValue(std::string(kNotificationHeartbeat));
            heartbeat["params"] = std::move(params);
            callbacks = stream.callbacks;
            break;
        }
    }
    if (callbacks.send_notification && !heartbeat.IsNull()) {
        callbacks.send_notification(heartbeat);
    }
}

JsonValue EventsServer::SubscribeWebhook(const JsonRpcRequest& req,
                                         std::string_view principal,
                                         int64_t now_ms) {
    if (principal.empty()) {
        JsonValue data = MakeObject();
        data["reason"] = JsonValue("authentication_required");
        ThrowEventError(kForbidden, "authenticated principal required", std::move(data));
    }
    const JsonValue owned_params = req.params.value_or(JsonValue(JsonValue::object_tag));
    const JsonValue& params = RequireObject(owned_params, "params");
    const std::string name = RequireString(params, "name");
    const EventTypeDescriptor& descriptor = RequireEventType(name, "webhook");
    JsonValue arguments = MakeObject();
    if (const JsonValue* provided = OptionalField(params, "arguments")) {
        arguments = *provided;
        RequireObject(arguments, "arguments");
    }
    const std::string canonical_arguments = ValidateArguments(descriptor, arguments).GetString();
    const JsonValue* delivery = params.Find("delivery");
    if (delivery == nullptr || !delivery->IsObject()) {
        ThrowEventError(-32602, "delivery object is required");
    }
    const std::string mode = RequireString(*delivery, "mode");
    if (mode != "webhook") ThrowEventError(-32602, "unsupported delivery mode");
    const std::string url = RequireString(*delivery, "url");
    if (!ValidateCallbackUrl(url, options_.webhook_policy)) {
        ThrowEventError(-32602, "delivery.url must be a valid routable https url");
    }
    const std::string secret = RequireString(*delivery, "secret");
    if (secret.compare(0, 6, "whsec_") != 0) {
        ThrowEventError(-32602, "delivery.secret must start with whsec_");
    }
    auto decoded = detail::Base64UrlDecode(std::string_view(secret).substr(6));
    if (!decoded || decoded->size() < 24 || decoded->size() > 64) {
        ThrowEventError(-32602, "delivery.secret must decode to 24 to 64 bytes");
    }
    int64_t expires_at_ms = 0;
    if (const JsonValue* ttl = OptionalField(params, "ttlMs")) {
        if (ttl->IsInt()) {
            if (ttl->GetInt() <= 0 || ttl->GetInt() > kMaxTtlMs) {
                ThrowEventError(-32602, "invalid ttlMs");
            }
            expires_at_ms = now_ms + ttl->GetInt();
        } else if (!ttl->IsNull()) {
            ThrowEventError(-32602, "invalid ttlMs");
        }
    } else {
        expires_at_ms = now_ms + options_.default_ttl_ms;
    }
    uint64_t after_seq = store_->CurrentSequence();
    bool truncated = false;
    if (const JsonValue* cursor = OptionalField(params, "cursor")) {
        auto parsed = cursor->IsString() ? ParseCursor(cursor->GetString()) : std::nullopt;
        if (!parsed) ThrowEventError(-32602, "invalid cursor");
        after_seq = *parsed;
        const uint64_t oldest = store_->OldestSequence();
        if (after_seq + 1 < oldest) {
            after_seq = oldest - 1;
            truncated = true;
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = SubscriptionKey(principal, url, name, canonical_arguments);
    auto it = subscriptions_.find(key);
    if (it == subscriptions_.end() && subscriptions_.size() >= options_.max_subscriptions) {
        JsonValue data = MakeObject();
        data["limit"] = JsonValue("subscriptions");
        data["max"] = JsonValue(static_cast<int64_t>(options_.max_subscriptions));
        ThrowEventError(kResourceExhausted, "subscription limit reached", std::move(data));
    }
    if (it == subscriptions_.end()) {
        WebhookSubscription subscription;
        subscription.id = key;
        subscription.principal = std::string(principal);
        subscription.url = url;
        subscription.name = name;
        subscription.arguments_canonical = canonical_arguments;
        subscription.secret = secret;
        subscription.after_seq = after_seq;
        subscription.expires_at_ms = expires_at_ms;
        subscriptions_.emplace(key, std::move(subscription));
    } else {
        it->second.secret = secret;
        it->second.expires_at_ms = expires_at_ms;
    }
    JsonValue result = MakeObject();
    result["resultType"] = JsonValue("complete");
    result["id"] = JsonValue(key);
    result["refreshBefore"] = expires_at_ms == 0
        ? JsonValue(nullptr) : JsonValue(FormatIso8601(expires_at_ms));
    result["cursor"] = JsonValue(MakeCursor(after_seq));
    result["truncated"] = JsonValue(truncated);
    return result;
}

JsonValue EventsServer::UnsubscribeWebhook(const JsonRpcRequest& req,
                                          std::string_view principal) {
    if (principal.empty()) {
        JsonValue data = MakeObject();
        data["reason"] = JsonValue("authentication_required");
        ThrowEventError(kForbidden, "authenticated principal required", std::move(data));
    }
    const JsonValue owned_params = req.params.value_or(JsonValue(JsonValue::object_tag));
    const JsonValue& params = RequireObject(owned_params, "params");
    const std::string name = RequireString(params, "name");
    JsonValue arguments = MakeObject();
    if (const JsonValue* provided = OptionalField(params, "arguments")) {
        arguments = *provided;
        RequireObject(arguments, "arguments");
    }
    const std::string canonical_arguments = arguments.Dump();
    const JsonValue* delivery = params.Find("delivery");
    if (delivery == nullptr || !delivery->IsObject()) {
        ThrowEventError(-32602, "delivery object is required");
    }
    const std::string url = RequireString(*delivery, "url");
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = SubscriptionKey(principal, url, name, canonical_arguments);
    if (subscriptions_.erase(key) == 0) {
        JsonValue data = MakeObject();
        data["kind"] = JsonValue("subscription");
        ThrowEventError(kNotFound, "unknown subscription", std::move(data));
    }
    JsonValue result = MakeObject();
    result["resultType"] = JsonValue("complete");
    return result;
}

size_t EventsServer::ActiveStreamCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return streams_.size();
}

size_t EventsServer::ActiveSubscriptionCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return subscriptions_.size();
}

} // namespace events
} // namespace ext
} // namespace mcp
