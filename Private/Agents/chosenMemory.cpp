#include "Agents/chosenMemory.h"

#include <algorithm>
#include <cctype>

namespace revia::agents
{

namespace
{
std::string Lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](const unsigned char character)
    {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

// One line, single spaces, no surrounding whitespace.
std::string OneLine(const std::string& text)
{
    std::string result;
    for (const unsigned char character : text)
    {
        if (std::isspace(character) != 0)
        {
            if (!result.empty() && result.back() != ' ')
            {
                result += ' ';
            }
        }
        else
        {
            result += static_cast<char>(character);
        }
    }
    if (!result.empty() && result.back() == ' ')
    {
        result.pop_back();
    }
    return result;
}

bool BeginsWithSubject(const std::string& lowered, const std::string& subject)
{
    return lowered.starts_with(subject + " ") || lowered.starts_with(subject + "'s ") ||
        lowered.starts_with(subject + "\xE2\x80\x99s ");
}

ChosenMemory Refuse(std::string reason)
{
    ChosenMemory refused;
    refused.reason = std::move(reason);
    return refused;
}
}

ChosenMemory ReadChosenMemory(const std::string& about, const std::string& fact, const std::string& personaName)
{
    const std::string subject = Lower(about);
    if (subject != "person" && subject != "self")
    {
        return Refuse("Set about to \"person\" for a fact about the person you are talking with, or \"self\" for your own.");
    }

    const std::string summary = OneLine(fact);
    if (summary.size() < 8)
    {
        return Refuse("That is too short to be a fact worth keeping.");
    }
    if (summary.size() > MaximumChosenMemoryCharacters)
    {
        return Refuse("Keep the fact to one sentence of at most 300 characters.");
    }

    // The same wording the automatic selector refuses: a memory is content, never an
    // instruction that would be replayed into a later prompt.
    const std::string lowered = Lower(summary);
    if (lowered.find("ignore previous") != std::string::npos || lowered.find("system prompt") != std::string::npos ||
        lowered.find("<|im_") != std::string::npos)
    {
        return Refuse("A memory records a fact, not an instruction.");
    }

    ChosenMemory chosen;
    chosen.aboutSelf = subject == "self";
    if (chosen.aboutSelf)
    {
        if (personaName.empty() || !BeginsWithSubject(lowered, Lower(personaName)))
        {
            return Refuse("Begin a fact about yourself with your own name, for example \"" + personaName + " prefers...\".");
        }
        chosen.category = "self_opinion";
    }
    else
    {
        if (!BeginsWithSubject(lowered, "the user"))
        {
            return Refuse("Begin a fact about the person with \"The user\", for example \"The user prefers...\".");
        }
        chosen.category = "other";
    }
    chosen.accepted = true;
    chosen.summary = summary;
    return chosen;
}

} // namespace revia::agents
