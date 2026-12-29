#include <sys/process.h>
SYS_PROCESS_PARAM(1001, 0x100000);
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>

extern void rsx_log(const char *msg);
extern long IsoPs3_Size(const char *rel);
extern size_t IsoPs3_ReadAt(const char *rel, long offset, void *buf, size_t bytes, int *handled);

/* 1. Kernel / Threads / Cache (src/main.c) */
int32_t GetThreadId(void) { return 1; }
int32_t ChangeThreadPriority(int32_t tid, int32_t prio) { (void)tid; (void)prio; return 0; }
void FlushCache(int32_t mode) { (void)mode; __sync_synchronize(); }

/* 2. IOP / SIF / CDVD (evita loop infinito em Sys_RebootIop e Sys_LoadIopModules) */
void sceSifInitRpc(uint32_t mode) { (void)mode; rsx_log("PS2 BIOS: sceSifInitRpc OK"); }
int32_t sceSifRebootIop(char *img) { (void)img; rsx_log("PS2 BIOS: sceSifRebootIop -> 1"); return 1; }
int32_t sceSifSyncIop(void) { rsx_log("PS2 BIOS: sceSifSyncIop -> 1"); return 1; }
int32_t sceSifLoadModule(char *name, int32_t argLen, char *args) {
    (void)argLen; (void)args;
    char msg[160];
    snprintf(msg, sizeof(msg), "PS2 BIOS: LoadModule %s -> OK", name ? name : "null");
    rsx_log(msg);
    return 1;
}
int32_t sceFsReset(void) { return 0; }
int32_t sceCdInit(int32_t mode) { (void)mode; return 1; }
int32_t sceCdMmode(int32_t media) { (void)media; return 1; }
void Sys_InitIopHeap(void) { rsx_log("PS2 BIOS: Sys_InitIopHeap OK"); }

/* 3. Arquivo de Overlay real (Overlay_Load: "cdrom0:\\BIN\\DBZP.BIN;1" -> BIN/DBZP.BIN em USRDIR/data/) */
typedef struct {
    int usado;
    char rel[256];
    long pos;
    long tam;
} Ps2Fd;

static Ps2Fd sFds[16];

static void normalizar_cdrom_path(const char *in, char *out, size_t out_sz) {
    const char *p = in ? in : "";
    if (strncasecmp(p, "cdrom0:", 7) == 0) p += 7;
    while (*p == '\\' || *p == '/') p++;
    size_t i = 0;
    while (*p && *p != ';' && i + 1 < out_sz) {
        out[i++] = (*p == '\\') ? '/' : *p;
        p++;
    }
    out[i] = '\0';
}

int32_t sceOpen(char *name, int32_t flags) {
    (void)flags;
    char rel[256], msg[320];
    normalizar_cdrom_path(name, rel, sizeof(rel));
    long tam = IsoPs3_Size(rel);
    snprintf(msg, sizeof(msg), "PS2 BIOS: sceOpen('%s' -> '%s') tam=%ld", name ? name : "", rel, tam);
    rsx_log(msg);
    if (tam < 0) return -1;
    int i;
    for (i = 0; i < 16; i++) {
        if (!sFds[i].usado) {
            sFds[i].usado = 1;
            snprintf(sFds[i].rel, sizeof(sFds[i].rel), "%s", rel);
            sFds[i].pos = 0;
            sFds[i].tam = tam;
            return i + 3;
        }
    }
    return -1;
}

int32_t sceLseek(int32_t fd, int32_t offset, int32_t whence) {
    int idx = fd - 3;
    if (idx < 0 || idx >= 16 || !sFds[idx].usado) return -1;
    if (whence == 0) sFds[idx].pos = offset;
    else if (whence == 1) sFds[idx].pos += offset;
    else if (whence == 2) sFds[idx].pos = sFds[idx].tam + offset;
    if (sFds[idx].pos < 0) sFds[idx].pos = 0;
    if (sFds[idx].pos > sFds[idx].tam) sFds[idx].pos = sFds[idx].tam;
    return (int32_t)sFds[idx].pos;
}

int32_t sceRead(int32_t fd, void *buf, int32_t size) {
    int idx = fd - 3;
    int handled = 0;
    if (idx < 0 || idx >= 16 || !sFds[idx].usado || !buf || size <= 0) return 0;
    size_t got = IsoPs3_ReadAt(sFds[idx].rel, sFds[idx].pos, buf, (size_t)size, &handled);
    sFds[idx].pos += (long)got;
    char msg[160];
    snprintf(msg, sizeof(msg), "PS2 BIOS: sceRead(fd=%d, req=%d) -> lidos=%zu", fd, size, got);
    rsx_log(msg);
    return (int32_t)got;
}

int32_t sceClose(int32_t fd) {
    int idx = fd - 3;
    if (idx >= 0 && idx < 16) sFds[idx].usado = 0;
    return 0;
}

/* 4. Globais auxiliares usadas pelo codigo recompilado */
int gPortMenuMode = 1;
volatile int gPortUnlockAll = 0, gPortUnlockDone = 0;
volatile int gPortNetMenuRequest = 0;
int gPortStageReplaceCount = 0;
int gPortReplaceOld[16];
int gPortReplaceNew[16];
void Port_NetMenuOpen(void) { gPortNetMenuRequest = 1; }
int Port_NetMenuListed(void) { return 0; }
void Port_SongDebug(int state, int idx, int px, int py, int cx, int cy) {
    (void)state; (void)idx; (void)px; (void)py; (void)cx; (void)cy;
}
void Port_Trace(unsigned vblanks) { (void)vblanks; }

#include <time.h>
#include <unistd.h>
#include <sys/time.h>

/* 5. CDVD SearchFile (Disc_Identify -> reconhece SLUS_216.78 como Tenkaichi 3) */
int32_t sceCdSearchFile(void *file, char *name) {
    char rel[256], msg[320];
    normalizar_cdrom_path(name, rel, sizeof(rel));
    long tam = IsoPs3_Size(rel);
    snprintf(msg, sizeof(msg), "PS2 BIOS: sceCdSearchFile('%s' -> '%s') tam=%ld", name ? name : "", rel, tam);
    rsx_log(msg);
    if (tam < 0) return 0;
    if (file) {
        uint8_t *p = (uint8_t *)file;
        memset(p, 0, 0x24);
        /* lsn = 16, size = tam (little-endian PS2 sceCdlFILE) */
        p[0] = 16;
        p[4] = (uint8_t)(tam & 0xFF);
        p[5] = (uint8_t)((tam >> 8) & 0xFF);
        p[6] = (uint8_t)((tam >> 16) & 0xFF);
        p[7] = (uint8_t)((tam >> 24) & 0xFF);
    }
    return 1;
}

/* 6. CRI ADX / AFS / DVD CI (dvCi*, htCi*, mfCi*) */
int32_t dvCiOpen(char *name, void *prm, int32_t mode) { (void)prm; (void)mode; return sceOpen(name, 1); }
int32_t dvCiClose(int32_t fd) { return sceClose(fd); }
int32_t dvCiGetFileSize(int32_t fd) { int idx = fd - 3; return (idx >= 0 && idx < 16 && sFds[idx].usado) ? (int32_t)sFds[idx].tam : 0; }
int32_t dvCiReqRd(int32_t fd, int32_t sct, int32_t nsct, void *buf) {
    sceLseek(fd, sct * 2048, 0);
    return sceRead(fd, buf, nsct * 2048);
}
int32_t htCiOpen(char *name, void *prm, int32_t mode) { return dvCiOpen(name, prm, mode); }
int32_t htCiReqRd(int32_t fd, int32_t sct, int32_t nsct, void *buf) { return dvCiReqRd(fd, sct, nsct, buf); }
int32_t mfCiOpen(char *name, void *prm, int32_t mode) { return dvCiOpen(name, prm, mode); }
int32_t mfCiReqRd(int32_t fd, int32_t sct, int32_t nsct, void *buf) { return dvCiReqRd(fd, sct, nsct, buf); }

/* 7. POSIX / Threads / Relogio para newlib do PSL1GHT */
int clock_gettime(int clk_id, struct timespec *tp) {
    (void)clk_id;
    struct timeval tv;
    if (!tp) return -1;
    gettimeofday(&tv, NULL);
    tp->tv_sec = tv.tv_sec;
    tp->tv_nsec = tv.tv_usec * 1000L;
    return 0;
}
int nanosleep(const struct timespec *req, struct timespec *rem) {
    (void)rem;
    if (req) {
        useconds_t us = (useconds_t)(req->tv_sec * 1000000ULL + req->tv_nsec / 1000ULL);
        usleep(us > 0 ? us : 1000);
    }
    return 0;
}
int pthread_attr_init(void *attr) { (void)attr; return 0; }
int pthread_attr_setstacksize(void *attr, size_t stacksize) { (void)attr; (void)stacksize; return 0; }
ssize_t readlink(const char *path, char *buf, size_t bufsiz) {
    (void)path;
    const char *def = "/dev_hdd0/game/BT3PS3000/USRDIR/EBOOT.BIN";
    size_t n = strlen(def);
    if (n > bufsiz) n = bufsiz;
    if (buf && n > 0) memcpy(buf, def, n);
    return (ssize_t)n;
}

#include <math.h>

/* 8. Simbolos nomeados faltantes do runtime / wrap / dados */
int Passos_Medindo = 0;
void Port_ClashLog(int a, int b, int c) { (void)a; (void)b; (void)c; }
void Port_ClashSquare(int a, int b, int c, int d) { (void)a; (void)b; (void)c; (void)d; }
void Port_HudSwap(int a) { (void)a; }
void Port_NetLeave(void) {}
int Port_NetMe(void) { return 0; }
int Port_NetView(void) { return 0; }
void Port_NetVoiceAlt(int a) { (void)a; }
float Ref_atan2f(float y, float x) { return atan2f(y, x); }
void SDL_SetWindowSize(void *w, int width, int height) { (void)w; (void)width; (void)height; }
int __wrap_Progress_Main(void) { return 0; }
void func_00100000(void) { rsx_log("PS2 BIOS: func_00100000 entry"); }

int32_t sceCdGetDiskType(void) { return 0x14; }
int32_t sceCdStatus(void) { return 0; }

int32_t sceCdGetDiskTypeSafe(void) { return 0x14; }

#include <setjmp.h>
char gPs3EtapaAtual[128] = "Inicializando";
jmp_buf gPs3JmpAutoteste;
int gPs3NoAutoteste = 0;
void __real_exit(int code);
void __wrap_exit(int code) {
    char msg[256];
    snprintf(msg, sizeof(msg), "[ERRO FATAL] exit(%d) chamado em: %s", code, gPs3EtapaAtual);
    rsx_log(msg);
    if (gPs3NoAutoteste) longjmp(gPs3JmpAutoteste, 1);
    __real_exit(code);
}

void __wrap_Gfx_SetDisplayRegs(int32_t blend, int32_t magh, int32_t width, int32_t height, int32_t dx, int32_t dy) {
    (void)blend; (void)magh; (void)width; (void)height; (void)dx; (void)dy;
}

extern void Port_GsGifChannel(uint32_t addr, uint32_t qwc, int chain);
extern void Port_GsVif1Chain(uint32_t addr, uint32_t qwc);

extern uint32_t Port_Ps3GetHeapBase(void);
extern uint32_t Port_Ps3GetLowBase(void);
static int addr_ps3_valida(uint32_t addr) {
    if (addr < 0x00010000u) return 0;
    uint32_t hb = Port_Ps3GetHeapBase();
    uint32_t lb = Port_Ps3GetLowBase();
    if (hb && addr >= hb && addr < hb + 0x02000000u) return 1;
    if (lb && addr >= lb && addr < lb + 0x01000000u) return 1;
    if (addr >= 0x00010000u && addr < 0x02000000u) return 1;
    return 0;
}
void __wrap_Dma_SendGif(uint32_t addr, uint32_t qwc) {
    if (addr_ps3_valida(addr)) Port_GsGifChannel(addr, qwc, 0);
}
void __wrap_Dma_SendGifChain(uint32_t addr) {
    if (addr_ps3_valida(addr)) Port_GsGifChannel(addr, 0, 1);
}
void __wrap_Dma_SendVif1(uint32_t addr, uint32_t qwc) {
    if (addr_ps3_valida(addr)) Port_GsVif1Chain(addr, qwc);
}

/* Pontes de Controle PS2 (Pad_Init / PadWatch_Init) */
int32_t scePadInit(int32_t mode) { (void)mode; return 1; }
int32_t scePadPortOpen(int32_t port, int32_t slot, void *data) { (void)port; (void)slot; (void)data; return 1; }
int32_t scePadGetState(int32_t port, int32_t slot) { (void)slot; return (port == 0) ? 6 : 0; }
int32_t scePadInfoAct(int32_t port, int32_t slot, int32_t actno, int32_t term) { (void)port; (void)slot; (void)actno; (void)term; return 0; }
int32_t scePadInfoComb(int32_t port, int32_t slot, int32_t listno, int32_t offs) { (void)port; (void)slot; (void)listno; (void)offs; return 0; }
int32_t scePadInfoMode(int32_t port, int32_t slot, int32_t term, int32_t offs) { (void)port; (void)slot; (void)term; (void)offs; return 0; }
int32_t scePadSetMainMode(int32_t port, int32_t slot, int32_t offs, int32_t lock) { (void)port; (void)slot; (void)offs; (void)lock; return 1; }
int32_t scePadSetActDirect(int32_t port, int32_t slot, const unsigned char *data) { (void)port; (void)slot; (void)data; return 1; }
int32_t scePadSetActAlign(int32_t port, int32_t slot, const unsigned char *data) { (void)port; (void)slot; (void)data; return 1; }
int32_t scePadRead(int32_t port, int32_t slot, unsigned char *rdata) {
    (void)slot;
    if (rdata) {
        memset(rdata, 0, 32);
        rdata[0] = (port == 0) ? 0 : 1;
        rdata[1] = 0x73;
        rdata[2] = 0xFF;
        rdata[3] = 0xFF;
        rdata[4] = 0x80; rdata[5] = 0x80; rdata[6] = 0x80; rdata[7] = 0x80;
    }
    return 32;
}

/* Pontes de Memory Card PS2 (Save_Init / McCard_Init) */
static int sMcLastCmd = 0;
int32_t sceMcInit(void) { return 0; }
int32_t sceMcGetInfo(int32_t port, int32_t slot, int32_t *type, int32_t *free, int32_t *format) {
    (void)port; (void)slot;
    if (type) *type = 2;
    if (free) *free = 8000;
    if (format) *format = 1;
    sMcLastCmd = 1;
    return 0;
}
int32_t sceMcSync(int32_t mode, int32_t *cmd, int32_t *result) {
    (void)mode;
    if (cmd) *cmd = sMcLastCmd;
    if (result) *result = 0;
    return 1;
}

int32_t __wrap_sceGsSyncPath(int32_t mode, uint16_t timeout) {
    (void)mode; (void)timeout;
    return 0;
}
int32_t __wrap_sceGsSyncV(int32_t mode) {
    (void)mode;
    return 0;
}
int32_t __wrap_sceGsResetPath(void) { return 0; }

extern void *Port_LowAlloc(size_t size);

/* Pontes de IOP / SPU / SifCallRpc (modelo Xbox 360 port/x360/headless/som.c) */
void *__wrap_IopHeap_Alloc(int32_t size) {
    if (size <= 0) size = 64;
    void *p = Port_LowAlloc((size_t)size);
    if (p) memset(p, 0, (size_t)size);
    return p;
}
void __wrap_IopHeap_Free(void *p) { (void)p; }
int32_t sceSdRemoteInit(void) { return 0; }
int32_t sceSdRemote(int32_t arg, ...) { (void)arg; return 0; }
int32_t __wrap_sceSifCallRpc(void *qd, uint32_t fno, uint32_t mode, void *send, int32_t ssize, void *recv, int32_t rsize, void *end_func, void *end_para) {
    (void)qd; (void)fno; (void)mode; (void)send; (void)ssize; (void)end_para;
    if (recv && rsize > 0) memset(recv, 0, (size_t)rsize);
    if (end_func) {
        void (*fn)(void *) = (void (*)(void *))end_func;
        fn(end_para);
    }
    return 0;
}
uint32_t __wrap_sceSifSetDma(void *sdd, int32_t len) { (void)sdd; (void)len; return 1; }
int32_t sceSifDmaStat(uint32_t id) { (void)id; return -1; }

#include <sys/thread.h>
#include <sys/process.h>

extern char gPs3EtapaAtual[128];
volatile int gPs3WatchdogAtivo = 0;
volatile int gPs3WatchdogTick = 0;

static void watchdog_thread(void *arg) {
    (void)arg;
    int ultimo_tick = -1;
    int parado_ms = 0;
    while (1) {
        usleep(100000);
        if (!gPs3WatchdogAtivo) {
            parado_ms = 0;
            ultimo_tick = gPs3WatchdogTick;
            continue;
        }
        if (gPs3WatchdogTick != ultimo_tick) {
            ultimo_tick = gPs3WatchdogTick;
            parado_ms = 0;
        } else {
            parado_ms += 100;
            if (parado_ms >= 4000) {
                char msg[256];
                snprintf(msg, sizeof(msg), "[WATCHDOG] TIMEOUT 4s EM: %s -> SAINDO LIMPO!", gPs3EtapaAtual);
                rsx_log(msg);
                sysProcessExit(0);
            }
        }
    }
}

void Ps3_IniciarWatchdog(void) {
    static int iniciado = 0;
    if (iniciado) return;
    iniciado = 1;
    sys_ppu_thread_t tid;
    sysThreadCreate(&tid, watchdog_thread, NULL, 10, 0x10000, 0, "bt3_wdg");
}

int32_t __wrap_func_00296B48(int32_t priority) {
    (void)priority;
    rsx_log("PS2 BIOS: sceSdRemoteCallbackInit (func_00296B48) -> OK");
    return 0;
}
void __wrap_Snd_RpcInit(void) {
    rsx_log("PS2 BIOS: Snd_RpcInit -> OK");
}



/* PS3_KERNEL_CD_PATCHED */
static int sSemaCount = 1;
int32_t CreateSema(void *param) { (void)param; return sSemaCount++; }
int32_t DeleteSema(int32_t sid) { (void)sid; return 0; }
int32_t SignalSema(int32_t sid) { (void)sid; return 0; }
int32_t iSignalSema(int32_t sid) { (void)sid; return 0; }
int32_t WaitSema(int32_t sid) { (void)sid; return 0; }
int32_t PollSema(int32_t sid) { (void)sid; return 0; }
int32_t CreateThread(void *param) { (void)param; return 2; }
int32_t StartThread(int32_t tid, void *arg) { (void)tid; (void)arg; return 0; }
int32_t ExitThread(void) { return 0; }
int32_t ExitDeleteThread(void) { return 0; }
int32_t SleepThread(void) { return 0; }
int32_t WakeupThread(int32_t tid) { (void)tid; return 0; }
int32_t iWakeupThread(int32_t tid) { (void)tid; return 0; }
int32_t RotateThreadReadyQueue(int32_t prio) { (void)prio; return 0; }
int32_t SetAlarm(uint16_t time, void *cb, void *arg) { (void)time; (void)cb; (void)arg; return 1; }
int32_t ReleaseAlarm(int32_t id) { (void)id; return 0; }
int32_t sceCdSync(int32_t mode) { (void)mode; return 0; }
int32_t sceCdDiskReady(int32_t mode) { (void)mode; return 2; }
int32_t sceCdGetError(void) { return 0; }
int32_t sceCdTrayReq(int32_t param, uint32_t *traychk) { (void)param; if (traychk) *traychk = 0; return 1; }
int32_t sceCdReadClock(void *rtc) {
    if (rtc) {
        uint8_t *b = (uint8_t *)rtc;
        b[0] = 0; b[1] = 0; b[2] = 0; b[3] = 0;
        b[4] = 0x28; b[5] = 0x12; b[6] = 0x26; b[7] = 0;
    }
    return 1;
}
