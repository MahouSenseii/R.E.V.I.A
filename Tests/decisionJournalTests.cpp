#include "Diagnostics/decisionJournal.h"
#include "testSupport.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace
{
using revia::tests::Check;
using namespace revia::diagnostics;

constexpr std::int64_t Day = 24 * 60 * 60;
constexpr std::int64_t Start = 1'800'000'000;

DecisionRecord Memory(const DecisionOutcome outcome, std::string detail, std::string reason, std::string decider = "selector")
{
    DecisionRecord record;
    record.decider = std::move(decider);
    record.outcome = outcome;
    record.category = "preference";
    record.detail = std::move(detail);
    record.reason = std::move(reason);
    return record;
}

std::string FileText(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

void TestDecisionsSurviveARestartNewestFirst()
{
    revia::tests::ScopedTestDirectory directory;
    const auto file = directory.root / "Diagnostics" / "decisions.jsonl";
    std::int64_t now = Start;
    {
        DecisionJournal journal(file, [&now] { return now; });
        Check(journal.Record(Memory(DecisionOutcome::Saved, "The user prefers mint tea.", "Standing preference.")),
            "A decision could not be written.");
        now += 60;
        Check(journal.Record(Memory(DecisionOutcome::Skipped, "", "A passing remark.", "companion")), "A second decision could not be written.");
    }
    DecisionJournal reopened(file, [&now] { return now; });
    const auto rows = reopened.Recent();
    Check(rows.size() == 2 && rows[0].outcome == DecisionOutcome::Skipped && rows[0].decider == "companion" &&
              rows[1].detail == "The user prefers mint tea." && !rows[0].id.empty() && rows[0].id != rows[1].id,
        "Decisions were lost, reordered or left without an id across a restart.");

    DecisionQuery savedOnly;
    savedOnly.outcome = DecisionOutcome::Saved;
    Check(reopened.Recent(savedOnly).size() == 1, "Filtering by outcome returned the wrong rows.");
}

void TestRefusedAndSensitiveTextNeverReachesDisk()
{
    revia::tests::ScopedTestDirectory directory;
    const auto file = directory.root / "decisions.jsonl";
    DecisionJournal journal(file, [] { return Start; });

    // A caller that passes refused content anyway: the journal drops it.
    (void)journal.Record(Memory(DecisionOutcome::Refused, "REFUSED_CONTENT_SENTINEL", "Sensitive content is never stored."));
    // A caller that mislabels a secret as saved: the journal withholds it.
    (void)journal.Record(Memory(DecisionOutcome::Saved, "The user's password is hunter2-SECRET_SENTINEL.", "Fixture."));

    const std::string onDisk = FileText(file);
    Check(onDisk.find("REFUSED_CONTENT_SENTINEL") == std::string::npos, "Refused content was written to the journal.");
    Check(onDisk.find("SECRET_SENTINEL") == std::string::npos, "A secret was written to the journal.");

    const auto rows = journal.Recent();
    Check(rows.size() == 2 && rows[1].outcome == DecisionOutcome::Refused && rows[1].detail.empty() &&
              rows[1].reason == "Sensitive content is never stored.",
        "A refusal lost its reason or kept its content.");
    Check(rows[0].detail.empty() && rows[0].reason.find("Withheld") != std::string::npos, "A withheld record does not say that it was withheld.");
}

void TestThirtyDaysCurrentSixMonthsArchivedAndFlagsStayVisible()
{
    revia::tests::ScopedTestDirectory directory;
    const auto file = directory.root / "decisions.jsonl";
    std::int64_t now = Start;
    DecisionJournal journal(file, [&now] { return now; });
    (void)journal.Record(Memory(DecisionOutcome::Saved, "The user owns a green Civic.", "Old."));
    (void)journal.Record(Memory(DecisionOutcome::Failed, "", "The model was unavailable."));
    const std::string watched = journal.Recent()[0].id;

    now += 40 * Day;
    (void)journal.Record(Memory(DecisionOutcome::Saved, "The user moved to Oslo.", "Recent."));
    Check(journal.Recent().size() == 1, "A decision older than thirty days stayed in the current view.");
    DecisionQuery everything;
    everything.includeArchived = true;
    Check(journal.Recent(everything).size() == 3, "The archive lost decisions younger than six months.");

    Check(journal.SetFlag(watched, true) && !journal.SetFlag("no-such-id", true), "Flagging did not find the right record.");
    const auto current = journal.Recent();
    Check(current.size() == 2 && current[1].flagged && current[1].outcome == DecisionOutcome::Failed,
        "A flagged decision did not stay in the current view.");
    Check(DecisionJournal(file, [&now] { return now; }).Recent().size() == 2, "A flag did not survive a restart.");

    now += 150 * Day;
    (void)journal.Record(Memory(DecisionOutcome::Skipped, "", "Later."));
    const auto kept = journal.Recent(everything);
    Check(kept.size() == 2 && kept[1].detail == "The user moved to Oslo.",
        "Decisions older than six months were kept, or younger ones were removed.");
    Check(FileText(file).find("green Civic") == std::string::npos, "A removed decision is still in the file.");
}

void TestADamagedLineDoesNotHideTheRest()
{
    revia::tests::ScopedTestDirectory directory;
    const auto file = directory.root / "decisions.jsonl";
    {
        DecisionJournal journal(file, [] { return Start; });
        (void)journal.Record(Memory(DecisionOutcome::Saved, "The user likes jazz.", "Fixture."));
    }
    {
        std::ofstream damage(file, std::ios::app);
        damage << "{not json\n";
    }
    DecisionJournal journal(file, [] { return Start; });
    (void)journal.Record(Memory(DecisionOutcome::Skipped, "", "After the damage."));
    Check(journal.Recent().size() == 2, "One damaged line hid the decisions around it.");
}
} // namespace

void RunDecisionJournalTests()
{
    TestDecisionsSurviveARestartNewestFirst();
    TestRefusedAndSensitiveTextNeverReachesDisk();
    TestThirtyDaysCurrentSixMonthsArchivedAndFlagsStayVisible();
    TestADamagedLineDoesNotHideTheRest();
    std::cout << "Decision journal checks passed: restart, refused text withheld, thirty-day view, six-month archive, flags.\n";
}
