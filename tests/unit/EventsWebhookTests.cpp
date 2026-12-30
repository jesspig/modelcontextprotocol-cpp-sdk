#include <mcp/McpError.hpp>
#include <mcp/detail/Base64Url.hpp>
#include <mcp/ext/EventsClient.hpp>
#include <mcp/ext/TriggersExtension.hpp>
#include <mcp/ext/WebhookSecurity.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <string>
#include <thread>
#include <vector>

using namespace mcp;
using namespace mcp::ext::events;

namespace {

constexpr char kKnownSignature[] = "v1,yrsQo/AvrtYVGKqCAIt19+HZA8kUY1VSw5I5aLdJtDk=";
constexpr char kKnownBody[] = R"({"eventId":"evt_1","name":"incident.created"})";

std::string KnownSecret() {
    return "whsec_" + detail::Base64UrlEncode(std::string(32, 'k'));
}

WebhookDeliveryHeaders KnownHeaders() {
    WebhookDeliveryHeaders headers;
    headers.webhook_id = "msg_abc123";
    headers.webhook_timestamp = "1739980800";
    headers.webhook_signature = kKnownSignature;
    headers.subscription_id = "sub_1";
    return headers;
}

JsonValue MakeArgs(const std::string& severity = "P1") {
    return JsonValue::Parse(std::string(R"({"severity":")") + severity + R"("})");
}

JsonValue MakeOccurrence(const std::string& id, const std::string& cursor) {
    const std::string body = std::string(R"({"eventId":")") + id +
        R"(","name":"incident.created","timestamp":"2026-12-28T12:00:00Z","data":{"id":")" + id +
        R"("},"cursor":")" + cursor + R"("})";
    return JsonValue::Parse(body);
}

JsonValue MakeNotification(std::string_view method, const JsonValue& params) {
    JsonValue notification = JsonValue(JsonValue::object_tag);
    notification["jsonrpc"] = JsonValue("2.0");
    notification["method"] = JsonValue(std::string(method));
    notification["params"] = params;
    return notification;
}

JsonValue MakeMeta(int64_t subscription_id) {
    JsonValue meta = JsonValue(JsonValue::object_tag);
    meta[kSubscriptionIdMetaKey] = JsonValue(subscription_id);
    return meta;
}

EventsSubscription MakeSubscription(std::string name, JsonValue arguments,
                                    EventsDeliveryMode mode, int64_t request_id) {
    EventsSubscription subscription;
    subscription.name = std::move(name);
    subscription.arguments = std::move(arguments);
    subscription.mode = mode;
    subscription.request_id = JsonValue(request_id);
    return subscription;
}

} // namespace

TEST(WebhookSecurityTest, StandardWebhooksSignatureMatchesIndependentVector) {
    const std::string secret = KnownSecret();
    EXPECT_TRUE(IsValidWebhookSecret(secret));
    EXPECT_FALSE(IsValidWebhookSecret("whsec_short"));
    EXPECT_FALSE(IsValidWebhookSecret("plainsecret"));
    EXPECT_EQ(SignWebhook(secret, "msg_abc123", "1739980800", kKnownBody), kKnownSignature);

    auto headers = KnownHeaders();
    auto verified = VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980810);
    EXPECT_EQ(verified.status, WebhookVerifyStatus::kOk);

    headers.webhook_signature = "v1,AAAA v1," + std::string(kKnownSignature).substr(3);
    EXPECT_EQ(VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980810).status,
              WebhookVerifyStatus::kOk);

    EXPECT_EQ(VerifyWebhookDelivery(headers, R"({"eventId":"evt_tampered"})", secret,
                                    {}, 1739980810).status,
              WebhookVerifyStatus::kInvalidSignature);
}

TEST(WebhookSecurityTest, RejectsExpiredTimestampMissingHeadersAndBadId) {
    const std::string secret = KnownSecret();
    auto headers = KnownHeaders();
    EXPECT_EQ(VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980800 + 301).status,
              WebhookVerifyStatus::kExpiredTimestamp);
    EXPECT_EQ(VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980800 - 301).status,
              WebhookVerifyStatus::kExpiredTimestamp);

    headers.subscription_id.clear();
    EXPECT_EQ(VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980810).status,
              WebhookVerifyStatus::kMissingHeader);

    headers = KnownHeaders();
    headers.webhook_id = "msg/bad";
    EXPECT_EQ(VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980810).status,
              WebhookVerifyStatus::kInvalidId);

    headers = KnownHeaders();
    headers.webhook_timestamp = "not-a-number";
    EXPECT_EQ(VerifyWebhookDelivery(headers, kKnownBody, secret, {}, 1739980810).status,
              WebhookVerifyStatus::kInvalidTimestamp);

    EXPECT_EQ(VerifyWebhookDelivery(KnownHeaders(), std::string(256 * 1024 + 1, 'x'),
                                    secret, {}, 1739980810).status,
              WebhookVerifyStatus::kBodyTooLarge);
}

TEST(WebhookSecurityTest, ReplayGuardRejectsDuplicateDeliveryIds) {
    WebhookReplayGuard guard(2, 300);
    EXPECT_TRUE(guard.Accept("msg_1", 1000));
    EXPECT_TRUE(guard.Accept("msg_2", 1000));
    EXPECT_FALSE(guard.Accept("msg_1", 1000));
    EXPECT_TRUE(guard.Accept("msg_3", 1000));
    EXPECT_TRUE(guard.Accept("msg_1", 1000));
    EXPECT_FALSE(guard.Accept("msg_3", 1000));
    EXPECT_FALSE(guard.Accept("msg_stale", 1000 - 301));
}

TEST(WebhookSecurityTest, CallbackUrlRejectsHttpLoopbackLinkLocalAndPrivateIps) {
    WebhookPolicy policy;
    EXPECT_TRUE(ValidateCallbackUrl("https://hooks.example.com/mcp/client123", policy));
    EXPECT_TRUE(ValidateCallbackUrl("https://[2606:4700::1111]/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("http://hooks.example.com/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://127.0.0.1/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://169.254.169.254/latest/meta-data", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://[::1]/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://10.1.2.3/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://172.16.0.1/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://192.168.0.1/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://[fc00::1]/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://user@hooks.example.com/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://hooks.example.com/a\r\nX: 1", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://hooks.example.com/" + std::string(2100, 'a'), policy));

    policy.allow_private_addresses = true;
    EXPECT_TRUE(ValidateCallbackUrl("https://127.0.0.1/hook", policy));
}

TEST(WebhookSecurityTest, ResolvedAddressAndRedirectValidationBlockSsrf) {
    WebhookPolicy policy;
    EXPECT_TRUE(IsGloballyRoutableIp("8.8.8.8"));
    EXPECT_TRUE(IsGloballyRoutableIp("1.1.1.1"));
    EXPECT_TRUE(IsGloballyRoutableIp("2001:4860:4860::8888"));
    EXPECT_FALSE(IsGloballyRoutableIp("127.0.0.1"));
    EXPECT_FALSE(IsGloballyRoutableIp("169.254.169.254"));
    EXPECT_FALSE(IsGloballyRoutableIp("0.0.0.0"));
    EXPECT_FALSE(IsGloballyRoutableIp("100.64.0.1"));
    EXPECT_FALSE(IsGloballyRoutableIp("224.0.0.1"));
    EXPECT_FALSE(IsGloballyRoutableIp("203.0.113.1"));
    EXPECT_FALSE(IsGloballyRoutableIp("::"));
    EXPECT_FALSE(IsGloballyRoutableIp("::1"));
    EXPECT_FALSE(IsGloballyRoutableIp("fc00::1"));
    EXPECT_FALSE(IsGloballyRoutableIp("fe80::1"));
    EXPECT_FALSE(IsGloballyRoutableIp("::ffff:127.0.0.1"));
    EXPECT_FALSE(ValidateResolvedAddress("169.254.169.254", policy));
    EXPECT_TRUE(ValidateResolvedAddress("8.8.8.8", policy));

    policy.allow_private_addresses = true;
    EXPECT_TRUE(ValidateResolvedAddress("169.254.169.254", policy));

    WebhookPolicy redirect_policy;
    EXPECT_FALSE(ValidateRedirectUrl("https://hooks.example.com/x",
                                     "http://hooks.example.com/y", redirect_policy));
    EXPECT_FALSE(ValidateRedirectUrl("https://hooks.example.com/x",
                                     "https://127.0.0.1/y", redirect_policy));
    EXPECT_FALSE(ValidateRedirectUrl("https://hooks.example.com/x",
                                     "https://other.example.org/y", redirect_policy));
    redirect_policy.allowed_host_suffixes = {"example.com"};
    EXPECT_TRUE(ValidateRedirectUrl("https://hooks.example.com/x",
                                    "https://hooks.example.com/y", redirect_policy));
    EXPECT_FALSE(ValidateRedirectUrl("https://hooks.example.com/x",
                                     "https://hooks.example.com.evil.org/y", redirect_policy));
}

TEST(WebhookSecurityTest, TtlValidationAndBoundedBackoff) {
    WebhookPolicy policy;
    EXPECT_TRUE(ValidateTtlMs(std::nullopt, policy));
    EXPECT_TRUE(ValidateTtlMs(60000, policy));
    EXPECT_TRUE(ValidateTtlMs(86400000, policy));
    EXPECT_FALSE(ValidateTtlMs(0, policy));
    EXPECT_FALSE(ValidateTtlMs(-1, policy));
    EXPECT_FALSE(ValidateTtlMs(86400001, policy));
    EXPECT_EQ(ComputeBackoffMs(1, policy, 0), 1000);
    EXPECT_EQ(ComputeBackoffMs(4, policy, 0), 8000);
    EXPECT_EQ(ComputeBackoffMs(20, policy, 0), 60000);
    EXPECT_LE(ComputeBackoffMs(3, policy, 0xffffffffffffffffULL), 75000);
}

TEST(WebhookSecurityTest, RetryQueueBoundsAttemptsAndCloseSelfJoinSafe) {
    WebhookPolicy policy;
    policy.max_queue_size = 3;
    policy.max_attempts = 2;
    WebhookRetryQueue queue(policy);
    for (int i = 0; i < 5; ++i) {
        WebhookRetryItem item;
        item.webhook_id = "msg_" + std::to_string(i);
        item.created_ms = 1000;
        item.next_attempt_ms = 1000;
        EXPECT_EQ(queue.Enqueue(item, 1000), i < 3);
    }
    EXPECT_EQ(queue.DroppedCount(), 2u);
    EXPECT_EQ(queue.Size(), 3u);

    WebhookRetryItem popped;
    ASSERT_TRUE(queue.PopDue(1000, popped));
    EXPECT_EQ(popped.webhook_id, "msg_0");

    WebhookPolicy backoff_policy;
    backoff_policy.max_attempts = 2;
    WebhookRetryQueue backoff_queue(backoff_policy);
    WebhookRetryItem due;
    due.webhook_id = "msg_backoff";
    due.created_ms = 1000;
    due.next_attempt_ms = 1000;
    ASSERT_TRUE(backoff_queue.Enqueue(due, 1000));
    ASSERT_TRUE(backoff_queue.PopDue(1000, due));
    EXPECT_TRUE(backoff_queue.RecordFailure(due, 1000));
    EXPECT_EQ(due.attempts, 1u);
    EXPECT_GE(due.next_attempt_ms, 2000);
    WebhookRetryItem other;
    EXPECT_FALSE(backoff_queue.PopDue(1000, other));
    ASSERT_TRUE(backoff_queue.PopDue(due.next_attempt_ms, due));
    EXPECT_FALSE(backoff_queue.RecordFailure(due, due.next_attempt_ms));
    EXPECT_EQ(backoff_queue.DroppedCount(), 1u);

    WebhookPolicy worker_policy;
    WebhookRetryQueue worker_queue(worker_policy);
    std::atomic<bool> closed{false};
    std::promise<void> invoked;
    auto invoked_future = invoked.get_future();
    worker_queue.Start([&](const WebhookRetryItem&) {
        worker_queue.Close();
        closed.store(true);
        invoked.set_value();
        return true;
    });
    WebhookRetryItem item;
    item.webhook_id = "msg_self_join";
    item.created_ms = 1000;
    item.next_attempt_ms = 1000;
    ASSERT_TRUE(worker_queue.Enqueue(item, 1000));
    EXPECT_EQ(invoked_future.wait_for(std::chrono::seconds(3)), std::future_status::ready);
    EXPECT_TRUE(closed.load());
    worker_queue.Close();
}

TEST(WebhookSecurityTest, RetryQueueCloseWaitsForSelfJoinWorkerExit) {
    for (int i = 0; i < 30; ++i) {
        WebhookRetryQueue queue;
        std::promise<void> entered;
        auto entered_future = entered.get_future();
        queue.Start([&](const WebhookRetryItem&) {
            queue.Close();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            entered.set_value();
            return true;
        });
        WebhookRetryItem item;
        item.webhook_id = "msg_self_join_exit";
        item.created_ms = 1000;
        item.next_attempt_ms = 1000;
        ASSERT_TRUE(queue.Enqueue(item, 1000));
        EXPECT_EQ(entered_future.wait_for(std::chrono::seconds(3)), std::future_status::ready);
        queue.Close();
    }
}

TEST(EventsClientExtensionTest, BuildsAllRequestParams) {
    EventsClientExtension client;
    const JsonValue args = MakeArgs();
    const JsonValue poll = client.BuildPollParams("incident.created", args);
    EXPECT_EQ(poll.Find("name")->GetString(), "incident.created");
    EXPECT_TRUE(poll.Find("cursor")->IsNull());

    const JsonValue stream = client.BuildStreamParams("incident.created", args, 15000);
    EXPECT_EQ(stream.Find("heartbeatMs")->GetInt(), 15000);

    const std::string secret = KnownSecret();
    const std::string url = "https://hooks.example.com/hooks/client1";
    const JsonValue subscribe = client.BuildSubscribeParams("incident.created", args, url, secret, 60000);
    EXPECT_EQ(subscribe.Find("delivery")->Find("mode")->GetString(), "webhook");
    EXPECT_EQ(subscribe.Find("delivery")->Find("url")->GetString(), url);
    EXPECT_EQ(subscribe.Find("delivery")->Find("secret")->GetString(), secret);
    EXPECT_EQ(subscribe.Find("ttlMs")->GetInt(), 60000);

    const JsonValue unsubscribe = client.BuildUnsubscribeParams("incident.created", args, url);
    EXPECT_EQ(unsubscribe.Find("delivery")->Find("url")->GetString(), url);
    EXPECT_EQ(unsubscribe.Find("delivery")->Find("mode"), nullptr);
}

TEST(EventsClientExtensionTest, PollResumeDeduplicatesAndAdvancesCursor) {
    EventsClientExtension client;
    auto subscription = MakeSubscription("incident.created", MakeArgs(),
                                         EventsDeliveryMode::kPoll, 1);
    subscription.cursor = EventCursor("ev_A");
    client.UpsertSubscription(subscription);

    JsonValue first = JsonValue(JsonValue::object_tag);
    JsonValue first_events = JsonValue(JsonValue::array_tag);
    first_events.PushBack(MakeOccurrence("evt_1", "ev_1"));
    first_events.PushBack(MakeOccurrence("evt_2", "ev_2"));
    first["events"] = std::move(first_events);
    first["cursor"] = JsonValue("ev_2");
    first["hasMore"] = JsonValue(true);
    first["nextPollMs"] = JsonValue(100);
    const auto delivered_first = client.ApplyPollResult("incident.created", MakeArgs(), first);
    ASSERT_EQ(delivered_first.size(), 2u);
    ASSERT_TRUE(client.CursorFor("incident.created", MakeArgs()).has_value());
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs()), "ev_2");
    EXPECT_EQ(client.NextPollDelayMs(first), 0);

    JsonValue second = JsonValue(JsonValue::object_tag);
    JsonValue second_events = JsonValue(JsonValue::array_tag);
    second_events.PushBack(MakeOccurrence("evt_2", "ev_2"));
    second_events.PushBack(MakeOccurrence("evt_3", "ev_3"));
    second["events"] = std::move(second_events);
    second["cursor"] = JsonValue("ev_3");
    second["hasMore"] = JsonValue(false);
    second["nextPollMs"] = JsonValue(100);
    const auto delivered_second = client.ApplyPollResult("incident.created", MakeArgs(), second);
    ASSERT_EQ(delivered_second.size(), 1u);
    EXPECT_EQ(delivered_second[0].Find("eventId")->GetString(), "evt_3");
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs()), "ev_3");
    EXPECT_EQ(client.NextPollDelayMs(second), kMinNextPollMs);
    EXPECT_TRUE(client.WasDelivered("incident.created", MakeArgs(), "evt_1"));

    JsonValue third = JsonValue(JsonValue::object_tag);
    third["events"] = JsonValue(JsonValue::array_tag);
    third["cursor"] = JsonValue(nullptr);
    third["hasMore"] = JsonValue(false);
    (void)client.ApplyPollResult("incident.created", MakeArgs(), third);
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs()), "ev_3");
}

TEST(EventsClientExtensionTest, StreamNotificationRoutingHeartbeatAndTerminated) {
    EventsClientExtension client;
    client.UpsertSubscription(MakeSubscription("incident.created", MakeArgs("P1"),
                                               EventsDeliveryMode::kPush, 1));
    client.UpsertSubscription(MakeSubscription("incident.created", MakeArgs("P2"),
                                               EventsDeliveryMode::kPush, 2));

    JsonValue active_params = JsonValue(JsonValue::object_tag);
    active_params["cursor"] = JsonValue("ev_10");
    active_params["heartbeatMs"] = JsonValue(15000);
    active_params["_meta"] = MakeMeta(1);
    EXPECT_TRUE(client.ApplyStreamNotification(
        MakeNotification(kNotificationActive, active_params)).empty());
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs("P1")), "ev_10");

    JsonValue event_params = JsonValue(JsonValue::object_tag);
    event_params["eventId"] = JsonValue("evt_20");
    event_params["name"] = JsonValue("incident.created");
    event_params["timestamp"] = JsonValue("2026-12-28T12:00:00Z");
    event_params["data"] = JsonValue(JsonValue::object_tag);
    event_params["cursor"] = JsonValue("ev_20");
    event_params["_meta"] = MakeMeta(1);
    JsonValue event = MakeNotification(kNotificationEvent, event_params);
    const auto first = client.ApplyStreamNotification(event);
    ASSERT_EQ(first.size(), 1u);
    EXPECT_TRUE(client.ApplyStreamNotification(event).empty());
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs("P1")), "ev_20");
    EXPECT_FALSE(client.WasDelivered("incident.created", MakeArgs("P2"), "evt_20"));

    JsonValue heartbeat_params = JsonValue(JsonValue::object_tag);
    heartbeat_params["cursor"] = JsonValue("ev_25");
    heartbeat_params["_meta"] = MakeMeta(1);
    EXPECT_TRUE(client.ApplyStreamNotification(
        MakeNotification(kNotificationHeartbeat, heartbeat_params)).empty());
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs("P1")), "ev_25");

    event_params["_meta"] = MakeMeta(2);
    const auto other = client.ApplyStreamNotification(
        MakeNotification(kNotificationEvent, event_params));
    ASSERT_EQ(other.size(), 1u);
    EXPECT_TRUE(client.WasDelivered("incident.created", MakeArgs("P2"), "evt_20"));

    JsonValue terminated_params = JsonValue(JsonValue::object_tag);
    terminated_params["_meta"] = MakeMeta(2);
    EXPECT_TRUE(client.ApplyStreamNotification(
        MakeNotification(kNotificationTerminated, terminated_params)).empty());
    EXPECT_TRUE(client.ApplyStreamNotification(
        MakeNotification(kNotificationEvent, event_params)).empty());
}

TEST(EventsClientExtensionTest, RefreshResponseAdvancesQuietCursorAndTtl) {
    EventsClientExtension client;
    EventsSubscription subscription = MakeSubscription("incident.created", MakeArgs(),
                                                       EventsDeliveryMode::kWebhook, 1);
    subscription.url = "https://hooks.example.com/hooks/client1";
    subscription.secret = KnownSecret();
    subscription.cursor = EventCursor("ev_1");
    EXPECT_NO_THROW(client.UpsertSubscription(subscription));
    EXPECT_EQ(client.Subscriptions().size(), 1u);

    JsonValue result = JsonValue::Parse(
        R"({"resultType":"complete","id":"sub_1","refreshBefore":"2026-12-28T23:00:00Z",)"
        R"("cursor":"ev_9","truncated":false})");
    EXPECT_TRUE(client.ApplySubscribeResult("incident.created", MakeArgs(),
                                            subscription.url, result));
    EXPECT_EQ(*client.CursorFor("incident.created", MakeArgs()), "ev_9");
    EXPECT_EQ(client.Subscriptions()[0].refresh_before_ms.has_value(), true);
    EXPECT_TRUE(client.RemoveSubscription("incident.created", MakeArgs()));
    EXPECT_FALSE(client.CursorFor("incident.created", MakeArgs()).has_value());

    subscription.url = "https://127.0.0.1/hook";
    EXPECT_THROW(client.UpsertSubscription(subscription), McpError);
}

TEST(WebhookSecurityTest, OversizeNumericPortIsRejectedWithoutThrow) {
    WebhookPolicy policy;
    const std::string long_port(64, '9');
    EXPECT_NO_THROW((void)ValidateCallbackUrl(
        "https://hooks.example.com:" + long_port + "/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl(
        "https://hooks.example.com:" + long_port + "/hook", policy));
    EXPECT_FALSE(ValidateCallbackUrl("https://hooks.example.com:65536/hook", policy));
    EXPECT_TRUE(ValidateCallbackUrl("https://hooks.example.com:8443/hook", policy));
}

TEST(WebhookSecurityTest, TriggersExtensionRejectsPrivateAndMetadataWebhooks) {
    ext::TriggersExtensionOptions options;
    options.enabled = true;
    ext::TriggersExtension extension(options);
    EXPECT_THROW((void)extension.Register("t1", {"event.created"},
        "https://127.0.0.1/hook"), McpError);
    EXPECT_THROW((void)extension.Register("t1", {"event.created"},
        "https://169.254.169.254/latest/meta-data"), McpError);
    EXPECT_THROW((void)extension.Register("t1", {"event.created"},
        "https://[::1]/hook"), McpError);
    EXPECT_THROW((void)extension.Register("t1", {"event.created"},
        "https://hooks.example.com:" + std::string(64, '9') + "/hook"), McpError);
    EXPECT_NO_THROW(extension.Register("t1", {"event.created"},
        "https://hooks.example.com/hook"));
    EXPECT_EQ(extension.Size(), 1u);

    ext::TriggersExtensionOptions permissive;
    permissive.enabled = true;
    permissive.webhook_policy.allow_private_addresses = true;
    ext::TriggersExtension local(permissive);
    EXPECT_NO_THROW(local.Register("t1", {"event.created"}, "https://127.0.0.1/hook"));
}
