#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/thread.h>
#include <sys/stat.h>
#include <sys/process.h>
#include <sys/memory.h>
#include <sys/systime.h>
#include <lv2/sysfs.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <io/pad.h>

SYS_PROCESS_PARAM(1001, 0x800000);

extern int __real_main(int argc, char **argv);
extern int IsoPs3_Preparar(void);
extern int GsGpu_Init(void);
extern void GsGpu_Shutdown(void);

volatile int gPs3WatchdogAtivo = 0;
volatile int gPs3WatchdogTick = 0;
char gPs3EtapaAtual[128] = "boot";

static void ps3_trace(const char *msg) {
    FILE *f = fopen("/dev_hdd0/game/BT3PS3000/USRDIR/bt3ps3.log", "a");
    if (f) { fprintf(f, "%s\n", msg); fclose(f); }
}

static void watchdog_entry(uint64_t arg) {
    int ultimo = -1, parado = 0;
    (void)arg;
    for (;;) {
        usleep(500000);
        if (gPs3WatchdogAtivo) {
            if (gPs3WatchdogTick == ultimo) {
                parado++;
                if (parado >= 10) {
                    char msg[160];
                    snprintf(msg, sizeof(msg), "[WATCHDOG] Timeout em: %s -> saindo limpo para XMB", gPs3EtapaAtual);
                    ps3_trace(msg);
                    ioPadEnd();
                    sysProcessExit(0);
                }
            } else {
                ultimo = gPs3WatchdogTick;
                parado = 0;
            }
        } else {
            ultimo = -1;
            parado = 0;
        }
    }
}

void Ps3_IniciarWatchdog(void) {
    static int iniciado = 0;
    sys_ppu_thread_t wtid = 0;
    if (iniciado) return;
    iniciado = 1;
    sysThreadCreate(&wtid, watchdog_entry, 0, 10, 64 * 1024, 0, "bt3_wdg");
}

static void sysutil_cb(u64 status, u64 param, void *userdata) {
    (void)param; (void)userdata;
    if (status == SYSUTIL_EXIT_GAME) {
        ioPadEnd();
        sysProcessExit(0);
    }
}

static void game_thread_entry(uint64_t arg) {
    static char arg0[] = "EBOOT.BIN";
    static char *game_argv[] = { arg0, NULL };
    (void)arg;
    ps3_trace("5. Iniciando __real_main (Port_InitMemory + Game_Main)");
    gPs3WatchdogAtivo = 1;
    gPs3WatchdogTick++;
    __real_main(1, game_argv);
    gPs3WatchdogAtivo = 0;
    ps3_trace("6. __real_main finalizado");
    sysThreadExit(0);
}

int __wrap_main(int argc, char **argv) {
    sys_ppu_thread_t game_tid = 0;
    (void)argc; (void)argv;

    sysModuleLoad(SYSMODULE_FS);
    sysModuleLoad(SYSMODULE_IO);
    sysUtilRegisterCallback(0, sysutil_cb, NULL);

    mkdir("/dev_hdd0/game/BT3PS3000", 0777);
    mkdir("/dev_hdd0/game/BT3PS3000/USRDIR", 0777);
    mkdir("/dev_hdd0/game/BT3PS3000/USRDIR/data", 0777);
    mkdir("/dev_hdd0/game/BT3PS3000/USRDIR/save", 0777);

    remove("/dev_hdd0/game/BT3PS3000/USRDIR/bt3ps3.log");
    ps3_trace("1. main_ps3 limpo iniciou");

    ioPadInit(7);
    /* Watchdog removido - livre igual ao Xbox 360 */

    setenv("BT3_GS", "gpu", 1);
    setenv("BT3_VU1", "1", 1);
    setenv("BT3_WIDE", "1", 1);
    setenv("BT3_SOUND_TICKS", "1", 1);
    setenv("BT3_SOM", "1", 1);
    setenv("BT3_DATA", "/dev_hdd0/game/BT3PS3000/USRDIR/data", 1);
    setenv("BT3_SAVES", "/dev_hdd0/game/BT3PS3000/USRDIR/save", 1);

    if (!GsGpu_Init()) {
        ps3_trace("ERRO: GsGpu_Init falhou");
        return 0;
    }
    ps3_trace("2. RSX 720p inicializado");
    {
        FILE *hf = fopen("/dev_hdd0/game/BT3PS3000/USRDIR/hardware_real_ps3.log", "w");
        if (hf) {
            u32 minfo[2] = {0, 0}, bsz = 0, tid = 0;
            u64 fb = 0, got = 0, put = 0, isz = 0;
            int fd = -1, r1, r2, r3, r4, r5, r6, r7;
            lv2syscall1(352, (u64)(uintptr_t)minfo);
            r1 = sysFsGetFreeSize("/dev_hdd0", &bsz, &fb);
            r2 = sysMemoryAllocate(8 * 1024 * 1024, SYS_MEMORY_PAGE_SIZE_64K, &tid);
            if (r2 == 0) sysMemoryFree(tid);
            r3 = sysFsOpen("/dev_hdd0/game/BT3PS3000/USRDIR/bt3.iso", SYS_O_RDONLY, &fd, NULL, 0);
            if (r3 == 0) { sysFsLseek(fd, 0, SEEK_END, &isz); sysFsClose(fd); fd = -1; }
            sysFsUnlink("/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.tmp");
            r4 = sysFsOpen("/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.tmp", SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, NULL, 0);
            if (r4 == 0) { sysFsClose(fd); fd = -1; }
            r5 = sysFsOpen("/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.tmp", SYS_O_RDWR, &fd, NULL, 0);
            if (r5 == 0) {
                char blk[4096]; memset(blk, 0x55, sizeof(blk));
                r6 = sysFsWrite(fd, blk, sizeof(blk), &put);
                sysFsClose(fd); fd = -1;
            } else { r6 = -1; }
            sysFsUnlink("/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.ok");
            {
                lv2syscall2(812, (u64)(uintptr_t)"/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.tmp",
                                 (u64)(uintptr_t)"/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.ok");
                r7 = (int)p1;
            }
            sysFsUnlink("/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.tmp");
            sysFsUnlink("/dev_hdd0/game/BT3PS3000/USRDIR/probe_lv2.ok");
            fprintf(hf, "=== VARREDURA TOTAL LV2 (TODAS AS ETAPAS SEM ABORTAR) ===\n");
            fprintf(hf, "RAM User Total: %u MB | Livre: %u MB\n", minfo[0] >> 20, minfo[1] >> 20);
            fprintf(hf, "[E1] Espaco /dev_hdd0 : ret=0x%08X (livre=%llu MB)\n", (unsigned)r1, (unsigned long long)(((uint64_t)bsz * fb) >> 20));
            fprintf(hf, "[E2] Alloc 8MB (64K)  : ret=0x%08X\n", (unsigned)r2);
            fprintf(hf, "[E3] Open bt3.iso     : ret=0x%08X (bytes=%llu)\n", (unsigned)r3, (unsigned long long)isz);
            fprintf(hf, "[E4] Create tmp WRONLY: ret=0x%08X\n", (unsigned)r4);
            fprintf(hf, "[E5] Reopen tmp RDWR  : ret=0x%08X | Write 4KB: ret=0x%08X (put=%llu)\n", (unsigned)r5, (unsigned)r6, (unsigned long long)put);
            fprintf(hf, "[E6] Syscall 812 Ren  : ret=0x%08X\n", (unsigned)r7);
            fflush(hf); fclose(hf);
        }
    }

    if (!IsoPs3_Preparar()) {
        ps3_trace("3. IsoPs3_Preparar encerrado pelo usuario ou sem ISO");
        GsGpu_Shutdown();
        ioPadEnd();
        sysUtilUnregisterCallback(0);
        return 0;
    }
    ps3_trace("4. Dados / ISO validados");

    if (sysThreadCreate(&game_tid, game_thread_entry, 0, 1001, 2 * 1024 * 1024, THREAD_JOINABLE, "bt3_game") == 0) {
        uint64_t retval = 0;
        sysThreadJoin(game_tid, &retval);
    }

    GsGpu_Shutdown();
    ioPadEnd();
    sysUtilUnregisterCallback(0);
    return 0;
}
