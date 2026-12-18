#ifndef XENONFIN_PLATFORM_INPUT_H
#define XENONFIN_PLATFORM_INPUT_H

#include "ui/screen_model.h"

namespace input
{
    void Init();

    // Polls controllers 0-3 and returns the first connected pad. The exit
    // gesture is Back+Start held for 500 ms.
    void Poll(ui::InputSnapshot& out, bool& exitRequested);
}

#endif // XENONFIN_PLATFORM_INPUT_H
