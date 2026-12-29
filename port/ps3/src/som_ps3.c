#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include "som_nucleo.h"

#ifdef PORT_PS3_CLI_AUDIO_TEST
#include <pthread.h>
static pthread_mutex_t sAudioMtx;
static int sMtxInit = 0;
static void ensure_mtx(void) {
    if (!sMtxInit) {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&sAudioMtx, &attr);
        pthread_mutexattr_destroy(&attr);
        sMtxInit = 1;
    }
}
void som_travar(void)    { ensure_mtx(); pthread_mutex_lock(&sAudioMtx); }
void som_destravar(void) { if (sMtxInit) pthread_mutex_unlock(&sAudioMtx); }
#else
#include <audio/audio.h>
#include <sys/thread.h>
#include <sys/mutex.h>
static sys_mutex_t sAudioMtx = 0;
static int sMtxInit = 0;
static void ensure_mtx(void) {
    if (!sMtxInit) {
        sys_mutex_attr_t attr;
        memset(&attr, 0, sizeof(attr));
        attr.attr_protocol = SYS_MUTEX_PROTOCOL_FIFO;
        attr.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
        sysMutexCreate(&sAudioMtx, &attr);
        sMtxInit = 1;
    }
}
void som_travar(void)    { ensure_mtx(); sysMutexLock(sAudioMtx, 0); }
void som_destravar(void) { if (sMtxInit) sysMutexUnlock(sAudioMtx); }
#endif

static volatile int sAudioRodando = 0;
static volatile int sAudioPausado = 1;
static unsigned sAudioPort = 0;

void Ps3Som_MixarBlocoFloat(float *out_lr, int quadros) {
    short pcm[512];
    int i;
    if (quadros > 256) quadros = 256;
    som_travar();
    if (sAudioPausado) {
        memset(out_lr, 0, (size_t)quadros * 2 * sizeof(float));
    } else {
        SomNucleo_Misturar(pcm, quadros);
        for (i = 0; i < quadros * 2; i++) out_lr[i] = (float)pcm[i] * (1.0f / 32768.0f);
    }
    som_destravar();
}

#ifndef PORT_PS3_CLI_AUDIO_TEST
static sys_ppu_thread_t sAudioTid = 0;
static void ps3_audio_thread(uint64_t arg) {
    float bloco[256 * 2];
    (void)arg;
    while (sAudioRodando) {
        Ps3Som_MixarBlocoFloat(bloco, 256);
        audioAddData(sAudioPort, bloco, 256, 1.0f);
        usleep(4000);
    }
    sysThreadExit(0);
}
#endif

bool SDL_InitSubSystem(uint32_t flags) { (void)flags; ensure_mtx(); return true; }
void SDL_QuitSubSystem(uint32_t flags) { (void)flags; }

SDL_AudioDeviceID SDL_OpenAudioDevice(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec) {
    (void)devid; (void)spec;
    ensure_mtx();
#ifndef PORT_PS3_CLI_AUDIO_TEST
    if (!sAudioRodando) {
        audioPortParam params;
        memset(&params, 0, sizeof(params));
        params.numChannels = AUDIO_PORT_2CH;
        params.numBlocks = AUDIO_BLOCK_8;
        params.attrib = 0;
        params.level = 1.0f;
        if (audioInit() != 0 || audioPortOpen(&params, &sAudioPort) != 0) return 0;
        audioPortStart(sAudioPort);
        sAudioRodando = 1;
        sAudioPausado = 0;
        sysThreadCreate(&sAudioTid, ps3_audio_thread, 0, 500, 128 * 1024, THREAD_JOINABLE, "bt3_audio");
    }
#else
    sAudioRodando = 1;
    sAudioPausado = 0;
#endif
    return 1;
}

SDL_AudioStream *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec, SDL_AudioStreamCallback cb, void *userdata) {
    SDL_AudioDeviceID d = SDL_OpenAudioDevice(devid, spec);
    SDL_AudioSpec dst = { SOM_AUDIO_S16, 2, SOM_TAXA };
    SDL_AudioStream *s;
    if (!d) return NULL;
    s = SDL_CreateAudioStream(spec ? spec : &dst, &dst);
    if (!s) return NULL;
    if (cb) SDL_SetAudioStreamGetCallback(s, cb, userdata);
    SDL_BindAudioStream(d, s);
    return s;
}

void SDL_CloseAudioDevice(SDL_AudioDeviceID devid) {
    (void)devid;
#ifndef PORT_PS3_CLI_AUDIO_TEST
    if (sAudioRodando) {
        uint64_t ret = 0;
        sAudioRodando = 0;
        if (sAudioTid) { sysThreadJoin(sAudioTid, &ret); sAudioTid = 0; }
        audioPortStop(sAudioPort);
        audioPortClose(sAudioPort);
        audioQuit();
    }
#endif
    sAudioRodando = 0;
}

bool SDL_PauseAudioDevice(SDL_AudioDeviceID devid)  { (void)devid; sAudioPausado = 1; return true; }
bool SDL_ResumeAudioDevice(SDL_AudioDeviceID devid) { (void)devid; sAudioPausado = 0; return true; }
