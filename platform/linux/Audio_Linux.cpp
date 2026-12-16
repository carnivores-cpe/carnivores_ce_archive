/*
 * Linux audio backend for the A_SOFT.DLL API (see engine/Audio_DLL.cpp
 * for the Windows dynamic-loading side and sound/Audio.cpp for the
 * original DirectSound software mixer whose semantics this mirrors):
 * mono 16-bit 22050 Hz voices with distance attenuation
 * k = 1224/(1224+d) beyond a 512-unit radius, a looping ambient bed
 * and a positional ambient loop. Implemented over OpenAL Soft, loaded
 * at runtime with dlopen so no -dev package is needed at build time;
 * if libopenal is absent the backend degrades to silence.
 */
#include "windows.h"
#undef fopen
#include <cstdlib>
#include <time.h>

#include <map>
#include <string>
#include <utility>



/* ---- minimal OpenAL declarations (avoid the -dev headers) ---- */
typedef unsigned int ALuint;
typedef int ALint;
typedef unsigned int ALenum;
typedef unsigned char ALboolean;
typedef float ALfloat;
typedef int ALsizei;
typedef void ALvoid;
typedef struct ALCdevice ALCdevice;
typedef struct ALCcontext ALCcontext;

#define AL_FORMAT_MONO16 0x1101
#define AL_BUFFER 0x1009
#define AL_SOURCE 0x1004
#define AL_LOOPING 0x1007
#define AL_POSITION 0x1004
#define AL_GAIN 0x100A
#define AL_PITCH 0x100B
#define AL_MIN_GAIN 0x100D
#define AL_MAX_GAIN 0x100E
#define AL_SOURCE_RELATIVE 0x202
#define AL_SOURCE_STATE 0x1010
#define AL_PLAYING 0x1012
#define AL_STOPPED 0x1014
#define AL_ORIENTATION 0x1011
#define AL_DISTANCE_MODEL 0xD000
#define AL_INVERSE_DISTANCE_CLAMPED 0xD002
#define AL_REFERENCE_DISTANCE 0x1020
#define AL_ROLLOFF_FACTOR 0x1021
#define AL_MAX_DISTANCE 0x1023
#define AL_TRUE 1
/* AL_FALSE is 0 */

#define ALC_DEVICE_SPECIFIER 0x1005
typedef const char* (*ALC_APIENTRY_pfn_ALCGETSTRING)(ALCdevice*, ALenum);
typedef ALCdevice* (*ALC_APIENTRY_pfn_ALCOPENDEVICE)(const char*);
typedef ALboolean (*ALC_APIENTRY_pfn_ALCCLOSEDEVICE)(ALCdevice*);
typedef ALCcontext* (*ALC_APIENTRY_pfn_ALCCREATECONTEXT)(ALCdevice*, const ALint*);
typedef ALboolean (*ALC_APIENTRY_pfn_ALCMAKECONTEXTCURRENT)(ALCcontext*);
typedef void (*ALC_APIENTRY_pfn_ALCDESTROYCONTEXT)(ALCcontext*);
typedef ALenum (*AL_APIENTRY_pfn_ALGENBUFFERS)(ALsizei, ALuint*);
typedef void (*AL_APIENTRY_pfn_ALDELETEBUFFERS)(ALsizei, const ALuint*);
typedef void (*AL_APIENTRY_pfn_ALBUFFERDATA)(ALuint, ALenum, const ALvoid*, ALsizei, ALsizei);
typedef ALenum (*AL_APIENTRY_pfn_ALGENSOURCES)(ALsizei, ALuint*);
typedef void (*AL_APIENTRY_pfn_ALDELETESOURCES)(ALsizei, const ALuint*);
typedef void (*AL_APIENTRY_pfn_ALSOURCEPLAY)(ALuint);
typedef void (*AL_APIENTRY_pfn_ALSOURCESTOP)(ALuint);
typedef void (*AL_APIENTRY_pfn_ALSOURCEI)(ALuint, ALenum, ALint);
typedef void (*AL_APIENTRY_pfn_ALSOURCEF)(ALuint, ALenum, ALfloat);
typedef void (*AL_APIENTRY_pfn_ALSOURCE3F)(ALuint, ALenum, ALfloat, ALfloat, ALfloat);
typedef void (*AL_APIENTRY_pfn_ALSOURCEFV)(ALuint, ALenum, const ALfloat*);
typedef void (*AL_APIENTRY_pfn_ALGETSOURCEI)(ALuint, ALenum, ALint*);
typedef void (*AL_APIENTRY_pfn_ALLISTENER3F)(ALenum, ALfloat, ALfloat, ALfloat);
typedef void (*AL_APIENTRY_pfn_ALLISTENERFV)(ALenum, const ALfloat*);
typedef void (*AL_APIENTRY_pfn_ALDISTANCEMODEL)(ALenum);
typedef ALenum (*AL_APIENTRY_pfn_ALGETERROR)(void);

static void* g_alLib = nullptr;
static ALC_APIENTRY_pfn_ALCOPENDEVICE p_alcOpenDevice = nullptr;
static ALC_APIENTRY_pfn_ALCCLOSEDEVICE p_alcCloseDevice = nullptr;
static ALC_APIENTRY_pfn_ALCCREATECONTEXT p_alcCreateContext = nullptr;
static ALC_APIENTRY_pfn_ALCMAKECONTEXTCURRENT p_alcMakeContextCurrent = nullptr;
static ALC_APIENTRY_pfn_ALCDESTROYCONTEXT p_alcDestroyContext = nullptr;
static AL_APIENTRY_pfn_ALGENBUFFERS p_alGenBuffers = nullptr;
static AL_APIENTRY_pfn_ALDELETEBUFFERS p_alDeleteBuffers = nullptr;
static AL_APIENTRY_pfn_ALBUFFERDATA p_alBufferData = nullptr;
static AL_APIENTRY_pfn_ALGENSOURCES p_alGenSources = nullptr;
static AL_APIENTRY_pfn_ALDELETESOURCES p_alDeleteSources = nullptr;
static AL_APIENTRY_pfn_ALSOURCEPLAY p_alSourcePlay = nullptr;
static AL_APIENTRY_pfn_ALSOURCESTOP p_alSourceStop = nullptr;
static AL_APIENTRY_pfn_ALSOURCEI p_alSourcei = nullptr;
static AL_APIENTRY_pfn_ALSOURCEF p_alSourcef = nullptr;
static AL_APIENTRY_pfn_ALSOURCE3F p_alSource3f = nullptr;
static AL_APIENTRY_pfn_ALSOURCEFV p_alSourcefv = nullptr;
static AL_APIENTRY_pfn_ALGETSOURCEI p_alGetSourcei = nullptr;
static AL_APIENTRY_pfn_ALLISTENER3F p_alListener3f = nullptr;
static AL_APIENTRY_pfn_ALLISTENERFV p_alListenerfv = nullptr;
static AL_APIENTRY_pfn_ALDISTANCEMODEL p_alDistanceModel = nullptr;
static AL_APIENTRY_pfn_ALGETERROR p_alGetError = nullptr;

static ALC_APIENTRY_pfn_ALCGETSTRING p_alcGetString = nullptr;
static ALCdevice* g_dev = nullptr;
static ALCcontext* g_ctx = nullptr;
static bool g_audioActive = false;

static const int MAX_CHANNEL = 32;
static ALuint g_voiceSources[MAX_CHANNEL];
static double g_srcStart[MAX_CHANNEL];
static float g_srcGain[MAX_CHANNEL];

static double mono_now()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}
static ALuint g_ambientSource = 0;
static ALuint g_ambient3dSource = 0;
static ALuint g_allSources[MAX_CHANNEL + 2];

static float g_camX = 1024, g_camY = 0, g_camZ = 0;
static float g_camAlpha = 0, g_camBeta = 0;

/* ambient bed state (mirrors sound/Audio.cpp AMBIENT handling) */
static const short* g_ambientData = nullptr;
static int g_ambientLen = 0;
static float g_ambientGain = 0.0f;       /* current (ramped) */
static float g_ambientTargetGain = 0.0f; /* avolume-scaled */

/* positional ambient loop state */
static const short* g_ambient3dData = nullptr;
static int g_ambient3dLen = 0;

static std::map<std::pair<const short*, int>, ALuint> g_bufferCache;
static pthread_mutex_t g_audioMutex = PTHREAD_MUTEX_INITIALIZER;

static bool load_openal()
{
    if (g_alLib) return p_alcOpenDevice != nullptr;
    const char* names[] = { "libopenal.so.1", "libopenal.so", nullptr };
    for (int i = 0; names[i]; i++) {
        g_alLib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
        if (g_alLib) break;
    }
    if (!g_alLib) return false;
    p_alcOpenDevice = (ALC_APIENTRY_pfn_ALCOPENDEVICE)dlsym(g_alLib, "alcOpenDevice");
    p_alcGetString = (ALC_APIENTRY_pfn_ALCGETSTRING)dlsym(g_alLib, "alcGetString");
    p_alcCloseDevice = (ALC_APIENTRY_pfn_ALCCLOSEDEVICE)dlsym(g_alLib, "alcCloseDevice");
    p_alcCreateContext = (ALC_APIENTRY_pfn_ALCCREATECONTEXT)dlsym(g_alLib, "alcCreateContext");
    p_alcMakeContextCurrent = (ALC_APIENTRY_pfn_ALCMAKECONTEXTCURRENT)dlsym(g_alLib, "alcMakeContextCurrent");
    p_alcDestroyContext = (ALC_APIENTRY_pfn_ALCDESTROYCONTEXT)dlsym(g_alLib, "alcDestroyContext");
    p_alGenBuffers = (AL_APIENTRY_pfn_ALGENBUFFERS)dlsym(g_alLib, "alGenBuffers");
    p_alDeleteBuffers = (AL_APIENTRY_pfn_ALDELETEBUFFERS)dlsym(g_alLib, "alDeleteBuffers");
    p_alBufferData = (AL_APIENTRY_pfn_ALBUFFERDATA)dlsym(g_alLib, "alBufferData");
    p_alGenSources = (AL_APIENTRY_pfn_ALGENSOURCES)dlsym(g_alLib, "alGenSources");
    p_alDeleteSources = (AL_APIENTRY_pfn_ALDELETESOURCES)dlsym(g_alLib, "alDeleteSources");
    p_alSourcePlay = (AL_APIENTRY_pfn_ALSOURCEPLAY)dlsym(g_alLib, "alSourcePlay");
    p_alSourceStop = (AL_APIENTRY_pfn_ALSOURCESTOP)dlsym(g_alLib, "alSourceStop");
    p_alSourcei = (AL_APIENTRY_pfn_ALSOURCEI)dlsym(g_alLib, "alSourcei");
    p_alSourcef = (AL_APIENTRY_pfn_ALSOURCEF)dlsym(g_alLib, "alSourcef");
    p_alSource3f = (AL_APIENTRY_pfn_ALSOURCE3F)dlsym(g_alLib, "alSource3f");
    p_alSourcefv = (AL_APIENTRY_pfn_ALSOURCEFV)dlsym(g_alLib, "alSourcefv");
    p_alGetSourcei = (AL_APIENTRY_pfn_ALGETSOURCEI)dlsym(g_alLib, "alGetSourcei");
    p_alListener3f = (AL_APIENTRY_pfn_ALLISTENER3F)dlsym(g_alLib, "alListener3f");
    p_alListenerfv = (AL_APIENTRY_pfn_ALLISTENERFV)dlsym(g_alLib, "alListenerfv");
    p_alDistanceModel = (AL_APIENTRY_pfn_ALDISTANCEMODEL)dlsym(g_alLib, "alDistanceModel");
    p_alGetError = (AL_APIENTRY_pfn_ALGETERROR)dlsym(g_alLib, "alGetError");
    return p_alcOpenDevice && p_alcCreateContext && p_alGenBuffers && p_alGenSources && p_alSourcePlay;
}

static ALuint get_buffer(const short* data, int lenBytes)
{
    auto key = std::make_pair(data, lenBytes);
    auto it = g_bufferCache.find(key);
    if (it != g_bufferCache.end()) return it->second;
    ALuint buf = 0;
    p_alGenBuffers(1, &buf);
    if (buf) p_alBufferData(buf, AL_FORMAT_MONO16, data, lenBytes, 22050);
    g_bufferCache[key] = buf;
    return buf;
}

/* Distance curve from the original mixer's CalcLRVolumes
 * (sound/Audio.cpp): d = dist - 512 (MIN_RADIUS); k = 1 inside the
 * radius, else 1224/(1224+d); beyond d=6000 an extra linear fade
 * reaches 0 at d=10000. Applied manually while the OpenAL distance
 * model is AL_NONE - stacking OpenAL's own inverse-distance
 * attenuation on top buried mid-range positional voices. */
#define AL_NONE 0xD005
static float dist_attenuation(float dist)
{
    float d = dist - 512.0f;
    float k = (d <= 0.0f) ? 1.0f : 1224.0f / (1224.0f + d);
    if (d > 6000.0f) {
        float f = (4000.0f - (d - 6000.0f)) / 4000.0f;
        k *= f < 0.0f ? 0.0f : f;
    }
    return k;
}

static void apply_listener()
{
    if (!g_audioActive) return;
    p_alListener3f(AL_POSITION, g_camX, g_camY, g_camZ);
    float ca = cosf(g_camAlpha), sa = sinf(g_camAlpha);
    float cb = cosf(g_camBeta), sb = sinf(g_camBeta);
    float fwd[3] = { sa * cb, -sb, -ca * cb };
    float up[3] = { sa * sb, cb, -ca * sb };
    float orient[6] = { fwd[0], fwd[1], fwd[2], up[0], up[1], up[2] };
    p_alListenerfv(AL_ORIENTATION, orient);
}

void WINAPI Audio_Restore()
{
    /* OpenAL context persists across focus changes; nothing to do. */
}

void WINAPI AudioStop()
{
    if (!g_audioActive) return;
    pthread_mutex_lock(&g_audioMutex);
    for (int i = 0; i < MAX_CHANNEL; i++) p_alSourceStop(g_voiceSources[i]);
    if (g_ambientSource) p_alSourceStop(g_ambientSource);
    if (g_ambient3dSource) p_alSourceStop(g_ambient3dSource);
    g_ambientData = nullptr;
    g_ambientLen = 0;
    g_ambientGain = 0.0f;
    g_ambientTargetGain = 0.0f;
    g_ambient3dData = nullptr;
    pthread_mutex_unlock(&g_audioMutex);
}

void WINAPI Audio_Shutdown()
{
    if (!g_audioActive) return;
    pthread_mutex_lock(&g_audioMutex);
    for (int i = 0; i < MAX_CHANNEL + 2; i++)
        if (g_allSources[i]) p_alSourceStop(g_allSources[i]);
    for (auto& kv : g_bufferCache)
        if (kv.second) p_alDeleteBuffers(1, &kv.second);
    g_bufferCache.clear();
    p_alDeleteSources(MAX_CHANNEL + 2, g_allSources);
    g_audioActive = false;
    pthread_mutex_unlock(&g_audioMutex);
    if (g_ctx) { p_alcMakeContextCurrent(nullptr); p_alcDestroyContext(g_ctx); g_ctx = nullptr; }
    if (g_dev) { p_alcCloseDevice(g_dev); g_dev = nullptr; }
}

int WINAPI Audio_GetVersion()
{
    return (1 << 16) | 2;
}

void WINAPI Audio_SetEnvironment(int, float)
{
    /* Environmental effects are not supported by this backend. */
}

/* Menu-side logger (menu/Audio.cpp's PrintLog(std::string) writes to
 * audio.log). The engine has its own PrintLog(LPSTR); this overload
 * only exists for the launcher binary. */
static HANDLE g_menuLog = nullptr;
void PrintLog(const std::string &l)
{
    if (!g_menuLog) return;
    DWORD w = 0;
    WriteFile(g_menuLog, l.c_str(), (DWORD)l.size(), &w, nullptr);
}

void WINAPI InitAudioSystem(HWND, HANDLE hlog, int)
{
    if (!hlog && !g_menuLog) {
        g_menuLog = CreateFileA("audio.log", GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (g_menuLog == INVALID_HANDLE_VALUE) g_menuLog = nullptr;
        else {
            PrintLog(std::string("CarnivoresII OpenAL audio driver.\n"));
            PrintLog(std::string(" Version 1.2. Sep.24 1999.\n"));
        }
    }
    fprintf(stderr, "[DIAG][AUDIO] InitAudioSystem (Linux/OpenAL backend): entering\n");
    if (!load_openal()) {
        fprintf(stderr, "[DIAG][AUDIO] libopenal not found; running silent\n");
        g_audioActive = false;
        return;
    }
    // OpenAL device selection: the default device may be busy
    // (e.g. the launcher menu keeps its own context open while
    // the game runs - on exclusive ALSA devices the second open
    // fails and the hunt would be silent). Try named backends
    // that allow concurrent clients before giving up.
    {
        static const char* devNames[] = { nullptr, "pulse", "pipewire", "alsa", "default" };
        for (int di = 0; di < 5 && !g_dev; di++) {
            ALCdevice* dev = p_alcOpenDevice(devNames[di]);
            if (!dev) {
                fprintf(stderr, "[DIAG][AUDIO] alcOpenDevice(%s) failed\n", devNames[di] ? devNames[di] : "<default>");
                continue;
            }
            ALCcontext* ctx = p_alcCreateContext(dev, nullptr);
            if (!ctx || !p_alcMakeContextCurrent(ctx)) {
                fprintf(stderr, "[DIAG][AUDIO] alcCreateContext(%s) failed\n", devNames[di] ? devNames[di] : "<default>");
                if (ctx) p_alcDestroyContext(ctx);
                p_alcCloseDevice(dev);
                continue;
            }
            g_dev = dev;
            g_ctx = ctx;
            if (p_alcGetString) {
                const char* spec = p_alcGetString(dev, ALC_DEVICE_SPECIFIER);
                fprintf(stderr, "[DIAG][AUDIO] device: %s\n", spec ? spec : "?");
            }
        }
    }
    if (!g_dev) { fprintf(stderr, "[DIAG][AUDIO] no audio device available; running silent\n"); return; }
    /* Manual distance curve (dist_attenuation); no OpenAL model. */
    if (p_alDistanceModel) p_alDistanceModel(AL_NONE);

    pthread_mutex_lock(&g_audioMutex);
    p_alGenSources(MAX_CHANNEL + 2, g_allSources);
    for (int i = 0; i < MAX_CHANNEL; i++) g_voiceSources[i] = g_allSources[i];
    g_ambientSource = g_allSources[MAX_CHANNEL];
    g_ambient3dSource = g_allSources[MAX_CHANNEL + 1];
    for (int i = 0; i < MAX_CHANNEL; i++) {
        p_alSourcei(g_voiceSources[i], AL_LOOPING, 0);
        p_alSourcef(g_voiceSources[i], AL_REFERENCE_DISTANCE, 1224.0f);
        p_alSourcef(g_voiceSources[i], AL_ROLLOFF_FACTOR, 1.0f);
        p_alSourcef(g_voiceSources[i], AL_MAX_GAIN, 1.0f);
    }
    if (g_ambientSource) {
        p_alSourcei(g_ambientSource, AL_LOOPING, AL_TRUE);
        p_alSourcei(g_ambientSource, AL_SOURCE_RELATIVE, AL_TRUE);
        p_alSource3f(g_ambientSource, AL_POSITION, 0, 0, 0);
    }
    if (g_ambient3dSource) {
        p_alSourcei(g_ambient3dSource, AL_LOOPING, AL_TRUE);
        p_alSourcef(g_ambient3dSource, AL_REFERENCE_DISTANCE, 1224.0f);
        p_alSourcef(g_ambient3dSource, AL_ROLLOFF_FACTOR, 1.0f);
    }
    g_audioActive = true;
    pthread_mutex_unlock(&g_audioMutex);

    apply_listener();
    fprintf(stderr, "[DIAG][AUDIO] OpenAL activated.\n");
}

void WINAPI AudioSetCameraPos(float cx, float cy, float cz, float ca, float cb)
{
    g_camX = cx; g_camY = cy; g_camZ = cz;
    g_camAlpha = ca; g_camBeta = cb;
    if (!g_audioActive) return;
    apply_listener();
    /* Ambient gain ramp runs on a dedicated thread (below): the
     * menu never calls AudioSetCameraPos, so a per-frame ramp would
     * leave its ambient bed silent forever. */
}

static void* ambient_ramp_thread(void*)
{
    while (g_audioActive) {
        struct timespec ts{ 0, 93 * 1000 * 1000 };
        nanosleep(&ts, nullptr);
        pthread_mutex_lock(&g_audioMutex);
        if (g_audioActive && g_ambientSource && g_ambientData) {
            float step = g_ambientTargetGain / 16.0f;
            if (g_ambientGain < g_ambientTargetGain) {
                g_ambientGain += step;
                if (g_ambientGain > g_ambientTargetGain) g_ambientGain = g_ambientTargetGain;
            } else if (g_ambientGain > g_ambientTargetGain) {
                g_ambientGain -= step;
                if (g_ambientGain < g_ambientTargetGain) g_ambientGain = g_ambientTargetGain;
            }
            p_alSourcef(g_ambientSource, AL_GAIN, g_ambientGain);
        }
        pthread_mutex_unlock(&g_audioMutex);
    }
    return nullptr;
}

static void ensure_ramp_thread()
{
    static bool started = false;
    if (started) return;
    started = true;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &attr, ambient_ramp_thread, nullptr);
    pthread_attr_destroy(&attr);
}

void WINAPI SetAmbient(int length, short int* lpdata, int av)
{
    if (!g_audioActive || !lpdata) return;
    pthread_mutex_lock(&g_audioMutex);
    if (g_ambientData == lpdata && g_ambientLen == length) {
        pthread_mutex_unlock(&g_audioMutex);
        return;
    }
    ALuint buf = get_buffer(lpdata, length);
    g_ambientData = lpdata;
    g_ambientLen = length;
    // Keep the current gain across bed switches (zone borders can
    // flap the selection every frame; resetting to 0 each time
    // made the ambience stutter as a sub-second loop). The ramp
    // thread walks the gain toward the new target either way.
    g_ambientTargetGain = 0.488f * (av / 256.0f);
    p_alSourcei(g_ambientSource, AL_BUFFER, (ALint)buf);
    p_alSourcef(g_ambientSource, AL_GAIN, g_ambientGain); // keep level across switches (no restart dip)
    p_alSourcePlay(g_ambientSource);
    ensure_ramp_thread();
    fprintf(stderr, "[DIAG][AUDIO] ambient set len=%d av=%d targetGain=%.3f\n", length, av, (double)g_ambientTargetGain);
    pthread_mutex_unlock(&g_audioMutex);
}

void WINAPI SetAmbient3d(int length, short int* lpdata, float cx, float cy, float cz)
{
    if (!g_audioActive || !lpdata) return;
    pthread_mutex_lock(&g_audioMutex);
    if (g_ambient3dData != lpdata || g_ambient3dLen != length) {
        ALuint buf = get_buffer(lpdata, length);
        g_ambient3dData = lpdata;
        g_ambient3dLen = length;
        p_alSourcei(g_ambient3dSource, AL_BUFFER, (ALint)buf);
    }
    {
        float dx = cx - g_camX, dy = cy - g_camY, dz = cz - g_camZ;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        float g3 = 0.70f * dist_attenuation(dist);
        p_alSourcef(g_ambient3dSource, AL_GAIN, g3);
        static int dbgAmbLeft = -1;
        if (dbgAmbLeft < 0) dbgAmbLeft = getenv("CARN_DEBUG_AUDIO") ? 12 : 0;
        if (dbgAmbLeft > 0) {
            dbgAmbLeft--;
            ALint st = 0;
            p_alGetSourcei(g_ambient3dSource, AL_SOURCE_STATE, &st);
            fprintf(stderr, "[DIAG][AUDIO] ambient3d dist=%.0f gain=%.3f state=0x%X pos=(%.0f,%.0f,%.0f)\n",
                    (double)dist, (double)g3, (unsigned)st, (double)cx, (double)cy, (double)cz);
        }
    }
    p_alSource3f(g_ambient3dSource, AL_POSITION, cx, cy, cz);
    ALint state = 0;
    p_alGetSourcei(g_ambient3dSource, AL_SOURCE_STATE, &state);
    if (state != AL_PLAYING) p_alSourcePlay(g_ambient3dSource);
    pthread_mutex_unlock(&g_audioMutex);
}

void WINAPI AddVoice3dv(int length, short int* lpdata, float cx, float cy, float cz, int vol)
{
    if (!g_audioActive || !lpdata) return;
    pthread_mutex_lock(&g_audioMutex);
    ALuint buf = get_buffer(lpdata, length);
    if (!buf) { pthread_mutex_unlock(&g_audioMutex); return; }

    float gain = (vol / 256.0f) * 0.70f;
    bool is2d = (cx == 0.0f && cy == 0.0f && cz == 0.0f);
    float dist = -1.0f;
    if (!is2d) {
        float dx = cx - g_camX, dy = cy - g_camY, dz = cz - g_camZ;
        dist = sqrtf(dx * dx + dy * dy + dz * dz);
        gain *= dist_attenuation(dist);
    }

    /* Pick a voice source: first free one; when saturated steal
     * the quietest source running for a while - never a just-
     * started one, so rapid gunfire is not cut off a frame later
     * by ambient dino chatter (noisy pool contention). */
    ALuint src = 0;
    int srcIdx = -1;
    for (int i = 0; i < MAX_CHANNEL; i++) {
        ALint state = 0;
        p_alGetSourcei(g_voiceSources[i], AL_SOURCE_STATE, &state);
        if (state != AL_PLAYING) { src = g_voiceSources[i]; srcIdx = i; break; }
    }
    if (!src) {
        double now = mono_now();
        float bestGain = 1e30f;
        for (int i = 0; i < MAX_CHANNEL; i++) {
            if (now - g_srcStart[i] > 0.12 && g_srcGain[i] < bestGain) {
                bestGain = g_srcGain[i];
                srcIdx = i;
            }
        }
        if (srcIdx < 0) {
            double oldest = 1e30;
            for (int i = 0; i < MAX_CHANNEL; i++)
                if (g_srcStart[i] < oldest) { oldest = g_srcStart[i]; srcIdx = i; }
        }
        src = g_voiceSources[srcIdx];
    }
    g_srcStart[srcIdx] = mono_now();
    g_srcGain[srcIdx] = gain;

    if (is2d) {
        p_alSourcei(src, AL_SOURCE_RELATIVE, AL_TRUE);
        p_alSource3f(src, AL_POSITION, 0, 0, 0);
    } else {
        p_alSourcei(src, AL_SOURCE_RELATIVE, 0 /*AL_FALSE*/);
        p_alSource3f(src, AL_POSITION, cx, cy, cz);
    }
    {
        static int dbgLeft = -1;
        static int dbg2dLeft = 0;
        static long dbgTotal = 0;
        if (dbgLeft < 0) {
            bool on = getenv("CARN_DEBUG_AUDIO") != nullptr;
            dbgLeft = on ? 100000 : 0;
            dbg2dLeft = on ? 100000 : 0;
        }
        dbgTotal++;
        bool wantLog = false;
        if (is2d) { if (dbg2dLeft > 0) { dbg2dLeft--; wantLog = true; } }
        else if (dbgLeft > 0) { dbgLeft--; wantLog = true; }
        if (wantLog) {
            fprintf(stderr, "[DIAG][AUDIO] voice #%ld %s len=%d vol=%d dist=%.0f gain=%.3f cam=(%.0f,%.0f,%.0f) src=(%.0f,%.0f,%.0f)\n",
                    dbgTotal, is2d ? "2d" : "3d", length, vol, (double)dist, (double)gain,
                    (double)g_camX, (double)g_camY, (double)g_camZ,
                    (double)cx, (double)cy, (double)cz);
        }
    }
    p_alSourcei(src, AL_BUFFER, (ALint)buf);
    p_alSourcef(src, AL_GAIN, gain);
    p_alSourcePlay(src);
    {
        static int dbgStateLeft = -1;
        if (dbgStateLeft < 0) dbgStateLeft = getenv("CARN_DEBUG_AUDIO") ? 100000 : 0;
        if (dbgStateLeft > 0) {
            dbgStateLeft--;
            ALint st = 0;
            p_alGetSourcei(src, AL_SOURCE_STATE, &st);
            fprintf(stderr, "[DIAG][AUDIO] post-play state=0x%X (PLAYING=0x1012 STOPPED=0x1014) gain=%.3f\n",
                    (unsigned)st, (double)gain);
        }
    }
    pthread_mutex_unlock(&g_audioMutex);
}

void WINAPI AddVoice3d(int length, short int* lpdata, float cx, float cy, float cz)
{
    AddVoice3dv(length, lpdata, cx, cy, cz, 256);
}

void WINAPI AddVoicev(int length, short int* lpdata, int v)
{
    AddVoice3dv(length, lpdata, 0, 0, 0, v);
}

void WINAPI AddVoice(int length, short int* lpdata)
{
    AddVoice3dv(length, lpdata, 0, 0, 0, 256);
}
