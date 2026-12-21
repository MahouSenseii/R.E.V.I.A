#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace revia::diagnostics
{

// How one gate decision ended. Shared by every kind of decision the journal holds.
enum class DecisionOutcome
{
    Saved,
    AlreadyKnown,
    Skipped,
    Refused,
    Failed
};

[[nodiscard]] std::string ToString(DecisionOutcome outcome);
[[nodiscard]] std::optional<DecisionOutcome> ParseDecisionOutcome(const std::string& text);

// One decision the owner can review later: what was decided, by whom, and why.
struct DecisionRecord
{
    // Assigned by the journal when empty.
    std::string id;
    std::int64_t epochSeconds = 0;
    std::uint64_t turnId = 0;
    // "memory" today. Reply filtering, errors and warnings use the same record later.
    std::string kind = "memory";
    // "companion" (her own choice), "selector" (the automatic classifier) or "research".
    std::string decider;
    DecisionOutcome outcome = DecisionOutcome::Skipped;
    std::string category;
    // What was kept. Always empty for a refusal: refused content is never written here.
    std::string detail;
    std::string reason;
    // Set by the owner to keep watching a decision; a flagged record stays in the
    // current view for the whole archive period.
    bool flagged = false;
};

struct DecisionQuery
{
    // False: the last ActiveDays plus anything flagged. True: everything still kept.
    bool includeArchived = false;
    std::optional<DecisionOutcome> outcome;
    // Empty matches every kind.
    std::string kind;
    std::size_t limit = 500;
};

inline constexpr int DecisionActiveDays = 30;
inline constexpr int DecisionArchiveDays = 180;
inline constexpr std::size_t MaximumDecisionTextCharacters = 320;

// The owner's local record of gate decisions. One JSON object per line; nothing leaves
// the computer. Records older than DecisionArchiveDays are removed. Text that the
// sensitive-content check matches is withheld here whatever the caller passed, so this
// file can never become the place a refused secret ends up.
class DecisionJournal
{
  public:
    using Clock = std::function<std::int64_t()>;

    explicit DecisionJournal(std::filesystem::path file, Clock clock = {});

    // False when the record could not be written to disk; it is still kept in memory.
    bool Record(DecisionRecord record);
    // Newest first.
    [[nodiscard]] std::vector<DecisionRecord> Recent(const DecisionQuery& query = {}) const;
    bool SetFlag(const std::string& id, bool flagged);

  private:
    [[nodiscard]] std::int64_t Now() const;
    void LoadLocked();
    bool RewriteLocked() const;
    // Returns true when anything was removed.
    bool PruneLocked(std::int64_t now);

    std::filesystem::path file;
    Clock clock;
    mutable std::mutex mutex;
    std::vector<DecisionRecord> records;
    std::uint64_t sequence = 0;
};

} // namespace revia::diagnostics
