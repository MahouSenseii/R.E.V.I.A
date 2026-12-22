#include "LLM/writtenToolCalls.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string_view>

namespace revia::llm
{
namespace
{
using Json = nlohmann::json;

constexpr std::string_view Open = "<tool_call>";
constexpr std::string_view Close = "</tool_call>";
constexpr std::size_t MaximumWrittenCalls = 8;

std::string Trim(const std::string_view text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string_view::npos ? std::string{} : std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

// One line break on each side belongs to the markup, the rest to the value.
std::string_view Unwrapped(std::string_view value)
{
    if (value.starts_with("\r\n"))
        value.remove_prefix(2);
    else if (value.starts_with('\n'))
        value.remove_prefix(1);
    if (value.ends_with('\n'))
        value.remove_suffix(1);
    if (value.ends_with('\r'))
        value.remove_suffix(1);
    return value;
}

// {"name": "calculator", "arguments": {"expression": "1+1"}}
std::optional<ToolCall> FromJson(const std::string& body)
{
    const Json parsed = Json::parse(body, nullptr, false);
    if (!parsed.is_object() || !parsed.contains("name") || !parsed["name"].is_string())
        return std::nullopt;
    const Json arguments = parsed.value("arguments", Json::object());
    if (!arguments.is_object())
        return std::nullopt;
    return ToolCall{{}, parsed["name"].get<std::string>(), arguments.dump(-1, ' ', false, Json::error_handler_t::replace)};
}

// <function=calculator> <parameter=expression> 1+1 </parameter> </function>
std::optional<ToolCall> FromTags(const std::string_view body)
{
    constexpr std::string_view Function = "<function=";
    constexpr std::string_view Parameter = "<parameter=";
    constexpr std::string_view EndParameter = "</parameter>";
    if (!body.starts_with(Function))
        return std::nullopt;
    const auto nameEnd = body.find('>');
    if (nameEnd == std::string_view::npos)
        return std::nullopt;
    ToolCall call;
    call.name = Trim(body.substr(Function.size(), nameEnd - Function.size()));
    Json arguments = Json::object();
    for (auto at = body.find(Parameter, nameEnd); at != std::string_view::npos;)
    {
        const auto keyEnd = body.find('>', at);
        const auto valueEnd = keyEnd == std::string_view::npos ? keyEnd : body.find(EndParameter, keyEnd);
        if (valueEnd == std::string_view::npos)
            return std::nullopt;
        const std::string key = Trim(body.substr(at + Parameter.size(), keyEnd - at - Parameter.size()));
        // Named twice, which value was meant is not the host's to choose.
        if (key.empty() || arguments.contains(key))
            return std::nullopt;
        arguments[key] = std::string(Unwrapped(body.substr(keyEnd + 1, valueEnd - keyEnd - 1)));
        at = body.find(Parameter, valueEnd);
    }
    call.arguments = arguments.dump(-1, ' ', false, Json::error_handler_t::replace);
    return call;
}

// The name in a call that was cut short, as far as it can be told.
std::string CutShortName(const std::string_view body)
{
    constexpr std::string_view Function = "<function=";
    const std::string text = Trim(body);
    if (!text.starts_with(Function))
        return {};
    const auto end = text.find('>');
    return end == std::string::npos ? std::string{} : Trim(std::string_view(text).substr(Function.size(), end - Function.size()));
}
}

std::size_t WrittenToolCallStart(const std::string& text)
{
    return text.find(Open);
}

std::vector<ToolCall> TakeWrittenToolCalls(std::string& text, const std::function<bool(const std::string&)>& offered)
{
    std::vector<ToolCall> calls;
    std::size_t at = text.find(Open);
    while (at != std::string::npos && calls.size() < MaximumWrittenCalls)
    {
        const std::size_t inside = at + Open.size();
        const std::size_t close = text.find(Close, inside);
        if (close == std::string::npos)
        {
            const std::string name = CutShortName(std::string_view(text).substr(inside));
            if (!name.empty() && offered(name))
                text.erase(at);
            break;
        }
        const std::string body = Trim(std::string_view(text).substr(inside, close - inside));
        auto call = body.starts_with('{') ? FromJson(body) : FromTags(body);
        if (!call || !offered(call->name))
        {
            at = text.find(Open, close);
            continue;
        }
        calls.push_back(std::move(*call));
        text.erase(at, close + Close.size() - at);
        at = text.find(Open, at);
    }
    if (const auto last = text.find_last_not_of(" \t\r\n"); last == std::string::npos)
        text.clear();
    else
        text.erase(last + 1);
    return calls;
}

}
