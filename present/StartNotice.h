// What an app hands Biscotti::App::checkStart when its engine's start fails: the reason drawn on
// both screens as the cover (showNotice) and the screen's frames while it's held. The screen has to
// be started and outlive the call.
//
// Internal.

#pragma once

#include "BiscottiApp.h"
#include "IdleScreen.h"
#include "Screen.h"

#include <string>
#include <utility>

namespace Present {

inline Biscotti::StartFailure startFailure(Screen& screen, std::string reason)
{
    Biscotti::StartFailure failure;
    failure.reason = std::move(reason);
    failure.show = [&screen](const std::string& headline, const std::string& why, const std::string& hint) { showNotice(screen, headline, why, hint); };
    failure.frame = [&screen] { screen.frame(); };
    return failure;
}

} // namespace Present
