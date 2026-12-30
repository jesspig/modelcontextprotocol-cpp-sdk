#pragma once
#include <mcp/Export.hpp>

#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace mcp {
namespace ext {
namespace events {

inline constexpr size_t kMaxWebhookIdBytes = 128;
inline constexpr size_t kMaxWebhookSecretBytes = 64;
inline constexpr size_t kMinWebhookSecretBytes = 24;
inline constexpr int64_t kMaxWebhookTimestampSkewSeconds = 300;
inline constexpr size_t kMaxWebhookAttempts = 5;
inline constexpr size_t kMaxWebhookQueueSize = 256;
inline constexpr int64_t kMaxWebhookRetryWindowMs = 15 * 60 * 1000;
inline constexpr int64_t kBaseWebhookBackoffMs = 1000;
inline constexpr int64_t kMaxWebhookBackoffMs = 60000;

struct WebhookPolicy {
    bool allow_private_addresses{false};
    size_t max_url_bytes{2048};
    size_t max_body_bytes{256 * 1024};
    int64_t max_age_seconds{kMaxWebhookTimestampSkewSeconds};
    int64_t default_ttl_ms{3600000};
    int64_t max_ttl_ms{86400000};
    size_t max_attempts{kMaxWebhookAttempts};
    size_t max_queue_size{kMaxWebhookQueueSize};
    int64_t max_retry_window_ms{kMaxWebhookRetryWindowMs};
    int64_t base_backoff_ms{kBaseWebhookBackoffMs};
    int64_t max_backoff_ms{kMaxWebhookBackoffMs};
    std::vector<std::string> allowed_host_suffixes;
};

struct WebhookDeliveryHeaders {
    std::string webhook_id;
    std::string webhook_timestamp;
    std::string webhook_signature;
    std::string subscription_id;
};

enum class WebhookVerifyStatus {
    kOk,
    kMissingHeader,
    kInvalidSecret,
    kInvalidId,
    kInvalidTimestamp,
    kExpiredTimestamp,
    kInvalidSignature,
    kBodyTooLarge,
};

struct WebhookVerifyResult {
    WebhookVerifyStatus status{WebhookVerifyStatus::kInvalidSignature};
    std::string reason;
};

struct WebhookRetryItem {
    std::string webhook_id;
    std::string url;
    std::string body;
    size_t attempts{0};
    int64_t created_ms{0};
    int64_t first_failure_ms{0};
    int64_t next_attempt_ms{0};
};

MCP_API bool IsValidWebhookSecret(std::string_view secret);
MCP_API std::string GenerateWebhookSecret();
MCP_API std::string SignWebhook(std::string_view secret, std::string_view webhook_id,
                                std::string_view timestamp, std::string_view raw_body);
MCP_API WebhookVerifyResult VerifyWebhookDelivery(const WebhookDeliveryHeaders& headers,
                                                  std::string_view raw_body,
                                                  std::string_view secret,
                                                  const WebhookPolicy& policy = {},
                                                  int64_t now_seconds = 0);
MCP_API bool IsGloballyRoutableIp(std::string_view ip);
MCP_API bool ValidateResolvedAddress(std::string_view ip,
                                     const WebhookPolicy& policy = {});
MCP_API bool ValidateCallbackUrl(std::string_view url,
                                 const WebhookPolicy& policy = {});
MCP_API bool ValidateRedirectUrl(std::string_view original_url,
                                 std::string_view redirect_url,
                                 const WebhookPolicy& policy = {});
MCP_API bool ValidateTtlMs(std::optional<int64_t> ttl_ms,
                           const WebhookPolicy& policy = {});
MCP_API int64_t ComputeBackoffMs(size_t attempt, const WebhookPolicy& policy,
                                 uint64_t jitter_bits);

class MCP_API WebhookReplayGuard {
public:
    explicit WebhookReplayGuard(size_t capacity = 4096,
                                int64_t window_seconds = kMaxWebhookTimestampSkewSeconds);
    [[nodiscard]] bool Accept(std::string_view webhook_id, int64_t timestamp_seconds);

private:
    struct Entry {
        std::string id;
        int64_t timestamp_seconds;
    };
    size_t capacity_;
    int64_t window_seconds_;
    std::vector<Entry> entries_;
    int64_t latest_timestamp_{0};
    mutable std::mutex mutex_;
};

class MCP_API WebhookRetryQueue {
public:
    explicit WebhookRetryQueue(WebhookPolicy policy = {});
    ~WebhookRetryQueue();
    WebhookRetryQueue(const WebhookRetryQueue&) = delete;
    WebhookRetryQueue& operator=(const WebhookRetryQueue&) = delete;

    void Start(std::function<bool(const WebhookRetryItem&)> deliver);
    [[nodiscard]] bool Enqueue(WebhookRetryItem item, int64_t now_ms);
    [[nodiscard]] bool PopDue(int64_t now_ms, WebhookRetryItem& out);
    [[nodiscard]] bool RecordFailure(WebhookRetryItem& item, int64_t now_ms,
                                     bool non_retryable = false);
    void Close();
    [[nodiscard]] size_t Size() const;
    [[nodiscard]] size_t DroppedCount() const;

private:
    void WorkerLoop();

    WebhookPolicy policy_;
    std::function<bool(const WebhookRetryItem&)> deliver_;
    std::vector<WebhookRetryItem> items_;
    std::thread worker_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_{false};
    bool worker_done_{true};
    size_t dropped_{0};
};

} // namespace events
} // namespace ext
} // namespace mcp
