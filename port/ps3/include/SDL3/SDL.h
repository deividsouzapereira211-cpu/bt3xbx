#ifndef PS3_SDL3_SHIM_H
#define PS3_SDL3_SHIM_H

#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <sys/systime.h>

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Thread SDL_Thread;
typedef struct SDL_Mutex SDL_Mutex;
typedef struct SDL_Condition SDL_Condition;
typedef struct SDL_GPUDevice SDL_GPUDevice;
typedef struct SDL_GPUCommandBuffer SDL_GPUCommandBuffer;
typedef struct SDL_GPUTexture SDL_GPUTexture;
typedef union SDL_Event { uint32_t type; uint8_t pad[128]; } SDL_Event;
typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
typedef uint32_t SDL_WindowFlags;
typedef uint32_t SDL_DisplayID;
typedef uint32_t SDL_PropertiesID;

#define SDL_INIT_VIDEO       0x00000020u
#define SDL_WINDOW_RESIZABLE 0x00000020u
#define SDL_WINDOW_VULKAN    0x10000000u
#define SDL_WINDOW_OPENGL    0x00000002u

static inline uint64_t SDL_GetTicks(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec * 1000ULL + (uint64_t)(nsec / 1000000ULL);
}
static inline void SDL_Delay(uint32_t ms) { usleep(ms * 1000u); }
static inline const char *SDL_GetError(void) { return ""; }
static inline bool SDL_Init(uint32_t flags) { (void)flags; return true; }
static inline void SDL_Quit(void) {}
static inline SDL_DisplayID *SDL_GetDisplays(int *count) { if (count) *count = 0; return NULL; }
static inline bool SDL_GetDisplayUsableBounds(SDL_DisplayID id, SDL_Rect *r) { (void)id; if (r) { r->x = 0; r->y = 0; r->w = 1280; r->h = 720; } return true; }
static inline SDL_PropertiesID SDL_CreateProperties(void) { return 1; }
static inline void SDL_DestroyProperties(SDL_PropertiesID p) { (void)p; }
static inline bool SDL_SetStringProperty(SDL_PropertiesID p, const char *k, const char *v) { (void)p; (void)k; (void)v; return true; }
static inline bool SDL_SetNumberProperty(SDL_PropertiesID p, const char *k, int64_t v) { (void)p; (void)k; (void)v; return true; }
static inline bool SDL_SetBooleanProperty(SDL_PropertiesID p, const char *k, bool v) { (void)p; (void)k; (void)v; return true; }
static inline SDL_Window *SDL_CreateWindowWithProperties(SDL_PropertiesID p) { (void)p; return (SDL_Window *)1; }
static inline SDL_Window *SDL_CreateWindow(const char *t, int w, int h, SDL_WindowFlags f) { (void)t; (void)w; (void)h; (void)f; return (SDL_Window *)1; }
static inline void SDL_DestroyWindow(SDL_Window *w) { (void)w; }
static inline bool SDL_GetWindowSize(SDL_Window *win, int *w, int *h) { (void)win; if (w) *w = 1280; if (h) *h = 720; return true; }
static inline bool SDL_GetWindowSizeInPixels(SDL_Window *win, int *w, int *h) { (void)win; if (w) *w = 1280; if (h) *h = 720; return true; }
static inline bool SDL_SetWindowFullscreen(SDL_Window *win, bool fs) { (void)win; (void)fs; return true; }
static inline void SDL_free(void *p) { (void)p; }

#define SDL_PROP_WINDOW_CREATE_TITLE_STRING      "title"
#define SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER      "width"
#define SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER     "height"
#define SDL_PROP_WINDOW_CREATE_X_NUMBER          "x"
#define SDL_PROP_WINDOW_CREATE_Y_NUMBER          "y"
#define SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN "resizable"
#define SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN    "vulkan"
#define SDL_PROP_WINDOW_CREATE_OPENGL_BOOLEAN    "opengl"
#define SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN "fullscreen"
#define SDL_WINDOWPOS_CENTERED 0

#include "som_nucleo.h"
#define SDL_INIT_AUDIO 0x00000010u
#define SDL_AUDIO_S16 SOM_AUDIO_S16
#define SDLCALL
#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK ((SDL_AudioDeviceID)0xFFFFFFFFu)
bool SDL_InitSubSystem(uint32_t flags);
void SDL_QuitSubSystem(uint32_t flags);
SDL_AudioDeviceID SDL_OpenAudioDevice(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec);
SDL_AudioStream *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec, SDL_AudioStreamCallback cb, void *userdata);
void SDL_CloseAudioDevice(SDL_AudioDeviceID devid);
bool SDL_PauseAudioDevice(SDL_AudioDeviceID devid);
bool SDL_ResumeAudioDevice(SDL_AudioDeviceID devid);

#endif
