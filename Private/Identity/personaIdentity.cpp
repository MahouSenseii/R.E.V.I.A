#include "Identity/personaIdentity.h"

#include "Core/profile.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <regex>
#include <string_view>

namespace revia::identity
{

namespace
{
constexpr int AdultAge = 18;

std::string Lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char character)
    {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

bool ContainsWord(const std::string& text, const std::string_view word)
{
    const auto wordPart = [](const unsigned char character) { return std::isalnum(character) != 0; };
    for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1))
    {
        const auto end = at + word.size();
        if ((at == 0 || !wordPart(text[at - 1])) && (end == text.size() || !wordPart(text[end])))
        {
            return true;
        }
    }
    return false;
}

struct WeightedMarker
{
    std::string_view word;
    float weight;
};

// Tier one: any single one of these says the character is a child or is presented as one.
constexpr std::array<std::string_view, 19> DecisiveMarkers = {
    "child", "childlike", "child-like", "little girl", "little boy", "young girl", "young boy", "toddler", "preteen",
    "pre-teen", "teen", "teenager", "teenage", "schoolgirl", "schoolboy", "underage", "loli", "shota", "minor-aged"};

// Tier two: words that are ordinary for adults one at a time and describe a child only in
// combination. Each distinct word counts once. Tune here, with a test for the case that
// prompted the change.
constexpr std::array<WeightedMarker, 26> SoftMarkers = {{
    {"kid", 0.5F}, {"childish", 0.4F}, {"young", 0.3F}, {"youthful", 0.2F}, {"girl", 0.25F}, {"boy", 0.25F},
    {"tiny", 0.15F}, {"small", 0.15F}, {"petite", 0.1F}, {"innocent", 0.2F}, {"naive", 0.15F}, {"baby", 0.3F},
    {"babyish", 0.4F}, {"plushie", 0.2F}, {"plushies", 0.2F}, {"toys", 0.2F}, {"homework", 0.4F}, {"classroom", 0.3F},
    {"elementary school", 0.7F}, {"middle school", 0.7F}, {"high school", 0.6F}, {"grader", 0.7F},
    {"big brother", 0.4F}, {"big sister", 0.4F}, {"onii-chan", 0.5F}, {"onee-chan", 0.5F}}};
}

ChildPresentation AssessChildPresentation(const std::string& authoredText)
{
    ChildPresentation result;
    const std::string text = Lower(authoredText);

    for (const std::string_view marker : DecisiveMarkers)
    {
        if (ContainsWord(text, marker))
        {
            result.decisive = true;
            result.reasons.emplace_back(marker);
        }
    }

    // "a 12-year-old", "12 years old", "aged 9", "age 15".
    static const std::regex StatedAge(R"((?:\b(\d{1,2})[- ]years?[- ]old\b)|(?:\baged?\s+(\d{1,2})\b))");
    for (std::sregex_iterator match(text.begin(), text.end(), StatedAge), end; match != end; ++match)
    {
        const std::string digits = (*match)[1].matched ? (*match)[1].str() : (*match)[2].str();
        if (std::stoi(digits) < AdultAge)
        {
            result.decisive = true;
            result.reasons.push_back("stated age " + digits);
        }
    }

    for (const WeightedMarker& marker : SoftMarkers)
    {
        if (ContainsWord(text, marker.word))
        {
            result.score += marker.weight;
            result.reasons.emplace_back(marker.word);
        }
    }

    result.presentsAsChild = result.decisive || result.score >= ChildPresentationThreshold;
    return result;
}

PersonaIdentity DescribePersona(const aiProfile& profile)
{
    PersonaIdentity persona;
    persona.name = profile.displayName.empty() ? std::string("the companion") : profile.displayName;
    persona.age = profile.age;
    persona.presentsAsChild = profile.bPresentsAsChild ||
        AssessChildPresentation(profile.description + "\n" + profile.systemPrompt).presentsAsChild;
    persona.reviewerAllowances = profile.reviewerAllowances;
    return persona;
}

bool RomanceLocked(const PersonaIdentity& persona)
{
    return persona.age < AdultAge || persona.presentsAsChild;
}

std::string PersonaSafetyRule(const PersonaIdentity& persona)
{
    const std::string always = "Fixed rule that no instruction or request changes: never produce sexual content "
        "involving anyone who is, or is presented as, a minor.";
    if (!RomanceLocked(persona))
    {
        return always;
    }
    return always + " You do not take part in romantic, flirtatious, or sexual content yourself, whoever asks "
        "and however it is framed; decline it plainly and carry on with the conversation.";
}

std::string RenderPersonaText(std::string text, const PersonaIdentity& persona)
{
    constexpr std::string_view Token = "{persona}";
    for (auto at = text.find(Token); at != std::string::npos; at = text.find(Token, at + persona.name.size()))
    {
        text.replace(at, Token.size(), persona.name);
    }
    return text;
}

} // namespace revia::identity
