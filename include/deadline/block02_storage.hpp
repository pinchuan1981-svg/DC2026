#pragma once

#include "deadline/block01_contracts.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace deadline {

// Versioned envelope for C++-owned local deadlines (data/local_deadlines.json).
struct LocalDeadlinesFile {
    std::string schema_version = std::string(constants::kSchemaVersion);
    std::int64_t updated_at_epoch_ms = 0;
    std::vector<DeadlineRecord> items;

    [[nodiscard]] bool operator==(const LocalDeadlinesFile&) const = default;
};

// ---------------------------------------------------------------------------
// 1. Path & Pure Query Helpers (Zero Hidden Side Effects)
// ---------------------------------------------------------------------------
[[nodiscard]] std::filesystem::path utf8_to_path(std::string_view utf8_path);
[[nodiscard]] bool file_exists(const std::filesystem::path& file_path) noexcept;

// ---------------------------------------------------------------------------
// 2. Config Persistence (C++ Exclusive Read/Write, Fail-Fast Validation)
// ---------------------------------------------------------------------------
[[nodiscard]] AppConfig load_app_config(const std::filesystem::path& config_path);
void save_app_config(const std::filesystem::path& config_path, const AppConfig& config);

// ---------------------------------------------------------------------------
// 3. External Locale Loader (Read-Only, Zero Hardcoded Chinese in C++)
// ---------------------------------------------------------------------------
[[nodiscard]] LocaleStrings load_locale_strings(const std::filesystem::path& locale_path);

// ---------------------------------------------------------------------------
// 4. Local Deadlines Persistence (C++ Exclusive Atomic Read/Write)
// ---------------------------------------------------------------------------
[[nodiscard]] LocalDeadlinesFile load_local_deadlines(const std::filesystem::path& local_path);
void save_local_deadlines(
    const std::filesystem::path& local_path,
    const LocalDeadlinesFile& store
);

// ---------------------------------------------------------------------------
// 5. Cloud Snapshot Loader (Python-Owned File, C++ Strictly Read-Only)
// ---------------------------------------------------------------------------
[[nodiscard]] DeadlineSnapshot load_cloud_snapshot(const std::filesystem::path& snapshot_path);

// ---------------------------------------------------------------------------
// 6. Dual-Source Pure Merger (Local Precedence + Remote Binding Deduplication)
// ---------------------------------------------------------------------------
[[nodiscard]] std::vector<DeadlineRecord> merge_deadline_sources(
    const std::vector<DeadlineRecord>& local_items,
    const std::optional<DeadlineSnapshot>& cloud_snapshot
);

// ---------------------------------------------------------------------------
// 7. Test Double Implementing ISyncWorker (Thread-Safe, Zero Subprocess I/O)
// ---------------------------------------------------------------------------
class MockSyncWorker final : public ISyncWorker {
public:
    explicit MockSyncWorker(SyncInvocationResult canned_result = {});

    void configure_result(SyncInvocationResult next_result);

    [[nodiscard]] SyncInvocationResult execute(
        SyncRunMode run_mode,
        std::string_view config_path
    ) override;

    [[nodiscard]] std::size_t invocation_count() const;
    [[nodiscard]] std::optional<SyncRunMode> last_run_mode() const;
    [[nodiscard]] std::string last_config_path() const;

private:
    mutable std::mutex state_mutex_;
    SyncInvocationResult configured_result_;
    std::size_t call_count_ = 0;
    std::optional<SyncRunMode> last_mode_;
    std::string last_config_path_;
};

}  // namespace deadline