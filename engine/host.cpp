// host.cpp — the one place the engine talks to the operating system about itself.
#include "host.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

// Windows classes a console process with no window as background work and throttles it: on a
// hybrid CPU it is confined to the efficiency cores, whatever else is already running there.
// Measured 2026-12-23 (i7-13620H), five simulated minutes under --summary: 0.9s with the
// throttling declined, 2.5s without on a quiet machine, 17s with other programs filling the
// efficiency cores while the performance cores sat idle. Every engine the game starts (a matchday,
// a recording, a live match) is such a process. Results do not depend on it, only the time.
void hostRunAtFullSpeed() {
    PROCESS_POWER_THROTTLING_STATE s{};
    s.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    s.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    s.StateMask = 0;   // controlled, and off
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &s, sizeof s);   // best effort
}
#else
void hostRunAtFullSpeed() {}
#endif
