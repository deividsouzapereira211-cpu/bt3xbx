#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <audio/audio.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <sys/event_queue.h>
#include <sysmodule/sysmodule.h>
#include "som_nucleo.h"

extern void rsx_log(const char *m);

static sys_mutex_t sAudioMtx;
static int sMtxOk = 0;
static sys_ppu_thread_t sAudioTid;
static sys_event_queue_t sAudioQueue;
static u64 sAudioKey = 0;
static u32 sAudioPort = 0;
static volatile int sAudioRodando = 0;

void som_travar(void) {
    if (sMtxOk) sysMutexLock(sAudioMtx, 0);
}

void som_destravar(void) {
    if (sMtxOk) sysMutexUnlock(sAudioMtx);
}

static void audio_thread_fn(void *arg) {
    short pcm16[AUDIO_BLOCK_SAMPLES * 2];
    f32 fbuf[AUDIO_BLOCK_SAMPLES * 2];
    sys_event_t ev;
    int i;
    (void)arg;

    while (sAudioRodando) {
        if (sysEventQueueReceive(sAudioQueue, &ev, 50000) != 0) continue;
        if (!sAudioRodando) break;

        som_travar();
        SomNucleo_Misturar(pcm16, AUDIO_BLOCK_SAMPLES);
        som_destravar();

        for (i = 0; i < AUDIO_BLOCK_SAMPLES * 2; i++) {
            fbuf[i] = (f32)pcm16[i] * (1.0f / 32768.0f);
        }
        audioAdd2chData(sAudioPort, fbuf, AUDIO_BLOCK_SAMPLES, 1.0f);
    }
    sysThreadExit(0);
}

int AudioPs3_Init(void) {
    sys_mutex_attr_t mattr;
    audioPortParam params;

    if (sAudioRodando) return 1;

    sysModuleLoad(SYSMODULE_AUDIO);
    sysMutexAttrInitialize(mattr);
    mattr.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
    if (sysMutexCreate(&sAudioMtx, &mattr) == 0) sMtxOk = 1;

    if (audioInit() != 0) {
        rsx_log("AudioPs3: FALHA audioInit");
        return 0;
    }

    memset(&params, 0, sizeof(params));
    params.numChannels = AUDIO_PORT_2CH;
    params.numBlocks = AUDIO_BLOCK_8;
    params.attrib = 0;
    params.level = 1.0f;

    if (audioPortOpen(&params, &sAudioPort) != 0) {
        rsx_log("AudioPs3: FALHA audioPortOpen");
        audioQuit();
        return 0;
    }

    if (audioCreateNotifyEventQueue(&sAudioQueue, &sAudioKey) != 0) {
        rsx_log("AudioPs3: FALHA audioCreateNotifyEventQueue");
        audioPortClose(sAudioPort);
        audioQuit();
        return 0;
    }

    audioSetNotifyEventQueue(sAudioKey);
    sysEventQueueDrain(sAudioQueue);
    audioPortStart(sAudioPort);

    sAudioRodando = 1;
    if (sysThreadCreate(&sAudioTid, audio_thread_fn, NULL, 400, 0x10000, THREAD_JOINABLE, "bt3_audio") != 0) {
        sAudioRodando = 0;
        rsx_log("AudioPs3: FALHA sysThreadCreate");
        return 0;
    }

    rsx_log("AudioPs3: Som estereo 48kHz nativo iniciado com sucesso!");
    return 1;
}

void AudioPs3_Quit(void) {
    u64 ret = 0;
    if (!sAudioRodando) return;
    sAudioRodando = 0;
    sysThreadJoin(sAudioTid, &ret);
    audioPortStop(sAudioPort);
    audioRemoveNotifyEventQueue(sAudioKey);
    audioPortClose(sAudioPort);
    sysEventQueueDestroy(sAudioQueue, 0);
    audioQuit();
}

SDL_AudioDeviceID SDL_OpenAudioDevice(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec) {
    (void)devid; (void)spec;
    return AudioPs3_Init() ? 1u : 0u;
}

void SDL_CloseAudioDevice(SDL_AudioDeviceID devid) {
    (void)devid;
}

const char *SDL_GetError(void) {
    return SomNucleo_Erro();
}

void SDL_DelayPrecise(uint64_t ns) { if (ns >= 1000) usleep((useconds_t)(ns / 1000)); }
int SDL_ResumeAudioDevice(SDL_AudioDeviceID devid) { (void)devid; return 1; }
const char *SDL_GetCurrentAudioDriver(void) { return "ps3_cellAudio"; }
