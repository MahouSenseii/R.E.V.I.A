#pragma once

#include <string>

namespace revia::identity
{

// The display name of the profile the session is currently running. Text parsers and
// host-authored guidance that sit far from the session read it here instead of assuming
// one shipped character. It holds the shipped default until a profile is applied.
void SetActivePersonaName(std::string name);

std::string ActivePersonaName();

// Lower-cased, for matching against normalized input or reply text. Never empty.
std::string ActivePersonaLabel();

} // namespace revia::identity
