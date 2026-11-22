// Process memory for the toolbar readout (kept out of the JUCE headers to avoid windows.h clashes).
#include <windows.h>
#include <psapi.h>
#include <cstddef>

std::size_t processPrivateBytes()
{
    PROCESS_MEMORY_COUNTERS_EX pmc {};
    pmc.cb = sizeof (pmc);
    if (K32GetProcessMemoryInfo (GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&pmc), sizeof (pmc)))
        return (std::size_t) pmc.PrivateUsage;
    return 0;
}
