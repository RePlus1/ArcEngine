#pragma once

#include <Arc/Runtime/Event.h>

#include <SDL3/SDL_events.h>

#include <optional>

namespace Arc::Player
{
[[nodiscard]] std::optional<Runtime::Event> translateSdlEvent(
    const SDL_Event& event,
    SDL_WindowID windowId);
}
