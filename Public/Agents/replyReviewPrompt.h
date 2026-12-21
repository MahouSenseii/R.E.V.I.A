#pragma once

#include <string>

namespace revia::identity
{
struct PersonaIdentity;
}

namespace revia::agents
{

// The system instruction for the post-generation reply reviewer, written for whichever
// persona is active. Runtime ground truth is appended by the caller.
std::string BuildReplyReviewPrompt(const identity::PersonaIdentity& persona);

} // namespace revia::agents
