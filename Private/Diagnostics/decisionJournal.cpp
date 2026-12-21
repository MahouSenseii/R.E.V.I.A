#include "Diagnostics/decisionJournal.h"

#include "Memory/sensitiveContent.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <system_error>
#include <utility>

namespace revia::diagnostics
{

namespace
{
using json = nlohmann::json;

constexpr std::int64_t SecondsPerDay = 24 * 60 * 60;
constexpr std::size_t MaximumRecords = 20000;
constexpr const char* Withheld = "Withheld: the text matched the sensitive-content check.";

std::string Bounded(std::string text)
{
    for (char& character : text)
    {
        if (character == '\r' || character == '\n' || character == '\t')
        {
            character = ' ';
        }
    }
    if (text.size() > MaximumDecisionTextCharacters)
    {
        // Cut on a UTF-8 boundary so the file stays valid JSON text.
        std::size_t end = MaximumDecisionTextCharacters;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
        {
            --end;
        }
        text.resize(end);
    }
    return text;
}

json ToJson(const DecisionRecord& record)
{
    return {{"id", record.id}, {"time", record.epochSeconds}, {"turn", record.turnId}, {"kind", record.kind},
        {"decider", record.decider}, {"outcome", ToString(record.outcome)}, {"category", record.category},
        {"detail", record.detail}, {"reason", record.reason}, {"flagged", record.flagged}};
}

std::optional<DecisionRecord> FromJson(const json& data)
{
    if (!data.is_object() || !data.contains("id") || !data["id"].is_string() || !data.contains("time") ||
        !data["time"].is_number_integer())
    {
        return std::nullopt;
    }
    const auto outcome = ParseDecisionOutcome(data.value("outcome", ""));
    if (!outcome)
    {
        return std::nullopt;
    }
    DecisionRecord record;
    record.id = data["id"].get<std::string>();
    record.epochSeconds = data["time"].get<std::int64_t>();
    record.turnId = data.value("turn", std::uint64_t{0});
    record.kind = data.value("kind", "memory");
    record.decider = data.value("decider", "");
    record.outcome = *outcome;
    record.category = data.value("category", "");
    record.detail = data.value("detail", "");
    record.reason = data.value("reason", "");
    record.flagged = data.value("flagged", false);
    return record;
}
}

std::string ToString(const DecisionOutcome outcome)
{
    switch (outcome)
    {
    case DecisionOutcome::Saved: return "saved";
    case DecisionOutcome::AlreadyKnown: return "already_known";
    case DecisionOutcome::Skipped: return "skipped";
    case DecisionOutcome::Refused: return "refused";
    case DecisionOutcome::Failed: return "failed";
    }
    return "skipped";
}

std::optional<DecisionOutcome> ParseDecisionOutcome(const std::string& text)
{
    for (const DecisionOutcome outcome : {DecisionOutcome::Saved, DecisionOutcome::AlreadyKnown, DecisionOutcome::Skipped,
             DecisionOutcome::Refused, DecisionOutcome::Failed})
    {
        if (text == ToString(outcome))
        {
            return outcome;
        }
    }
    return std::nullopt;
}

DecisionJournal::DecisionJournal(std::filesystem::path inputFile, Clock inputClock)
    : file(std::move(inputFile)), clock(std::move(inputClock))
{
    std::lock_guard lock(mutex);
    LoadLocked();
    if (PruneLocked(Now()))
    {
        (void)RewriteLocked();
    }
}

std::int64_t DecisionJournal::Now() const
{
    if (clock)
    {
        return clock();
    }
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void DecisionJournal::LoadLocked()
{
    records.clear();
    std::ifstream input(file);
    std::string line;
    while (std::getline(input, line))
    {
        if (line.empty())
        {
            continue;
        }
        // A damaged line is skipped, not fatal: one bad write must not hide the rest.
        const json data = json::parse(line, nullptr, false);
        if (auto record = FromJson(data))
        {
            records.push_back(std::move(*record));
        }
    }
}

bool DecisionJournal::RewriteLocked() const
{
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::filesystem::path temporary = file;
    temporary += ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output.is_open())
        {
            return false;
        }
        for (const DecisionRecord& record : records)
        {
            output << ToJson(record).dump(-1, ' ', false, json::error_handler_t::replace) << '\n';
        }
        if (!output.good())
        {
            return false;
        }
    }
    std::filesystem::rename(temporary, file, error);
    return !error;
}

bool DecisionJournal::PruneLocked(const std::int64_t now)
{
    const std::int64_t oldest = now - static_cast<std::int64_t>(DecisionArchiveDays) * SecondsPerDay;
    const std::size_t before = records.size();
    std::erase_if(records, [oldest](const DecisionRecord& record) { return record.epochSeconds < oldest; });
    if (records.size() > MaximumRecords)
    {
        records.erase(records.begin(), records.begin() + static_cast<std::ptrdiff_t>(records.size() - MaximumRecords));
    }
    return records.size() != before;
}

bool DecisionJournal::Record(DecisionRecord record)
{
    std::lock_guard lock(mutex);
    const std::int64_t now = Now();
    if (record.epochSeconds == 0)
    {
        record.epochSeconds = now;
    }
    if (record.id.empty())
    {
        record.id = std::to_string(record.epochSeconds) + "-" + std::to_string(++sequence);
    }
    record.kind = Bounded(std::move(record.kind));
    record.decider = Bounded(std::move(record.decider));
    record.category = Bounded(std::move(record.category));
    record.detail = Bounded(std::move(record.detail));
    record.reason = Bounded(std::move(record.reason));

    // Refused content is never written. The check runs again here so that no caller,
    // present or future, can route a secret into this file by mislabelling the outcome.
    if (record.outcome == DecisionOutcome::Refused)
    {
        record.detail.clear();
    }
    if (memory::ContainsSensitiveContent(record.detail))
    {
        record.detail.clear();
        record.reason = Withheld;
    }
    if (memory::ContainsSensitiveContent(record.reason) || memory::ContainsSensitiveContent(record.category))
    {
        record.category.clear();
        record.reason = Withheld;
    }

    records.push_back(record);
    if (PruneLocked(now))
    {
        return RewriteLocked();
    }

    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream output(file, std::ios::app);
    if (!output.is_open())
    {
        return false;
    }
    output << ToJson(record).dump(-1, ' ', false, json::error_handler_t::replace) << '\n';
    return output.good();
}

std::vector<DecisionRecord> DecisionJournal::Recent(const DecisionQuery& query) const
{
    std::lock_guard lock(mutex);
    const std::int64_t activeFrom = Now() - static_cast<std::int64_t>(DecisionActiveDays) * SecondsPerDay;
    std::vector<DecisionRecord> selected;
    for (auto record = records.rbegin(); record != records.rend() && selected.size() < query.limit; ++record)
    {
        if (!query.includeArchived && !record->flagged && record->epochSeconds < activeFrom)
        {
            continue;
        }
        if (query.outcome && record->outcome != *query.outcome)
        {
            continue;
        }
        if (!query.kind.empty() && record->kind != query.kind)
        {
            continue;
        }
        selected.push_back(*record);
    }
    return selected;
}

bool DecisionJournal::SetFlag(const std::string& id, const bool flagged)
{
    std::lock_guard lock(mutex);
    const auto found = std::find_if(records.begin(), records.end(), [&id](const DecisionRecord& record) { return record.id == id; });
    if (found == records.end())
    {
        return false;
    }
    if (found->flagged == flagged)
    {
        return true;
    }
    found->flagged = flagged;
    return RewriteLocked();
}

} // namespace revia::diagnostics
