#pragma once
#include <mcp/Export.hpp>
#include <mcp/JsonValue.hpp>
#include <mcp/ext/EventsTypes.hpp>

#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mcp {
namespace ext {
namespace events {

enum class EventsDeliveryMode {
    kPoll,
    kPush,
    kWebhook,
};

struct EventsClientOptions {
    int64_t min_poll_interval_ms{kMinNextPollMs};
    size_t max_seen_event_ids{4096};
    int64_t default_ttl_ms{kDefaultTtlMs};
    bool reject_private_webhook_urls{true};
};

struct EventsSubscription {
    std::string name;
    JsonValue arguments{JsonValue::object_tag};
    EventsDeliveryMode mode{EventsDeliveryMode::kPoll};
    std::string url;
    std::string secret;
    std::optional<EventCursor> cursor;
    std::optional<int64_t> refresh_before_ms;
    JsonValue request_id;
};

class MCP_API EventsClientExtension {
public:
    explicit EventsClientExtension(EventsClientOptions options = {});

    [[nodiscard]] JsonValue BuildPollParams(std::string_view name,
                                            const JsonValue& arguments) const;
    [[nodiscard]] JsonValue BuildStreamParams(std::string_view name,
                                              const JsonValue& arguments,
                                              std::optional<int64_t> heartbeat_ms = std::nullopt) const;
    [[nodiscard]] JsonValue BuildSubscribeParams(std::string_view name,
                                                 const JsonValue& arguments,
                                                 std::string_view url,
                                                 std::string_view secret,
                                                 std::optional<int64_t> ttl_ms = std::nullopt) const;
    [[nodiscard]] JsonValue BuildUnsubscribeParams(std::string_view name,
                                                   const JsonValue& arguments,
                                                   std::string_view url) const;

    void UpsertSubscription(EventsSubscription subscription);
    [[nodiscard]] bool RemoveSubscription(std::string_view name,
                                          const JsonValue& arguments);
    [[nodiscard]] std::vector<EventsSubscription> Subscriptions() const;
    [[nodiscard]] std::optional<EventCursor> CursorFor(std::string_view name,
                                                       const JsonValue& arguments) const;
    [[nodiscard]] bool WasDelivered(std::string_view name, const JsonValue& arguments,
                                    std::string_view event_id) const;

    [[nodiscard]] std::vector<JsonValue> ApplyPollResult(std::string_view name,
                                                         const JsonValue& arguments,
                                                         const JsonValue& result);
    [[nodiscard]] std::vector<JsonValue> ApplyStreamNotification(const JsonValue& notification);
    [[nodiscard]] bool ApplySubscribeResult(std::string_view name,
                                            const JsonValue& arguments,
                                            std::string_view url,
                                            const JsonValue& result);
    [[nodiscard]] int64_t NextPollDelayMs(const JsonValue& poll_result) const;

private:
    struct SubscriptionState {
        EventsSubscription subscription;
        std::deque<std::string> seen_order;
        std::set<std::string> seen_ids;
    };

    [[nodiscard]] static std::string MakeKey(std::string_view name,
                                             const JsonValue& arguments);
    [[nodiscard]] std::vector<JsonValue> AcceptOccurrence(SubscriptionState& state,
                                                          const JsonValue& occurrence);
    void AdvanceCursor(SubscriptionState& state, const JsonValue& value);

    EventsClientOptions options_;
    std::map<std::string, SubscriptionState> subscriptions_;
    mutable std::mutex mutex_;
};

} // namespace events
} // namespace ext
} // namespace mcp
