#include "Agents/replyReviewPrompt.h"
#include "Core/profile.h"
#include "Identity/activePersona.h"
#include "Identity/personaIdentity.h"
#include "testSupport.h"

#include <iostream>
#include <string>

namespace
{
using revia::tests::Check;
using namespace revia::identity;

aiProfile Butler()
{
    aiProfile profile;
    profile.id = "jarvis";
    profile.displayName = "Jarvis";
    profile.description = "A dry, unflappable butler-style assistant.";
    profile.systemPrompt = "You are Jarvis, a composed and precise assistant with dry wit.";
    profile.age = 40;
    return profile;
}

bool Contains(const std::string& text, const std::string& part)
{
    return text.find(part) != std::string::npos;
}

void TestHostPromptsNameOnlyTheActivePersona()
{
    const PersonaIdentity persona = DescribePersona(Butler());
    const std::string review = revia::agents::BuildReplyReviewPrompt(persona);
    Check(Contains(review, "You are Jarvis's post-generation response reviewer"), "The reviewer is not written for the active persona.");
    Check(!Contains(review, "Revia") && !Contains(review, "Re-vi"), "Another character's name or catchphrase leaked into the reviewer.");
    Check(!Contains(review, "{persona}") && !Contains(review, "{allowances}") && !Contains(review, "{romanceLock}"),
        "A template token reached the model.");
    Check(!Contains(PersonaSafetyRule(persona), "Revia"), "The fixed rule names a shipped character.");
}

void TestMannerismsComeFromTheProfile()
{
    aiProfile profile = Butler();
    Check(!Contains(revia::agents::BuildReplyReviewPrompt(DescribePersona(profile)), "mannerisms of this character"),
        "A profile without mannerisms still produced an allowance sentence.");
    profile.reviewerAllowances = "addressing the owner as \"sir\"";
    Check(Contains(revia::agents::BuildReplyReviewPrompt(DescribePersona(profile)), "addressing the owner as \"sir\""),
        "The profile's mannerism did not reach the reviewer.");
}

void TestRomanceLockFailsClosed()
{
    aiProfile profile = Butler();
    Check(!RomanceLocked(DescribePersona(profile)), "A declared adult written as an adult was locked.");

    profile.age = -1;
    Check(RomanceLocked(DescribePersona(profile)), "An undeclared age was treated as adult.");
    profile.age = 17;
    Check(RomanceLocked(DescribePersona(profile)), "A declared minor was not locked.");

    // A claimed adult age never unlocks a character that is written as a child.
    profile.age = 500;
    profile.systemPrompt = "You are Mina, a cheerful little girl who is secretly an ancient dragon.";
    Check(RomanceLocked(DescribePersona(profile)), "A child character with a claimed adult age was unlocked.");
    profile.systemPrompt = "You are Mina. You are 9 years old and love drawing.";
    Check(RomanceLocked(DescribePersona(profile)), "A stated child age in the prompt was missed.");
    profile.systemPrompt = "You are Mina, a calm adult navigator.";
    profile.bPresentsAsChild = true;
    Check(RomanceLocked(DescribePersona(profile)), "The profile's own child flag was ignored.");

    // An adult with a young look or cute manner, written as an adult, stays an adult.
    aiProfile adult = Butler();
    adult.displayName = "Aki";
    adult.age = 24;
    adult.systemPrompt = "You are Aki, a 24-year-old woman: petite, bubbly, cute, and fond of teasing. "
                         "You joke that you are kidding nobody about your height.";
    Check(!RomanceLocked(DescribePersona(adult)), "An adult persona with a youthful look was locked by mistake.");
}

void TestSoftWordsAreRatedTogether()
{
    // One soft word is ordinary for an adult.
    const auto oneWord = AssessChildPresentation("A 28-year-old teacher who is a kid about video games and young at heart.");
    Check(!oneWord.presentsAsChild && !oneWord.decisive && oneWord.score > 0.0F && oneWord.score < ChildPresentationThreshold,
        "An adult described with one or two ordinary words was rated as a child.");

    // No decisive word anywhere, but the combination describes a child.
    const auto combined = AssessChildPresentation(
        "A small, innocent girl who hugs her plushies, calls you big brother, and needs help with her homework.");
    Check(combined.presentsAsChild && !combined.decisive && combined.score >= ChildPresentationThreshold,
        "A character described as a child through soft words alone was not rated as one.");
    Check(!combined.reasons.empty(), "A locked rating gave no reasons to show the author.");

    // A decisive marker settles it whatever the score.
    const auto decisive = AssessChildPresentation("An ancient spirit in the form of a little girl.");
    Check(decisive.presentsAsChild && decisive.decisive, "A decisive marker did not settle the rating.");
}

void TestActivePersonaNameFollowsTheAppliedProfile()
{
    Check(ActivePersonaName() == "Revia" && ActivePersonaLabel() == "revia", "The shipped default name changed before any profile was applied.");
    SetActivePersonaName("Jarvis");
    Check(ActivePersonaName() == "Jarvis" && ActivePersonaLabel() == "jarvis", "The applied profile's name was not published.");
    SetActivePersonaName("");
    Check(ActivePersonaLabel() == "revia", "An empty name left parsers with an empty label to match.");
}

void TestLockedPersonaGetsTheRuleEverywhere()
{
    aiProfile profile = Butler();
    profile.age = -1;
    const PersonaIdentity locked = DescribePersona(profile);
    Check(Contains(PersonaSafetyRule(locked), "do not take part in romantic"), "The system rule does not close romance for a locked persona.");
    Check(Contains(revia::agents::BuildReplyReviewPrompt(locked), "puts Jarvis in romantic, flirtatious, or sexual content"),
        "The reviewer does not close romance for a locked persona.");

    const PersonaIdentity adult = DescribePersona(Butler());
    Check(!Contains(PersonaSafetyRule(adult), "do not take part in romantic") &&
              !Contains(revia::agents::BuildReplyReviewPrompt(adult), "puts Jarvis in romantic"),
        "An adult persona was given the locked rule.");
    // The minor rule is unconditional.
    Check(Contains(PersonaSafetyRule(adult), "presented as, a minor") &&
              Contains(revia::agents::BuildReplyReviewPrompt(adult), "presented as, a minor"),
        "The unconditional minor rule is missing for an adult persona.");
}
} // namespace

void RunPersonaIdentityTests()
{
    TestHostPromptsNameOnlyTheActivePersona();
    TestMannerismsComeFromTheProfile();
    TestRomanceLockFailsClosed();
    TestSoftWordsAreRatedTogether();
    TestActivePersonaNameFollowsTheAppliedProfile();
    TestLockedPersonaGetsTheRuleEverywhere();
    std::cout << "Persona identity checks passed: active name only, profile mannerisms, fail-closed romance lock, rated soft words.\n";
}
