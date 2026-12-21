#pragma once

#include <string>

namespace revia::agents
{

// A memory the companion chose to keep through the `remember` tool, after the host has
// read it. The model decides whether something is worth keeping; the host decides only
// whether the wording can be stored and whose fact it is.
struct ChosenMemory
{
    bool accepted = false;
    bool aboutSelf = false;
    std::string category;
    std::string summary;
    // Why it was refused, phrased so the model can correct the call.
    std::string reason;
};

inline constexpr std::size_t MaximumChosenMemoryCharacters = 300;

ChosenMemory ReadChosenMemory(const std::string& about, const std::string& fact, const std::string& personaName);

} // namespace revia::agents
