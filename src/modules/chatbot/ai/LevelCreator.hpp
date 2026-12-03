#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace eclipse::ai {
    // Returns a local response when the message belongs to the editor builder.
    // A null optional means that the message is not a Level Creator command.
    std::optional<std::string> processLevelCreatorCommand(std::string_view input, bool russian);
}
