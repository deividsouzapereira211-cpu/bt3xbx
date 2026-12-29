#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <sys/stat.h>
#ifdef __lv2ppu__
#include <lv2/sysfs.h>
#else
#include <sys/statvfs.h>
#endif
#include "iso_instalar_ps3.h"

extern const unsigned char sIsoSelo[512];

#define MAX_META 16

typedef struct MetaPs3 {
    conv_u32 pos;
    unsigned n;
    conv_u8 *buf;
} MetaPs3;

typedef struct InstalarPs3 {
    FILE *origem;
    FILE *tmp;
    char caminho_tmp[512];
    char caminho_dest[512];
    MetaPs3 meta[MAX_META];
    unsigned nmeta;
    int fluxo;
    IsoSha sha;
    conv_u32 bytes_lidos[2];
    conv_u32 bytes_gravados;
} InstalarPs3;

static volatile int sFase = 0;
static volatile unsigned sPorcento = 0;
static IcContas sContas;

static conv_u32 ps3_relogio(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return (conv_u32)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
    }
    return (conv_u32)(clock() * 1000 / CLOCKS_PER_SEC);
}

static int ps3_tamanho(void *ctx, int qual, conv_u32 *n) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    FILE *fp = qual ? c->tmp : c->origem;
    off_t cur, fim;
    if (!fp) return 0;
    cur = ftello(fp);
    if (fseeko(fp, 0, SEEK_END) != 0) return 0;
    fim = ftello(fp);
    fseeko(fp, cur, SEEK_SET);
    if (fim < 0 || fim > (off_t)0xFFFFFFFFU) return 0;
    *n = (conv_u32)fim;
    return 1;
}

static int ps3_ler_direto(InstalarPs3 *c, int qual, conv_u32 pos, void *buf, unsigned n) {
    FILE *fp = qual ? c->tmp : c->origem;
    if (!fp) return 0;
    if (fseeko(fp, (off_t)pos, SEEK_SET) != 0) return 0;
    if (fread(buf, 1, n, fp) != n) return 0;
    c->bytes_lidos[qual ? 1 : 0] += n;
    return 1;
}

static int ps3_ler(void *ctx, int qual, conv_u32 pos, void *buf, unsigned n) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    unsigned i;
    conv_u8 *dest = (conv_u8 *)buf;
    if (qual) return ps3_ler_direto(c, qual, pos, buf, n);
    if (!c->fluxo) {
        MetaPs3 *m;
        for (i = 0; i < c->nmeta; i++) {
            if (c->meta[i].pos == pos && c->meta[i].n == n) {
                memcpy(buf, c->meta[i].buf, n);
                return 1;
            }
        }
        if (c->nmeta == MAX_META || n > 1024U * 1024U) return 0;
        m = &c->meta[c->nmeta];
        m->buf = (conv_u8 *)malloc(n);
        if (!m->buf) return 0;
        m->pos = pos;
        m->n = n;
        c->nmeta++;
        if (!ps3_ler_direto(c, 0, pos, m->buf, n)) return 0;
        memcpy(buf, m->buf, n);
        return 1;
    }
    if (!ps3_ler_direto(c, 0, pos, dest, n)) return 0;
    for (i = 0; i < c->nmeta; i++) {
        const MetaPs3 *m = &c->meta[i];
        conv_u32 a = m->pos > pos ? m->pos : pos;
        conv_u32 b = (m->pos + m->n < pos + n) ? (m->pos + m->n) : (pos + n);
        if (a < b && memcmp(dest + (a - pos), m->buf + (a - m->pos), b - a) != 0) {
            return 0;
        }
    }
    return 1;
}

static int ps3_antecipar(void *ctx, int qual, conv_u32 pos, void *buf, unsigned n) {
    return ps3_ler(ctx, qual, pos, buf, n);
}

static int ps3_esperar_leitura(void *ctx) {
    (void)ctx;
    return 1;
}

static int ps3_enviar(void *ctx, conv_u32 pos, const void *buf, unsigned n) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (!c->tmp) return 0;
    IsoSha_Atualizar(&c->sha, buf, n);
    if (fseeko(c->tmp, (off_t)pos, SEEK_SET) != 0) return 0;
    if (fwrite(buf, 1, n, c->tmp) != n) return 0;
    c->bytes_gravados += n;
    return 1;
}

static int ps3_esperar_gravacao(void *ctx) {
    (void)ctx;
    return 1;
}

static void ps3_hash_saida(void *ctx, conv_u8 *hash) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    IsoSha_Final(&c->sha, hash);
}

static void *ps3_alocar(unsigned n) {
    void *p = NULL;
    if (posix_memalign(&p, 128, n ? n : 128) != 0) return NULL;
    return p;
}

static void ps3_liberar(void *p) {
    free(p);
}

static int ps3_espaco(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    char dir[512], *slash;
    snprintf(dir, sizeof(dir), "%s", c->caminho_dest);
    slash = strrchr(dir, '/');
    if (slash) *slash = '\0';
    else strcpy(dir, ".");
#ifdef __lv2ppu__
    {
        uint32_t bsz = 0; uint64_t free_b = 0;
        if (sysFsGetFreeSize(dir, &bsz, &free_b) != 0) return 1;
        return ((uint64_t)bsz * free_b) >= 3221225472ULL;
    }
#else
    {
        struct statvfs st;
        if (statvfs(dir, &st) != 0) return 1;
        return ((uint64_t)st.f_bavail * (uint64_t)st.f_frsize) >= 3221225472ULL;
    }
#endif
}

static int ps3_iniciar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    struct stat st;
    if (stat(c->caminho_dest, &st) == 0) return 0; /* Ja existe ISO convertida */
    remove(c->caminho_tmp);
    c->tmp = fopen(c->caminho_tmp, "w+b");
    if (!c->tmp) return 0;
    c->fluxo = 1;
    return 1;
}

static int ps3_reabrir(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (!c->tmp) return 0;
    if (fflush(c->tmp) != 0 || fclose(c->tmp) != 0) {
        c->tmp = NULL;
        return 0;
    }
    c->tmp = fopen(c->caminho_tmp, "rb");
    return c->tmp != NULL;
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
            if (!ps3_ler_direto(c, 1, m->pos + p, buf, z) || memcmp(buf, m->buf + p, z) != 0) {
                return 0;
            }
            p += z;
            *relidos += z;
        }
    }
    return 1;
}

static int ps3_publicar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->tmp) {
        fclose(c->tmp);
        c->tmp = NULL;
    }
    return rename(c->caminho_tmp, c->caminho_dest) == 0;
}

static void ps3_descartar(void *ctx) {
    InstalarPs3 *c = (InstalarPs3 *)ctx;
    if (c->tmp) {
        fclose(c->tmp);
        c->tmp = NULL;
    }
    remove(c->caminho_tmp);
}

static void ps3_progresso(void *ctx, int fase, conv_u32 p, conv_u32 n) {
    unsigned pct = (n == 0 || p >= n) ? 100U : (unsigned)((double)p * 100.0 / (double)n);
    (void)ctx;
    sFase = fase;
    sPorcento = pct;
}

static void ps3_categorias(void *ctx, const IcContas *cnt) {
    (void)ctx;
    if (cnt) memcpy(&sContas, cnt, sizeof(IcContas));
}

void Ps3IsoInstalar_Progresso(int *fase, unsigned *porcento) {
    if (fase) *fase = sFase;
    if (porcento) *porcento = sPorcento;
}

void Ps3IsoInstalar_Contas(IcContas *c) {
    if (c) memcpy(c, &sContas, sizeof(IcContas));
}

int Ps3IsoInstalar_Limpar(const char *dir_base) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s/bt3-ps3.tmp", dir_base ? dir_base : "/dev_hdd0/game/BT3PS3000/USRDIR");
    remove(tmp);
    return 1;
}

int Ps3IsoInstalar_Executar(const char *origem, const char *dir_base, char *erro_out, unsigned erro_tam) {
    InstalarPs3 c;
    IsoConvIO io;
    char erro[240];
    int r;
    unsigned i;
    const char *base = dir_base ? dir_base : "/dev_hdd0/game/BT3PS3000/USRDIR";

    memset(&c, 0, sizeof(c));
    memset(&io, 0, sizeof(io));
    memset(&sContas, 0, sizeof(sContas));
    memset(erro, 0, sizeof(erro));
    sFase = IC_IDENTIFICAR;
    sPorcento = 0;

    snprintf(c.caminho_tmp, sizeof(c.caminho_tmp), "%s/bt3-ps3.tmp", base);
    snprintf(c.caminho_dest, sizeof(c.caminho_dest), "%s/bt3-ps3.iso", base);

    c.origem = fopen(origem ? origem : PS3_ISO_ORIGEM, "rb");
    if (!c.origem) {
        if (erro_out && erro_tam) snprintf(erro_out, erro_tam, "ISO original nao encontrada em %s", origem ? origem : PS3_ISO_ORIGEM);
        return IC_ORIGEM;
    }

    IsoSha_Iniciar(&c.sha);
    io.ctx = &c;
    io.tamanho = ps3_tamanho;
    io.ler = ps3_ler;
    io.antecipar = ps3_antecipar;
    io.esperar_leitura = ps3_esperar_leitura;
    io.enviar = ps3_enviar;
    io.esperar_gravacao = ps3_esperar_gravacao;
    io.hash_saida = ps3_hash_saida;
    io.relogio = ps3_relogio;
    io.alocar = ps3_alocar;
    io.liberar = ps3_liberar;
    io.espaco = ps3_espaco;
    io.iniciar = ps3_iniciar;
    io.reabrir = ps3_reabrir;
    io.conferir_indices = ps3_conferir_indices;
    io.publicar = ps3_publicar;
    io.descartar = ps3_descartar;
    io.progresso = ps3_progresso;
    io.categorias = ps3_categorias;

    r = IsoConv_Executar(&io, sIsoSelo, erro, sizeof(erro));

    for (i = 0; i < c.nmeta; i++) free(c.meta[i].buf);
    if (c.origem) fclose(c.origem);
    if (c.tmp) fclose(c.tmp);

    if (erro_out && erro_tam) {
        snprintf(erro_out, erro_tam, "%s", erro[0] ? erro : (r == IC_OK ? "OK" : "Falha na conversao da ISO"));
    }
    return r;
}
