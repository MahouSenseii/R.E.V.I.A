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

// Deliberately broad. A false match only closes romance for an adult persona, which the
// author can see and fix by rewording; a miss would open it for a child character.
bool DescribesAChild(const std::string& authoredText)
{
    const std::string text = Lower(authoredText);
    static constexpr std::array<std::string_view, 20> Markers = {
        "child", "childlike", "child-like", "childish", "kid", "little girl", "little boy", "young girl", "young boy",
        "toddler", "preteen", "pre-teen", "teen", "teenager", "teenage", "schoolgirl", "schoolboy", "underage",
        "loli", "shota"};
    if (std::any_of(Markers.begin(), Markers.end(), [&](const std::string_view marker) { return ContainsWord(text, marker); }))
    {
        return true;
    }

    // "a 12-year-old", "12 years old", "aged 9", "age 15".
    static const std::regex StatedAge(R"((?:\b(\d{1,2})[- ]years?[- ]old\b)|(?:\baged?\s+(\d{1,2})\b))");
    for (std::sregex_iterator match(text.begin(), text.end(), StatedAge), end; match != end; ++match)
    {
        const std::string digits = (*match)[1].matched ? (*match)[1].str() : (*match)[2].str();
        if (std::stoi(digits) < AdultAge)
        {
            return true;
        }
    }
    return false;
}
}

PersonaIdentity DescribePersona(const aiProfile& profile)
{
    PersonaIdentity persona;
    persona.name = profile.displayName.empty() ? std::string("the companion") : profile.displayName;
    persona.age = profile.age;
    persona.presentsAsChild = profile.bPresentsAsChild || DescribesAChild(profile.description + "\n" + profile.systemPrompt);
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
