#pragma once

#include <string>
#include <vector>

struct aiProfile;

namespace revia::identity
{

// Who the active profile says the companion is, reduced to what host-authored prompts
// need. Host prompts take the name and the age decision from here instead of naming one
// shipped character, so any authored persona is described and judged by the same text.
struct PersonaIdentity
{
    std::string name;
    // Declared age in years, or -1 when the profile states none.
    int age = -1;
    // Declared by the profile, or read from how the profile describes the character.
    bool presentsAsChild = false;
    // Persona-specific mannerisms the reply reviewer should let through.
    std::string reviewerAllowances;
};

// How strongly authored text presents the character as a child. Decisive markers settle
// it alone; softer words add up to a score that is compared with the threshold. The
// reasons are kept so an author can be shown why a profile was locked.
inline constexpr float ChildPresentationThreshold = 1.0F;

struct ChildPresentation
{
    bool presentsAsChild = false;
    bool decisive = false;
    float score = 0.0F;
    std::vector<std::string> reasons;
};

ChildPresentation AssessChildPresentation(const std::string& authoredText);

PersonaIdentity DescribePersona(const aiProfile& profile);

// True when romantic and sexual content is closed for this persona. Fails closed: an
// undeclared age, an age under eighteen, or a character authored as a child each lock it.
// A declared adult age never unlocks a character that is written as a child.
bool RomanceLocked(const PersonaIdentity& persona);

// The fixed sentence appended to the authored system prompt. It is host text, not profile
// text, so a profile cannot remove or reword it.
std::string PersonaSafetyRule(const PersonaIdentity& persona);

// Replaces every "{persona}" in host-authored text with the persona's name.
std::string RenderPersonaText(std::string text, const PersonaIdentity& persona);

} // namespace revia::identity
