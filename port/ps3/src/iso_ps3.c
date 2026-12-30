#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <lv2/sysfs.h>
#include <io/pad.h>
#include <sysutil/sysutil.h>
#include "iso_instalar_ps3.h"
#include "iso_tela_ps3.h"

extern void Rsx_PresentRaw(void);

#define SETOR 2048
#define MARCA_POS 0x3DF400
#define MARCA_TAM 512

typedef struct { int lido; uint64_t ini; uint32_t n; uint32_t *tab; } AfsPs3;
static int sIsoFd = -1;
static sys_mutex_t sIsoMtx = 0;
static int sMtxOk = 0;
static uint64_t sVolumeTam = 0;
static uint32_t sRaizLba = 0, sRaizTam = 0;
static AfsPs3 sAfs[3];

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3]; }

static int iso_ler_raw(uint64_t pos, void *buf, size_t n) {
    uint64_t cur = 0, got = 0;
    if (sIsoFd < 0) return 0;
    if (!sMtxOk) {
        sys_mutex_attr_t a; memset(&a, 0, sizeof(a));
        a.attr_protocol = SYS_MUTEX_PROTOCOL_FIFO;
        sysMutexCreate(&sIsoMtx, &a); sMtxOk = 1;
    }
    sysMutexLock(sIsoMtx, 0);
    if (sysFsLseek(sIsoFd, (int64_t)pos, SEEK_SET, &cur) != 0 ||
        sysFsRead(sIsoFd, buf, (uint64_t)n, &got) != 0) {
        sysMutexUnlock(sIsoMtx);
        return 0;
    }
    sysMutexUnlock(sIsoMtx);
    return got == (uint64_t)n;
}

static int registro_valido(const uint8_t *r, uint32_t disp) {
    uint32_t n = r[0], nome = r[32], lba = le32(r + 2), tam = le32(r + 10);
    if (n < 34 || n > disp) return 0;
    return nome > 0 && 33 + nome <= n && lba == be32(r + 6) && tam == be32(r + 14) &&
           (uint64_t)lba * SETOR <= sVolumeTam && (uint64_t)tam <= sVolumeTam - (uint64_t)lba * SETOR;
}

static int mesmo_nome(const char *a, size_t na, const uint8_t *b, uint32_t nb) {
    size_t i;
    const uint8_t *v = (const uint8_t *)memchr(b, ';', nb);
    if (v) nb = (uint32_t)(v - b);
    if (nb > 0 && b[nb - 1] == '.') nb--;
    if (nb != na) return 0;
    for (i = 0; i < na; i++) if (toupper((unsigned char)a[i]) != toupper((unsigned char)b[i])) return 0;
    return 1;
}

static int iso_achar(const char *caminho, uint64_t *ini, long *tam) {
    uint32_t lba = sRaizLba, dirTam = sRaizTam;
    uint8_t setor[SETOR];
    const char *p = caminho;
    for (;;) {
        const char *fim = p; size_t n; uint32_t s, achou = 0, ultimo;
        while (*fim != '\0' && *fim != '/') fim++;
        n = (size_t)(fim - p); ultimo = (*fim == '\0');
        if (dirTam == 0 || dirTam > 1024 * 1024 || (uint64_t)lba * SETOR + ((dirTam + SETOR - 1) / SETOR) * SETOR > sVolumeTam) return -1;
        for (s = 0; s < (dirTam + SETOR - 1) / SETOR && !achou; s++) {
            uint32_t k = 0;
            if (!iso_ler_raw((uint64_t)(lba + s) * SETOR, setor, SETOR)) return -1;
            while (k < SETOR && setor[k] != 0) {
                uint32_t len = setor[k], disp = dirTam - s * SETOR;
                if (disp > SETOR) disp = SETOR;
                if (k >= disp || !registro_valido(setor + k, disp - k)) return -1;
                if (mesmo_nome(p, n, setor + k + 33, setor[k + 32])) {
                    int is_dir = (setor[k + 25] & 2) != 0;
                    if (ultimo != (uint32_t)!is_dir) return 0;
                    lba = le32(setor + k + 2); dirTam = le32(setor + k + 10);
                    achou = 1; break;
                }
                k += len;
            }
        }
        if (!achou) return 0;
        if (ultimo) { if (dirTam > 0x7FFFFFFFu) return 0; *ini = (uint64_t)lba * SETOR; *tam = (long)dirTam; return 1; }
        p = fim + 1;
    }
}

static AfsPs3 *afs_carregar(int idx) {
    static const char *nomes[3] = { "DATA/PZS3US0.AFS", "DATA/PZS3US1.AFS", "DATA/PZS3US2.AFS" };
    AfsPs3 *a = &sAfs[idx]; uint8_t cab[8]; uint64_t ini = 0; long tam = 0; uint32_t i, cont;
    if (a->lido) return a->tab ? a : NULL;
    if (iso_achar(nomes[idx], &ini, &tam) > 0 && iso_ler_raw(ini, cab, 8) && memcmp(cab, "AFS", 4) == 0) {
        cont = le32(cab + 4);
        if (cont > 0 && cont < 200000) {
            uint8_t *raw = (uint8_t *)malloc((size_t)cont * 8);
            uint32_t *tab = (uint32_t *)malloc((size_t)cont * 8);
            if (raw && tab && iso_ler_raw(ini + 8, raw, (size_t)cont * 8)) {
                for (i = 0; i < cont * 2; i++) tab[i] = le32(raw + i * 4);
                a->ini = ini; a->n = cont; a->tab = tab;
            } else { free(tab); }
            free(raw);
        }
    }
    a->lido = 1;
    return a->tab ? a : NULL;
}

int abrir_iso_convertida(const char *path) {
    uint8_t pvd[SETOR], marca[MARCA_TAM]; int i;
    if (sIsoFd >= 0) { sysFsClose(sIsoFd); sIsoFd = -1; }
    for (i = 0; i < 3; i++) { free(sAfs[i].tab); memset(&sAfs[i], 0, sizeof(AfsPs3)); }
    if (sysFsOpen(path, SYS_O_RDONLY, &sIsoFd, NULL, 0) != 0) { sIsoFd = -1; return 0; }
    if (!iso_ler_raw(16ULL * SETOR, pvd, SETOR) || memcmp(pvd, "\1CD001\1", 7) != 0) { sysFsClose(sIsoFd); sIsoFd = -1; return 0; }
    sVolumeTam = (uint64_t)le32(pvd + 80) * SETOR;
    sRaizLba = le32(pvd + 158); sRaizTam = le32(pvd + 166);
    if (!iso_ler_raw(MARCA_POS, marca, MARCA_TAM) || memcmp(marca, "BT3X360-ISO\0\0\0\0\0", 16) != 0) { sysFsClose(sIsoFd); sIsoFd = -1; return 0; }
    for (i = 0; i < 3; i++) afs_carregar(i);
    return (sAfs[0].tab != NULL && sAfs[1].tab != NULL && sAfs[2].tab != NULL);
}

static int resolver_rel(const char *rel, uint64_t *ini, long *tam) {
    int part = 0, ent = 0; char ext[8] = {0};
    if (sIsoFd < 0 || !rel) return 0;
    if (strncmp(rel, "disc/", 5) == 0) return iso_achar(rel + 5, ini, tam) > 0;
    if (sscanf(rel, "pzs3us%1d/%5d.%3s", &part, &ent, ext) == 3 && part >= 0 && part <= 2 && strcmp(ext, "bin") == 0) {
        AfsPs3 *a = afs_carregar(part);
        if (!a || ent < 0 || (uint32_t)ent >= a->n) return 0;
        *ini = a->ini + (uint64_t)a->tab[ent * 2]; *tam = (long)a->tab[ent * 2 + 1];
        return 1;
    }
    return 0;
}

long IsoPs3_Size(const char *rel) { uint64_t ini = 0; long tam = -1L; return resolver_rel(rel, &ini, &tam) ? tam : -1L; }
size_t IsoPs3_ReadAt(const char *rel, long offset, void *buf, size_t bytes, int *handled) {
    uint64_t ini = 0; long tam = 0;
    if (!resolver_rel(rel, &ini, &tam)) { if (handled) *handled = 0; return 0; }
    if (handled) *handled = 1;
    if (offset < 0 || offset >= tam) return 0;
    if ((size_t)(tam - offset) < bytes) bytes = (size_t)(tam - offset);
    return (bytes > 0 && iso_ler_raw(ini + (uint64_t)offset, buf, bytes)) ? bytes : 0;
}

#define PAD_ESQ 1
#define PAD_DIR 2
#define PAD_X   4
#define PAD_O   8

static uint32_t ps3_ticks_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
    return 0;
}

static unsigned ps3_pad_ler(int porta) {
    padInfo pi; padData pd; unsigned m = 0;
    ioPadGetInfo(&pi);
    if (porta >= 7 || !pi.status[porta] || ioPadGetData(porta, &pd) != 0 || pd.len == 0) return 0;
    if (pd.BTN_LEFT || pd.ANA_L_H < 0x20) m |= PAD_ESQ;
    if (pd.BTN_RIGHT || pd.ANA_L_H > 0xE0) m |= PAD_DIR;
    if (pd.BTN_CROSS) m |= PAD_X;
    if (pd.BTN_CIRCLE) m |= PAD_O;
    return m;
}

static int ps3_caixa(const char *titulo, const char *msg, int dois) {
    unsigned armado[4] = {0,0,0,0}; int sel = dois ? 1 : 0, escolha = -1, p;
    for (p = 0; p < 4; p++) armado[p] = ~ps3_pad_ler(p);
    while (escolha < 0) {
        for (p = 0; p < 4 && escolha < 0; p++) {
            unsigned agora = ps3_pad_ler(p), borda = agora & armado[p];
            armado[p] = ~agora;
            if (dois && (borda & PAD_ESQ) && sel != 0) sel = 0;
            else if (dois && (borda & PAD_DIR) && sel != 1) sel = 1;
            if (borda & PAD_X) escolha = sel;
            else if (borda & PAD_O) escolha = dois ? 1 : 0;
        }
        ps3_telaPergunta("DEV", titulo, msg, dois ? "CONVERT" : "OK", dois ? "CANCEL" : NULL, sel);
        sysUtilCheckCallback(); Rsx_PresentRaw(); usleep(16000);
    }
    return escolha;
}

typedef struct { char origem[256]; char erro[240]; volatile int concluido; volatile int resultado; } ConvArg;
static void conv_fn(uint64_t a) {
    ConvArg *p = (ConvArg *)(uintptr_t)a;
    p->resultado = Ps3IsoInstalar_Executar(p->origem, "/dev_hdd0/game/BT3PS3000/USRDIR", p->erro, sizeof(p->erro));
    __sync_synchronize(); p->concluido = 1; __sync_synchronize(); sysThreadExit(0);
}

static int executar_conversao_x360_ui(const char *origem) {
    static ConvArg arg; sys_ppu_thread_t tid = 0; uint32_t inicio, fim = 0;
    if (ps3_caixa("CONVERT ISO", "CONVERT YOUR ORIGINAL USA ISO FOR PS3? IT NEEDS 3 GB OF FREE SPACE. YOUR ORIGINAL WILL BE KEPT.", 1) != 0) return 0;
    Ps3IsoInstalar_Limpar("/dev_hdd0/game/BT3PS3000/USRDIR");
    memset(&arg, 0, sizeof(arg)); snprintf(arg.origem, sizeof(arg.origem), "%s", origem);
    inicio = ps3_ticks_ms(); if (!inicio) inicio = 1;
    if (sysThreadCreate(&tid, conv_fn, (uint64_t)(uintptr_t)&arg, 1002, 512 * 1024, THREAD_JOINABLE, "bt3_conv") != 0) return 0;
    while (1) { __sync_synchronize(); if (arg.concluido) break;
        Ps3TelaEstado e; memset(&e, 0, sizeof(e));
        Ps3IsoInstalar_Progresso(&e.fase, &e.pc); Ps3IsoInstalar_Contas(&e.c);
        e.ms = ps3_ticks_ms() - inicio;
        ps3_telaDesenhar(&e, "DEV"); sysUtilCheckCallback(); Rsx_PresentRaw(); usleep(33000);
    }
    fim = ps3_ticks_ms(); uint64_t ret = 0; sysThreadJoin(tid, &ret);
    {
        Ps3TelaEstado e; memset(&e, 0, sizeof(e));
        Ps3IsoInstalar_Progresso(&e.fase, &e.pc); Ps3IsoInstalar_Contas(&e.c);
        e.falhou = (arg.resultado != IC_OK); e.ms = fim - inicio;
        ps3_telaDesenhar(&e, "DEV"); Rsx_PresentRaw(); usleep(400000);
    }
    if (arg.resultado == IC_OK) {
        ps3_caixa("ISO READY", "CONVERSION COMPLETE. STARTING DRAGON BALL Z BUDOKAI TENKAICHI 3.", 0);
        return 1;
    }
    {
        char detalhe[320];
        snprintf(detalhe, sizeof(detalhe), "CODE %d: %s", arg.resultado, arg.erro[0] ? arg.erro : "UNKNOWN ERROR");
        ps3_caixa("CONVERSION FAILED", detalhe, 0);
    }
    return 0;
}

int IsoPs3_Preparar(void) {
    sysFSStat st;
    const char *origens[] = {
        "/dev_hdd0/game/BT3PS3000/USRDIR/bt3.iso",
        "/dev_hdd0/PS2ISO/bt3.iso",
        "/dev_usb000/bt3.iso",
        "/dev_usb001/bt3.iso", "/host_root/storage/emulated/0/ps2 games/bt3.iso"
    };
    int i;
    if (abrir_iso_convertida(PS3_ISO_DESTINO)) return 1;
    if (sysFsStat("/dev_hdd0/game/BT3PS3000/USRDIR/data/BIN/DBZP.BIN", &st) == 0) return 1;
    for (i = 0; i < 4; i++) {
        if (sysFsStat(origens[i], &st) == 0) return executar_conversao_x360_ui(origens[i]) && abrir_iso_convertida(PS3_ISO_DESTINO);
    }
    {
        char st_msg[256];
        ps3_autoteste_conversor(st_msg, sizeof(st_msg));
        ps3_caixa("ISO NOT FOUND - SELF-TEST", st_msg, 0);
    }
    return 0;
}
