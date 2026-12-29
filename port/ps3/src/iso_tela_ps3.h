#ifndef PS3_ISO_TELA_H
#define PS3_ISO_TELA_H

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "iso_conv.h"

extern uint32_t *Rsx_GetBackBuffer(void);
extern uint32_t Rsx_GetPitchPixels(void);
extern uint32_t Rsx_GetWidth(void);
extern uint32_t Rsx_GetHeight(void);

static const unsigned char ps3_letras[][7] = {
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12},    {17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},  {31,4,4,4,4,4,4},      {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},    {31,1,2,4,8,16,31},    {14,17,19,21,25,17,14},
    {4,12,4,4,4,4,14},     {14,17,1,2,4,8,31},    {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2},    {31,16,16,30,1,1,30},  {14,16,16,30,17,17,14},
    {31,1,2,4,8,8,8},      {14,17,17,14,17,17,14},{14,17,17,15,1,1,14},
    {0,0,0,0,0,12,12},     {17,2,4,8,16,17,0},    {1,1,2,4,8,16,16},
    {0,0,0,31,0,0,0},      {16,16,8,4,2,1,1},     {4,4,4,4,4,4,4},
    {14,8,8,8,8,8,14},     {14,2,2,2,2,2,14},     {10,10,31,10,31,10,10},
    {0,12,12,0,12,12,0},   {16,8,4,2,4,8,16},     {14,17,1,2,4,0,4},
    {0,0,0,0,12,4,8},      {1,2,4,8,4,2,1}
};

static int ps3_indiceLetra(int c) {
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= '0' && c <= '9') return 26 + c - '0';
    switch (c) {
    case '.': return 36; case '%': return 37; case '/': return 38; case '-': return 39;
    case '\\': return 40; case '|': return 41; case '[': return 42; case ']': return 43;
    case '#': return 44; case ':': return 45; case '>': return 46; case '?': return 47;
    case ',': return 48; case '<': return 49;
    }
    return -1;
}

static void ps3_fillRect(int x0, int y0, int x1, int y1, uint32_t cor) {
    uint32_t *fb = Rsx_GetBackBuffer();
    uint32_t pitch = Rsx_GetPitchPixels(), sw = Rsx_GetWidth(), sh = Rsx_GetHeight();
    int r, c;
    if (!fb) return;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if ((uint32_t)x1 > sw) x1 = (int)sw; if ((uint32_t)y1 > sh) y1 = (int)sh;
    for (r = y0; r < y1; r++) {
        uint32_t *row = fb + (uint32_t)r * pitch;
        for (c = x0; c < x1; c++) row[c] = cor;
    }
}

static void ps3_clearAll(uint32_t cor) {
    ps3_fillRect(0, 0, (int)Rsx_GetWidth(), (int)Rsx_GetHeight(), cor);
}

static void ps3_texto(const char *s, int x, int y, int escala, uint32_t cor) {
    for (; *s; s++, x += 6 * escala) {
        int indice = ps3_indiceLetra(*s), j;
        if (indice < 0) continue;
        for (j = 0; j < 7; j++) {
            int i = 0;
            while (i < 5) {
                if (ps3_letras[indice][j] & (16 >> i)) {
                    int fim = i;
                    while (fim < 5 && (ps3_letras[indice][j] & (16 >> fim))) fim++;
                    ps3_fillRect(x + i * escala, y + j * escala, x + fim * escala, y + (j + 1) * escala, cor);
                    i = fim;
                } else i++;
            }
        }
    }
}

#define TELA_FUNDO  0xff000000u
#define TELA_TEXTO  0xffc0c0c0u
#define TELA_OK     0xff40c040u
#define TELA_FALHA  0xffd04040u
#define TELA_ESCALA 3
#define TELA_X      80
#define TELA_Y      90
#define TELA_PASSO  32
#define TELA_COLUNA 42
#define TELA_L_COPIA 1
#define TELA_L_CAT   2
#define TELA_L_VERIF 7

typedef struct {
    int fase;
    IcContas c;
    unsigned pc;
    int falhou;
    unsigned ms;
} Ps3TelaEstado;

static int ps3_telaCategoriaAtual(const Ps3TelaEstado *e) {
    if (e->fase == IC_CONVERTER && e->c.atual >= 0 && e->c.atual < IC_NCATS && e->c.feito[e->c.atual] < e->c.total[e->c.atual])
        return e->c.atual;
    return -1;
}

static int ps3_telaEtapaAtual(const Ps3TelaEstado *e) {
    if (e->fase <= IC_COPIAR) return 0;
    if (e->fase == IC_CONVERTER) return ps3_telaCategoriaAtual(e) >= 0 ? TELA_L_CAT + ps3_telaCategoriaAtual(e) : TELA_L_COPIA;
    return TELA_L_VERIF;
}

static void ps3_telaLinha(char *out, const char *rotulo, const char *contador) {
    int n = sprintf(out, "> %s ", rotulo), k = (int)strlen(contador), pontos = TELA_COLUNA - n - (k ? k + 1 : 0);
    while (pontos-- > 0) out[n++] = '.';
    if (k) n += sprintf(out + n, " %s", contador);
    out[n] = 0;
}

static void ps3_telaMarca(int linha, const char *s, uint32_t cor) {
    ps3_texto(s, TELA_X + (TELA_COLUNA + 1) * 6 * TELA_ESCALA, TELA_Y + linha * TELA_PASSO, TELA_ESCALA, cor);
}

static void ps3_telaDesenhar(const Ps3TelaEstado *e, const char *versao) {
    static const char *cats[5] = { "CONVERTING CHARACTERS", "CONVERTING STAGES", "CONVERTING MENUS", "CONVERTING BATTLE DATA", "CONVERTING SOUNDS" };
    char buf[64], cnt[24], gira[2];
    int i, l = 0, falha = e->falhou ? ps3_telaEtapaAtual(e) : -1;
    unsigned pc = e->pc > 100 ? 100 : e->pc, seg = e->ms / 1000;
    ps3_clearAll(TELA_FUNDO);
    sprintf(buf, "BT3 PS3 %s  ISO CONVERSION", versao);
    ps3_texto(buf, TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    ps3_texto("THIS CAN TAKE UP TO 15 MINUTES.", TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    ps3_texto("DO NOT TURN OFF THE CONSOLE.", TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    l++;
    gira[1] = 0;
    for (i = 0; i <= TELA_L_VERIF; i++, l++) {
        const char *rotulo = i == 0 ? "CHECKING ORIGINAL ISO" : i == TELA_L_COPIA ? "COPYING GAME DATA"
                           : i == TELA_L_VERIF ? "VERIFYING CONVERTED ISO" : cats[i - TELA_L_CAT];
        int ok = 0, gira_agora = 0;
        unsigned giro = e->c.batidas;
        cnt[0] = 0;
        if (i == 0) {
            ok = e->fase >= IC_COPIAR;
        } else if (i == TELA_L_COPIA) {
            if (e->c.passe_total_mb) sprintf(cnt, "%u/%u MB", (unsigned)e->c.passe_mb, (unsigned)e->c.passe_total_mb);
            ok = e->fase >= IC_VERIFICAR;
            gira_agora = !ok && e->fase == IC_CONVERTER && ps3_telaCategoriaAtual(e) < 0;
            giro = e->c.passe_blocos;
        } else if (i == TELA_L_VERIF) {
            if (e->c.verif_total_mb) sprintf(cnt, "%u/%u MB", (unsigned)e->c.verif_mb, (unsigned)e->c.verif_total_mb);
            ok = e->fase >= IC_PUBLICAR;
            gira_agora = !ok && e->fase == IC_VERIFICAR;
            giro = e->c.verif_blocos;
        } else {
            unsigned total = e->c.total[i - TELA_L_CAT], feito = e->c.feito[i - TELA_L_CAT];
            if (total) sprintf(cnt, "%u/%u", feito, total);
            ok = total > 0 && feito == total;
            gira_agora = !ok && ps3_telaCategoriaAtual(e) == i - TELA_L_CAT;
        }
        ps3_telaLinha(buf, rotulo, cnt);
        ps3_texto(buf, TELA_X, TELA_Y + l * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
        if (i == falha) ps3_telaMarca(l, "FAILED", TELA_FALHA);
        else if (ok) ps3_telaMarca(l, "OK", TELA_OK);
        else if (gira_agora) { gira[0] = "|/-\\"[giro & 3]; ps3_telaMarca(l, gira, TELA_TEXTO); }
    }
    {
        int cheias = (int)(pc * 40 / 100);
        buf[0] = ' '; buf[1] = ' '; buf[2] = '[';
        for (i = 0; i < 40; i++) buf[3 + i] = i < cheias ? '#' : '-';
        sprintf(buf + 43, "] %u%%", pc);
        ps3_texto(buf, TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    }
    sprintf(buf, "  ELAPSED %02u:%02u", seg / 60, seg % 60);
    ps3_texto(buf, TELA_X, TELA_Y + l * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
}

#define TELA_P_COLUNAS 60
#define TELA_P_LINHAS  8

static int ps3_telaQuebrar(char linhas[][TELA_P_COLUNAS + 1], int max, const char *s) {
    int n = 0, k = 0;
    while (*s && n < max) {
        int tam = 0;
        while (s[tam] && s[tam] != ' ') tam++;
        if (tam > TELA_P_COLUNAS) tam = TELA_P_COLUNAS;
        if (k && k + 1 + tam > TELA_P_COLUNAS) {
            linhas[n++][k] = 0; k = 0;
            if (n >= max) return n;
        }
        if (k) linhas[n][k++] = ' ';
        memcpy(linhas[n] + k, s, (size_t)tam);
        k += tam; s += tam;
        while (*s && *s != ' ') s++;
        while (*s == ' ') s++;
    }
    if (k && n < max) linhas[n++][k] = 0;
    return n;
}

static void ps3_telaPergunta(const char *versao, const char *titulo, const char *msg, const char *b0, const char *b1, int sel) {
    char buf[256], linhas[TELA_P_LINHAS][TELA_P_COLUNAS + 1];
    int i, n, l = 0, pos;
    ps3_clearAll(TELA_FUNDO);
    sprintf(buf, "BT3 PS3 %s  ISO CONVERSION", versao);
    ps3_texto(buf, TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    l++;
    ps3_texto(titulo, TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    n = ps3_telaQuebrar(linhas, TELA_P_LINHAS, msg);
    for (i = 0; i < n; i++) ps3_texto(linhas[i], TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    l++;
    pos = sprintf(buf, "   ");
    pos += sprintf(buf + pos, sel == 0 ? "> %s <" : "  %s  ", b0);
    if (b1) { pos += sprintf(buf + pos, "    "); sprintf(buf + pos, sel == 1 ? "> %s <" : "  %s  ", b1); }
    ps3_texto(buf, TELA_X, TELA_Y + (l++) * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
    l++;
    ps3_texto(b1 ? "X: SELECT    LEFT/RIGHT: CHOOSE    O: CANCEL" : "X: OK", TELA_X, TELA_Y + l * TELA_PASSO, TELA_ESCALA, TELA_TEXTO);
}

#endif
