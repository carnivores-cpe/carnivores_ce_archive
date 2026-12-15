// Single-player build: RakNet is intentionally excluded.
// This file replaces CE_Network.cpp in the modern Windows project.

#include "Hunt.h"

void InitNetwork()
{
    // CE_Game.cpp enables networking during normal initialization.
    // Force it off for this single-player build.
    NetworkEnabled = false;

    PrintLog("Networking disabled: single-player build.\n");
}

void DestroyNetwork()
{
    // No network subsystem was initialized.
}
