#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/thread.h>
#include <sys/stat.h>
#include <sys/process.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <io/pad.h>

SYS_PROCESS_PARAM(1001, 0x100000);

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
