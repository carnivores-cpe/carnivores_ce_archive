
#include "Hunt.h"

// Single-player build: the secondary irrKlang engine is not used, but
// PlaySound2d must still produce sound - gunshots, dino calls, melee
// hits and console typing all route through it. Play through the main
// A_SOFT backend instead (same path the preloaded TSFX sounds use):
// load the WAV once (cached by filename) and AddVoice it.

bool InitSoundEngine()
{
    PrintLog("Secondary irrKlang audio disabled (A_SOFT backend used).\n");
    return false;
}

void ShutdownSoundEngine()
{
    // No secondary audio engine was initialized.
}

void PlaySound2d(char fname[128])
{
    struct CacheEntry { char name[128]; TSFX fx; };
    static CacheEntry cache[32];
    static int cacheCount = 0;

    for (int i = 0; i < cacheCount; i++) {
        if (!strcmp(cache[i].name, fname)) {
            if (cache[i].fx.lpData)
                AddVoicev(cache[i].fx.length, cache[i].fx.lpData, 256);
            return;
        }
    }
    if (cacheCount >= 32) return;

    // Probe first: LoadWav halts on a missing file, and a missing
    // optional SFX must stay silent rather than kill the game.
    HANDLE h = CreateFile(fname, GENERIC_READ, FILE_SHARE_READ, NULL,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    CloseHandle(h);

    CacheEntry& e = cache[cacheCount++];
    strncpy(e.name, fname, 127);
    e.name[127] = 0;
    e.fx.lpData = NULL;
    e.fx.length = 0;
    LoadWav(fname, e.fx);
    if (e.fx.lpData)
        AddVoicev(e.fx.length, e.fx.lpData, 256);
}
