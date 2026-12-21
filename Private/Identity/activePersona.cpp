#include "Identity/activePersona.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <utility>

namespace revia::identity
{

namespace
{
constexpr const char* DefaultName = "Revia";

std::mutex& NameMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::string& Name()
{
    static std::string name = DefaultName;
    return name;
}
}

void SetActivePersonaName(std::string name)
{
    std::lock_guard lock(NameMutex());
    Name() = name.empty() ? std::string(DefaultName) : std::move(name);
}

std::string ActivePersonaName()
{
    std::lock_guard lock(NameMutex());
    return Name();
}

std::string ActivePersonaLabel()
{
    std::string label = ActivePersonaName();
    std::transform(label.begin(), label.end(), label.begin(), [](const unsigned char character)
    {
        return static_cast<char>(std::tolower(character));
    });
    return label;
}

} // namespace revia::identity
