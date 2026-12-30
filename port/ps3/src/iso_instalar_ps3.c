#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <sys/memory.h>
#include <time.h>
#include <lv2/sysfs.h>
#include <ppu-lv2.h>
static int ps3_lv2_rename(const char *src, const char *dst) {
    lv2syscall2(812, (u64)(uintptr_t)src, (u64)(uintptr_t)dst);
    return_to_user_prog(int);
}
#include "iso_conv.h"
#include "iso_selo.h"
#include "iso_instalar_ps3.h"

#define MAX_META 256
typedef struct {
    conv_u32 pos;
    unsigned n;
    conv_u8 *buf;
} MetaPs3;

typedef struct {
    int fd_orig;
    int fd_tmp;
    int fluxo;
    MetaPs3 meta[MAX_META];
    unsigned nmeta;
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

static int ps3_tamanho(void *ctx, int ler_origem, conv_u32 *bytes_out) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    int fd = ler_origem ? c->fd_tmp : c->fd_orig;
    uint64_t end_pos = 0, cur_pos = 0;
    if (fd < 0) return 0;
    if (sysFsLseek(fd, 0, SEEK_END, &end_pos) != 0) return 0;
    sysFsLseek(fd, 0, SEEK_SET, &cur_pos);
    if (end_pos > 0xFFFFFFFFULL) return 0;
    *bytes_out = (conv_u32)end_pos;
    return 1;
}

static int ler_direto(InstalarPs3 *c, int ler_origem, conv_u32 pos_bytes, void *buf, unsigned tam_bytes) {
    int fd = ler_origem ? c->fd_tmp : c->fd_orig;
    uint64_t pos = 0, got = 0;
    if (fd < 0 || sysFsLseek(fd, (int64_t)(uint64_t)pos_bytes, SEEK_SET, &pos) != 0) return 0;
    return (sysFsRead(fd, buf, (uint64_t)tam_bytes, &got) == 0 && got == (uint64_t)tam_bytes);
}

static int ps3_ler(void *ctx, int ler_origem, conv_u32 pos_bytes, void *buf, unsigned tam_bytes) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    unsigned i;
    conv_u8 *dest = (conv_u8 *)buf;
    if (ler_origem == 1) return ler_direto(c, 1, pos_bytes, buf, tam_bytes);
    if (!c->fluxo) {
        MetaPs3 *m;
        for (i = 0; i < c->nmeta; i++) {
            if (c->meta[i].pos == pos_bytes && c->meta[i].n == tam_bytes) {
                memcpy(buf, c->meta[i].buf, tam_bytes);
                return 1;
            }
        }
        if (c->nmeta == MAX_META || tam_bytes > 16U * 1024U * 1024U) return 0;
        m = &c->meta[c->nmeta];
        m->buf = (conv_u8 *)malloc(tam_bytes);
        if (!m->buf) return 0;
        m->pos = pos_bytes;
        m->n = tam_bytes;
        c->nmeta++;
        if (!ler_direto(c, 0, pos_bytes, m->buf, tam_bytes)) return 0;
        memcpy(buf, m->buf, tam_bytes);
        return 1;
    }
    if (!ler_direto(c, 0, pos_bytes, dest, tam_bytes)) return 0;
    for (i = 0; i < c->nmeta; i++) {
        const MetaPs3 *m = &c->meta[i];
        conv_u32 a = m->pos > pos_bytes ? m->pos : pos_bytes;
        conv_u32 b = (m->pos + m->n < pos_bytes + tam_bytes) ? (m->pos + m->n) : (pos_bytes + tam_bytes);
        if (a < b && memcmp(dest + (a - pos_bytes), m->buf + (a - m->pos), b - a) != 0) return 0;
    }
    return 1;
}

static int ps3_antecipar(void *ctx, int ler_origem, conv_u32 pos_bytes, void *buf, unsigned tam_bytes) {
    return ps3_ler(ctx, ler_origem, pos_bytes, buf, tam_bytes);
}
static int ps3_esperar_leitura(void *ctx) { (void)ctx; return 1; }

static int ps3_enviar(void *ctx, conv_u32 pos_bytes, const void *buf, unsigned tam_bytes) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    uint64_t pos = 0, put = 0;
    if (c->fd_tmp < 0 || sysFsLseek(c->fd_tmp, (int64_t)(uint64_t)pos_bytes, SEEK_SET, &pos) != 0) return 0;
    return (sysFsWrite(c->fd_tmp, buf, (uint64_t)tam_bytes, &put) == 0 && put == (uint64_t)tam_bytes);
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

static void *ps3_alocar(unsigned n) {
    sys_mem_addr_t addr32 = 0;
    size_t sz = (n ? (size_t)n : 65536u);
    sz = (sz + 65535u) & ~65535u;
    int rc = sysMemoryAllocate(sz, SYS_MEMORY_PAGE_SIZE_64K, &addr32);
    if (rc == 0) return (void *)(uintptr_t)addr32;
    hw_err("ps3_alocar_lv2", rc, (u64)sz, 0);
    return memalign(128, n ? n : 128);
}
static void ps3_liberar(void *p) {
    if (!p) return;
    if (((uintptr_t)p & 0xFFFFu) == 0 && sysMemoryFree((u32)(uintptr_t)p) == 0) return;
    free(p);
}

static conv_u32 ps3_relogio(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (conv_u32)(sec * 1000ULL + (nsec / 1000000ULL));
}

static int ps3_espaco(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    uint32_t bsz = 0;
    uint64_t free_b = 0;
    if (sysFsGetFreeSize("/dev_hdd0", &bsz, &free_b) != 0) return 1;
    return ((uint64_t)bsz * free_b) >= 3221225472ULL;
}

static int ps3_iniciar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    sysFsUnlink(c->path_tmp);
    if (sysFsOpen(c->path_tmp, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &c->fd_tmp, NULL, 0) != 0) return 0;
    sysFsClose(c->fd_tmp);
    c->fd_tmp = -1;
    if (sysFsOpen(c->path_tmp, SYS_O_RDWR, &c->fd_tmp, NULL, 0) != 0) return 0;
    c->fluxo = 1;
    return 1;
}

static int ps3_reabrir(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->fd_tmp >= 0) { sysFsClose(c->fd_tmp); c->fd_tmp = -1; }
    return sysFsOpen(c->path_tmp, SYS_O_RDONLY, &c->fd_tmp, NULL, 0) == 0;
}

static int ps3_conferir_indices(void *ctx, conv_u32 *relidos) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    conv_u8 buf[2048];
    unsigned i;
    for (i = 0; i < c->nmeta; i++) {
        const MetaPs3 *m = &c->meta[i];
        unsigned p = 0;
        while (p < m->n) {
            unsigned z = (m->n - p > sizeof(buf)) ? sizeof(buf) : (m->n - p);
            if (!ler_direto(c, 0, m->pos + p, buf, z) || memcmp(buf, m->buf + p, z) != 0) return 0;
            p += z;
            if (relidos) *relidos += z;
        }
    }
    return 1;
}

static int ps3_publicar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->fd_orig >= 0) { sysFsClose(c->fd_orig); c->fd_orig = -1; }
    if (c->fd_tmp >= 0) { sysFsClose(c->fd_tmp); c->fd_tmp = -1; }
    sysFsUnlink(c->path_dst);
    int rr = ps3_lv2_rename(c->path_tmp, c->path_dst); if (rr != 0) hw_err("sysLv2FsRename", rr, 0, 0); return rr == 0;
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
    snprintf(tmp, sizeof(tmp), "%s/bt3.iso.tmp", base);
    return sysFsUnlink(tmp) == 0 ? 1 : 0;
}

int Ps3IsoInstalar_Executar(const char *origem, const char *dir_base, char *erro_out, unsigned int erro_tam) {
    InstalarPs3 ctx;
    IsoConvIO io;
    
    const char *base = dir_base ? dir_base : "/dev_hdd0/game/BT3PS3000/USRDIR";
    unsigned i;
    int r;

    memset(&ctx, 0, sizeof(ctx));
    ctx.fd_orig = -1;
    ctx.fd_tmp = -1;
    snprintf(ctx.dir_base, sizeof(ctx.dir_base), "%s", base);
    snprintf(ctx.path_tmp, sizeof(ctx.path_tmp), "%s/bt3.iso.tmp", base);
    snprintf(ctx.path_dst, sizeof(ctx.path_dst), "%s/bt3.iso", base);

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
    r = IsoConv_Executar(&io, sIsoSelo, erro_out, erro_tam);
    for (i = 0; i < ctx.nmeta; i++) free(ctx.meta[i].buf);
    if (ctx.fd_orig >= 0) sysFsClose(ctx.fd_orig);
    if (ctx.fd_tmp >= 0) sysFsClose(ctx.fd_tmp);
    if (r == IC_OK) { s_fase = IC_PUBLICAR; s_pct = 100; }
    return r;
}
