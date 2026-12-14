
#include "Hunt.h"

// Single-player Windows build.
// The secondary irrKlang audio engine is disabled.

bool InitSoundEngine()
{
    PrintLog("Secondary irrKlang audio disabled.\n");
    return false;
}

void ShutdownSoundEngine()
{
    // No secondary audio engine was initialized.
}

void PlaySound2d(char fname[128])
{
    // Optional secondary sound playback disabled.
}
