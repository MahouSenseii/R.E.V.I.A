#pragma once

#include "LLM/toolCall.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace revia::llm
{

// Where a tool call written out as text begins, or npos. Text from there on is held back
// while a reply streams, because it is not something to say.
[[nodiscard]] std::size_t WrittenToolCallStart(const std::string& text);

// A server normally turns <tool_call> markup into structured calls. When it does not
// recognise one, the markup arrives as part of the reply: Revia would read it aloud, and the
// tool would never run. This takes every complete call to an offered tool out of `text` and
// returns it, in either form the Qwen models write. A cut-short call at the end is removed.
// Markup naming a tool that was not offered is left alone: it may be an example someone
// asked for. Each call is still validated like any other.
[[nodiscard]] std::vector<ToolCall> TakeWrittenToolCalls(std::string& text, const std::function<bool(const std::string&)>& offered);

}
