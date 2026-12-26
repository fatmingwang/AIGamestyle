#pragma once
#include <QString>

// ComfyLive.exe --curve-speed=track: how long each action of the Curves tab takes, on a hidden window as large as a 4K
// screen shows it. Exit 0: all fast enough. Run it alone: other work on the PC makes its numbers worse.
namespace CurveSpeed {
int run(const QString& track);
}
