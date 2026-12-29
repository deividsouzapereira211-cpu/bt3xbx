#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <time.h>
#include <lv2/sysfs.h>
#include "iso_conv.h"
#include "iso_instalar_ps3.h"

typedef struct {
    int fd_orig;
    int fd_tmp;
    char dir_base[512];
    char path_tmp[512];
    char path_dst[512];
} InstalarPs3;

static volatile int s_fase = 0;
static volatile unsigned s_pct = 0;
static IcContas s_contas;

static void ps3_progresso(void *ctx, int fase, conv_u32 feito, conv_u32 total) {
    (void)ctx;
    s_fase = fase;
    s_pct = total ? (unsigned)((uint64_t)feito * 100ULL / (uint64_t)total) : 0u;
    if (s_pct > 100u) s_pct = 100u;
}

static void ps3_categorias(void *ctx, const IcContas *c) {
    (void)ctx;
    if (c) memcpy(&s_contas, c, sizeof(IcContas));
}

static int ps3_tamanho(void *ctx, conv_u32 *setores) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    sysFSStat st;
    if (c->fd_orig < 0 || sysFsFstat(c->fd_orig, &st) != 0) return 0;
    *setores = (conv_u32)(st.st_size / 2048ULL);
    return 1;
}

static int ps3_ler(void *ctx, int ler_origem, conv_u32 setor, void *buf, unsigned n_setores) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    int fd = ler_origem ? c->fd_orig : c->fd_tmp;
    uint64_t off = (uint64_t)setor * 2048ULL;
    uint64_t bytes = (uint64_t)n_setores * 2048ULL;
    uint64_t pos = 0, got = 0;
    if (fd < 0 || sysFsLseek(fd, (int64_t)off, SEEK_SET, &pos) != 0) return 0;
    return (sysFsRead(fd, buf, bytes, &got) == 0 && got == bytes);
}

static int ps3_antecipar(void *ctx, int ler_origem, conv_u32 setor, void *buf, unsigned n_setores) {
    return ps3_ler(ctx, ler_origem, setor, buf, n_setores);
}
static int ps3_esperar_leitura(void *ctx) { (void)ctx; return 1; }

static int ps3_enviar(void *ctx, conv_u32 setor, const void *buf, unsigned n_setores) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    uint64_t off = (uint64_t)setor * 2048ULL;
    uint64_t bytes = (uint64_t)n_setores * 2048ULL;
    uint64_t pos = 0, put = 0;
    if (c->fd_tmp < 0 || sysFsLseek(c->fd_tmp, (int64_t)off, SEEK_SET, &pos) != 0) return 0;
    return (sysFsWrite(c->fd_tmp, buf, bytes, &put) == 0 && put == bytes);
}
static int ps3_esperar_gravacao(void *ctx) { (void)ctx; return 1; }

static void ps3_hash_saida(void *ctx, conv_u8 out[32]) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    IsoSha sha;
    uint8_t *buf = (uint8_t *)memalign(128, 256 * 1024);
    uint64_t total = (uint64_t)IC_TAMANHO, off = 0, pos = 0, got = 0;
    IsoSha_Iniciar(&sha);
    if (buf && c->fd_tmp >= 0 && sysFsLseek(c->fd_tmp, 0, SEEK_SET, &pos) == 0) {
        while (off < total) {
            uint64_t chunk = total - off;
            if (chunk > 256 * 1024) chunk = 256 * 1024;
            if (sysFsRead(c->fd_tmp, buf, chunk, &got) != 0 || got != chunk) break;
            IsoSha_Atualizar(&sha, buf, (unsigned)chunk);
            off += chunk;
            s_contas.verif_mb = (conv_u32)(off / (1024ULL * 1024ULL));
            s_contas.verif_blocos++;
        }
    }
    free(buf);
    IsoSha_Final(&sha, out);
}

static void *ps3_alocar(unsigned n) { return memalign(128, n ? n : 128); }
static void ps3_liberar(void *p) { free(p); }

static conv_u32 ps3_relogio(void *ctx) {
    struct timespec ts;
    (void)ctx;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (conv_u32)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
    return 0;
}

static int ps3_espaco(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    uint32_t bsz = 0;
    uint64_t free_b = 0;
    if (sysFsGetFreeSize(c->dir_base, &bsz, &free_b) != 0) return 1;
    return ((uint64_t)bsz * free_b) >= 3221225472ULL;
}

static int ps3_iniciar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    sysFsUnlink(c->path_tmp);
    if (sysFsOpen(c->path_tmp, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &c->fd_tmp, NULL, 0) != 0) return 0;
    sysFsClose(c->fd_tmp);
    c->fd_tmp = -1;
    return sysFsOpen(c->path_tmp, SYS_O_RDWR, &c->fd_tmp, NULL, 0) == 0;
}

static int ps3_reabrir(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->fd_tmp >= 0) { sysFsClose(c->fd_tmp); c->fd_tmp = -1; }
    return sysFsOpen(c->path_tmp, SYS_O_RDONLY, &c->fd_tmp, NULL, 0) == 0;
}

static int ps3_conferir_indices(void *ctx, conv_u32 offset_setor) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    uint8_t sec[2048];
    return ps3_ler(c, 0, offset_setor, sec, 1);
}

static int ps3_publicar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->fd_tmp >= 0) { sysFsClose(c->fd_tmp); c->fd_tmp = -1; }
    sysFsUnlink(c->path_dst);
    return sysFsRename(c->path_tmp, c->path_dst) == 0;
}

static void ps3_descartar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->fd_tmp >= 0) { sysFsClose(c->fd_tmp); c->fd_tmp = -1; }
    sysFsUnlink(c->path_tmp);
}

void Ps3IsoInstalar_Progresso(int *fase, unsigned *pct) { if (fase) *fase = s_fase; if (pct) *pct = s_pct; }
void Ps3IsoInstalar_Contas(IcContas *out) { if (out) memcpy(out, &s_contas, sizeof(IcContas)); }
int Ps3IsoInstalar_Limpar(const char *dir_base) {
    char tmp[512];
    const char *base = dir_base ? dir_base : "/dev_hdd0/game/BT3PS3000/USRDIR";
    snprintf(tmp, sizeof(tmp), "%s/" IC_TEMP, base);
    return sysFsUnlink(tmp) == 0 ? 1 : 0;
}

int Ps3IsoInstalar_Executar(const char *origem, const char *dir_base, char *erro_out, unsigned int erro_tam) {
    InstalarPs3 ctx;
    IsoConvIO io;
    conv_u8 selo[IC_MARCA_TAM];
    const char *base = dir_base ? dir_base : "/dev_hdd0/game/BT3PS3000/USRDIR";
    int r;

    memset(&ctx, 0, sizeof(ctx));
    ctx.fd_orig = -1;
    ctx.fd_tmp = -1;
    snprintf(ctx.dir_base, sizeof(ctx.dir_base), "%s", base);
    snprintf(ctx.path_tmp, sizeof(ctx.path_tmp), "%s/" IC_TEMP, base);
    snprintf(ctx.path_dst, sizeof(ctx.path_dst), "%s/%s", IC_DESTINO, base);

    s_fase = 0;
    s_pct = 0;
    memset(&s_contas, 0, sizeof(s_contas));
    s_contas.verif_total_mb = (conv_u32)((uint64_t)IC_TAMANHO / (1024ULL * 1024ULL));

    if (sysFsOpen(origem, SYS_O_RDONLY, &ctx.fd_orig, NULL, 0) != 0) {
        if (erro_out && erro_tam) snprintf(erro_out, erro_tam, "NAO FOI POSSIVEL ABRIR A ISO ORIGINAL");
        return IC_ORIGEM;
    }

    memset(&io, 0, sizeof(io));
    io.ctx = &ctx;
    io.tamanho = ps3_tamanho;
    io.ler = ps3_ler;
    io.antecipar = ps3_antecipar;
    io.esperar_leitura = ps3_esperar_leitura;
    io.enviar = ps3_enviar;
    io.esperar_gravacao = ps3_esperar_gravacao;
    io.hash_saida = ps3_hash_saida;
    io.alocar = ps3_alocar;
    io.liberar = ps3_liberar;
    io.relogio = ps3_relogio;
    io.espaco = ps3_espaco;
    io.iniciar = ps3_iniciar;
    io.reabrir = ps3_reabrir;
    io.conferir_indices = ps3_conferir_indices;
    io.publicar = ps3_publicar;
    io.descartar = ps3_descartar;
    io.progresso = ps3_progresso;
    io.categorias = ps3_categorias;

    memset(selo, 0, sizeof(selo));
    memcpy(selo, "BT3X360-ISO", 11);

    r = IsoConv_Executar(&io, selo, erro_out, erro_tam);
    if (ctx.fd_orig >= 0) sysFsClose(ctx.fd_orig);
    if (ctx.fd_tmp >= 0) sysFsClose(ctx.fd_tmp);
    if (r == IC_OK) { s_fase = IC_PUBLICAR; s_pct = 100; }
    return r;
}
