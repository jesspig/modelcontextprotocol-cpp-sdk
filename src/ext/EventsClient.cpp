#include <mcp/ext/EventsClient.hpp>

#include <mcp/McpError.hpp>
#include <mcp/ext/WebhookSecurity.hpp>

#include <algorithm>
#include <ctime>
#include <iterator>
#include <utility>

namespace mcp {
namespace ext {
namespace events {
namespace client_internal {

JsonValue MakeObject() {
    return JsonValue(JsonValue::object_tag);
}

JsonValue MakeArray() {
    return JsonValue(JsonValue::array_tag);
}

JsonValue MakeMeta(const JsonValue& id) {
    JsonValue meta = MakeObject();
    meta[kSubscriptionIdMetaKey] = id;
    return meta;
}

std::optional<int64_t> ParseIso8601RefreshBefore(std::string_view text) {
    if (text.size() != 20 || text[19] != 'Z') return std::nullopt;
    auto digits = [&](size_t pos, size_t len) -> std::optional<int> {
        int value = 0;
        for (size_t i = 0; i < len; ++i) {
            const char c = text[pos + i];
            if (c < '0' || c > '9') return std::nullopt;
            value = value * 10 + (c - '0');
        }
        return value;
    };
    const auto year = digits(0, 4);
    const auto month = digits(5, 2);
    const auto day = digits(8, 2);
    const auto hour = digits(11, 2);
    const auto minute = digits(14, 2);
    const auto second = digits(17, 2);
    if (!year || !month || !day || !hour || !minute || !second) return std::nullopt;
    std::tm utc{};
    utc.tm_year = *year - 1900;
    utc.tm_mon = *month - 1;
    utc.tm_mday = *day;
    utc.tm_hour = *hour;
    utc.tm_min = *minute;
    utc.tm_sec = *second;
#if defined(_WIN32)
    const std::time_t seconds = _mkgmtime(&utc);
#else
    const std::time_t seconds = timegm(&utc);
#endif
    if (seconds == static_cast<std::time_t>(-1)) return std::nullopt;
    return static_cast<int64_t>(seconds) * 1000;
}

void RequireWebhookTarget(std::string_view url, std::string_view secret,
                          bool reject_private_addresses) {
    WebhookPolicy policy;
    policy.allow_private_addresses = !reject_private_addresses;
    if (!ValidateCallbackUrl(url, policy)) {
        throw McpError(McpErrorCode::InvalidParams, "invalid or non-routable webhook url");
    }
    if (!IsValidWebhookSecret(secret)) {
        throw McpError(McpErrorCode::InvalidParams, "invalid webhook signing secret");
    }
}

} // namespace client_internal

EventsClientExtension::EventsClientExtension(EventsClientOptions options)
    : options_(std::move(options)) {}

std::string EventsClientExtension::MakeKey(std::string_view name,
                                           const JsonValue& arguments) {
    return std::string(name) + "\x1f" + arguments.Dump();
}

JsonValue EventsClientExtension::BuildPollParams(std::string_view name,
                                                 const JsonValue& arguments) const {
    JsonValue params = client_internal::MakeObject();
    params["name"] = JsonValue(std::string(name));
    params["arguments"] = arguments;
    params["cursor"] = JsonValue(nullptr);
    return params;
}

JsonValue EventsClientExtension::BuildStreamParams(std::string_view name,
                                                   const JsonValue& arguments,
                                                   std::optional<int64_t> heartbeat_ms) const {
    JsonValue params = client_internal::MakeObject();
    params["name"] = JsonValue(std::string(name));
    params["arguments"] = arguments;
    if (heartbeat_ms.has_value()) {
        params["heartbeatMs"] = JsonValue(*heartbeat_ms);
    }
    return params;
}

JsonValue EventsClientExtension::BuildSubscribeParams(std::string_view name,
                                                      const JsonValue& arguments,
                                                      std::string_view url,
                                                      std::string_view secret,
                                                      std::optional<int64_t> ttl_ms) const {
    client_internal::RequireWebhookTarget(url, secret, options_.reject_private_webhook_urls);
    JsonValue delivery = client_internal::MakeObject();
    delivery["mode"] = JsonValue("webhook");
    delivery["url"] = JsonValue(std::string(url));
    delivery["secret"] = JsonValue(std::string(secret));
    JsonValue params = client_internal::MakeObject();
    params["name"] = JsonValue(std::string(name));
    params["arguments"] = arguments;
    params["delivery"] = std::move(delivery);
    params["cursor"] = JsonValue(nullptr);
    params["ttlMs"] = JsonValue(ttl_ms.value_or(options_.default_ttl_ms));
    return params;
}

JsonValue EventsClientExtension::BuildUnsubscribeParams(std::string_view name,
                                                        const JsonValue& arguments,
                                                        std::string_view url) const {
    JsonValue delivery = client_internal::MakeObject();
    delivery["url"] = JsonValue(std::string(url));
    JsonValue params = client_internal::MakeObject();
    params["name"] = JsonValue(std::string(name));
    params["arguments"] = arguments;
    params["delivery"] = std::move(delivery);
    return params;
}

void EventsClientExtension::UpsertSubscription(EventsSubscription subscription) {
    if (subscription.mode == EventsDeliveryMode::kWebhook && !subscription.url.empty()) {
        if (subscription.secret.empty()) subscription.secret = GenerateWebhookSecret();
        client_internal::RequireWebhookTarget(subscription.url, subscription.secret,
                                              options_.reject_private_webhook_urls);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = MakeKey(subscription.name, subscription.arguments);
    auto it = subscriptions_.find(key);
    if (it == subscriptions_.end()) {
        subscriptions_.emplace(key, SubscriptionState{std::move(subscription), {}, {}});
        return;
    }
    if (!subscription.cursor.has_value()) {
        subscription.cursor = it->second.subscription.cursor;
    }
    if (!subscription.refresh_before_ms.has_value()) {
        subscription.refresh_before_ms = it->second.subscription.refresh_before_ms;
    }
    it->second.subscription = std::move(subscription);
}

bool EventsClientExtension::RemoveSubscription(std::string_view name,
                                               const JsonValue& arguments) {
    std::lock_guard<std::mutex> lock(mutex_);
    return subscriptions_.erase(MakeKey(name, arguments)) > 0;
}

std::vector<EventsSubscription> EventsClientExtension::Subscriptions() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<EventsSubscription> result;
    result.reserve(subscriptions_.size());
    for (const auto& [key, state] : subscriptions_) {
        (void)key;
        result.push_back(state.subscription);
    }
    return result;
}

std::optional<EventCursor> EventsClientExtension::CursorFor(std::string_view name,
                                                           const JsonValue& arguments) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = subscriptions_.find(MakeKey(name, arguments));
    if (it == subscriptions_.end()) return std::nullopt;
    return it->second.subscription.cursor;
}

bool EventsClientExtension::WasDelivered(std::string_view name, const JsonValue& arguments,
                                         std::string_view event_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = subscriptions_.find(MakeKey(name, arguments));
    if (it == subscriptions_.end()) return false;
    return it->second.seen_ids.count(std::string(event_id)) > 0;
}

void EventsClientExtension::AdvanceCursor(SubscriptionState& state, const JsonValue& value) {
    if (value.IsString() && !value.GetString().empty()) {
        state.subscription.cursor = value.GetString();
    }
}

std::vector<JsonValue> EventsClientExtension::AcceptOccurrence(SubscriptionState& state,
                                                              const JsonValue& occurrence) {
    const JsonValue* event_id = occurrence.Find("eventId");
    if (event_id == nullptr || !event_id->IsString() || event_id->GetString().empty()) {
        return {};
    }
    const std::string id = event_id->GetString();
    if (state.seen_ids.count(id) > 0) return {};
    state.seen_ids.insert(id);
    state.seen_order.push_back(id);
    while (state.seen_order.size() > options_.max_seen_event_ids) {
        state.seen_ids.erase(state.seen_order.front());
        state.seen_order.pop_front();
    }
    if (const JsonValue* cursor = occurrence.Find("cursor")) {
        AdvanceCursor(state, *cursor);
    }
    return {occurrence};
}

std::vector<JsonValue> EventsClientExtension::ApplyPollResult(std::string_view name,
                                                             const JsonValue& arguments,
                                                             const JsonValue& result) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = MakeKey(name, arguments);
    auto it = subscriptions_.find(key);
    if (it == subscriptions_.end()) {
        EventsSubscription subscription;
        subscription.name = std::string(name);
        subscription.arguments = arguments;
        subscription.mode = EventsDeliveryMode::kPoll;
        it = subscriptions_.emplace(key,
            SubscriptionState{std::move(subscription), {}, {}}).first;
    }
    std::vector<JsonValue> delivered;
    if (const JsonValue* events = result.Find("events")) {
        if (events->IsArray()) {
            for (const auto& occurrence : events->GetArray()) {
                auto accepted = AcceptOccurrence(it->second, occurrence);
                delivered.insert(delivered.end(),
                    std::make_move_iterator(accepted.begin()),
                    std::make_move_iterator(accepted.end()));
            }
        }
    }
    if (const JsonValue* cursor = result.Find("cursor")) {
        AdvanceCursor(it->second, *cursor);
    }
    return delivered;
}

std::vector<JsonValue> EventsClientExtension::ApplyStreamNotification(
    const JsonValue& notification) {
    const JsonValue* method = notification.Find("method");
    const JsonValue* params = notification.Find("params");
    if (method == nullptr || !method->IsString() || params == nullptr || !params->IsObject()) {
        return {};
    }
    const JsonValue* meta = params->Find("_meta");
    if (meta == nullptr || !meta->IsObject()) return {};
    const JsonValue* id = meta->Find(kSubscriptionIdMetaKey);
    if (id == nullptr) return {};
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = std::find_if(subscriptions_.begin(), subscriptions_.end(),
        [&](const auto& entry) { return entry.second.subscription.request_id == *id; });
    if (it == subscriptions_.end()) return {};
    const std::string& method_name = method->GetString();
    if (method_name == kNotificationTerminated) {
        subscriptions_.erase(it);
        return {};
    }
    if (method_name == kNotificationActive || method_name == kNotificationHeartbeat) {
        if (const JsonValue* cursor = params->Find("cursor")) {
            AdvanceCursor(it->second, *cursor);
        }
        return {};
    }
    if (method_name == kNotificationEvent) {
        return AcceptOccurrence(it->second, *params);
    }
    return {};
}

bool EventsClientExtension::ApplySubscribeResult(std::string_view name,
                                                 const JsonValue& arguments,
                                                 std::string_view url,
                                                 const JsonValue& result) {
    const JsonValue* result_type = result.Find("resultType");
    if (result_type == nullptr || !result_type->IsString() ||
        result_type->GetString() != "complete") {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = subscriptions_.find(MakeKey(name, arguments));
    if (it == subscriptions_.end() || it->second.subscription.url != url) return false;
    if (const JsonValue* cursor = result.Find("cursor")) {
        AdvanceCursor(it->second, *cursor);
    }
    if (const JsonValue* refresh = result.Find("refreshBefore")) {
        if (refresh->IsString()) {
            it->second.subscription.refresh_before_ms =
                client_internal::ParseIso8601RefreshBefore(refresh->GetString());
        } else {
            it->second.subscription.refresh_before_ms = std::nullopt;
        }
    }
    return true;
}

int64_t EventsClientExtension::NextPollDelayMs(const JsonValue& poll_result) const {
    const JsonValue* has_more = poll_result.Find("hasMore");
    if (has_more != nullptr && has_more->IsBool() && has_more->GetBool()) return 0;
    const JsonValue* next_poll = poll_result.Find("nextPollMs");
    if (next_poll != nullptr && next_poll->IsInt() && next_poll->GetInt() > 0) {
        return std::max(options_.min_poll_interval_ms, next_poll->GetInt());
    }
    return options_.min_poll_interval_ms;
}

} // namespace events
} // namespace ext
} // namespace mcp
