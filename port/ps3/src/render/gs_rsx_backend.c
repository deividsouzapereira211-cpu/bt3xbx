#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <malloc.h>
#include <math.h>
#include "gs_draw.h"

extern int       rsx_init(void);
extern void      Rsx_PresentRaw(const uint32_t *rgba, int w, int h);
extern uint32_t *Rsx_GetFb(int *w, int *h);

typedef struct {
    uint32_t  w, h;
    uint32_t *rgba;
} Ps3TexObj;

static Ps3TexObj *sWhiteObj = NULL;
static Ps3TexObj *sTargetCol[MAX_TARGETS];
static Ps3TexObj *sTargetAux[MAX_TARGETS];
static Ps3TexObj *sTargetDep[MAX_TARGETS];
static float     *sZBuf = NULL;
static int        sZW = 0, sZH = 0;

static int ps3_be_init(void) {
    if (!rsx_init()) return 0;
    if (!sWhiteObj) {
        sWhiteObj = (Ps3TexObj *)malloc(sizeof(Ps3TexObj));
        if (sWhiteObj) {
            sWhiteObj->w = 1;
            sWhiteObj->h = 1;
            sWhiteObj->rgba = (uint32_t *)malloc(4);
            if (sWhiteObj->rgba) sWhiteObj->rgba[0] = 0xFFFFFFFFu;
        }
    }
    return 1;
}

static GsTex ps3_be_white(void) { return (GsTex)(uintptr_t)sWhiteObj; }

static GsTex ps3_be_tex_create(uint32_t w, uint32_t h, int format, int levels) {
    Ps3TexObj *t;
    (void)format; (void)levels;
    if (w == 0 || h == 0 || w > 2048 || h > 2048) return 0;
    t = (Ps3TexObj *)calloc(1, sizeof(Ps3TexObj));
    if (!t) return 0;
    t->w = w; t->h = h;
    t->rgba = (uint32_t *)calloc((size_t)w * (size_t)h, 4);
    if (!t->rgba) { free(t); return 0; }
    return (GsTex)(uintptr_t)t;
}

static int ps3_be_tex_upload(GsTex tex, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    Ps3TexObj *t = (Ps3TexObj *)(uintptr_t)tex;
    (void)format;
    if (!t || !t->rgba || !px) { free((void *)px); return 0; }
    if (level == 0 && w == t->w && h == t->h && bytes >= w * h * 4) {
        memcpy(t->rgba, px, (size_t)w * (size_t)h * 4);
    }
    free((void *)px);
    return 1;
}

static void ps3_be_tex_destroy(GsTex tex) {
    Ps3TexObj *t = (Ps3TexObj *)(uintptr_t)tex;
    if (!t || t == sWhiteObj) return;
    free(t->rgba);
    free(t);
}

static int ps3_be_tex_slots(void) { return 256; }

static void ps3_be_target_ensure(int i) {
    if (i < 0 || i >= MAX_TARGETS) return;
    if (!sTargetCol[i]) sTargetCol[i] = (Ps3TexObj *)(uintptr_t)ps3_be_tex_create(640, 448, 0, 1);
}

static void ps3_be_target_drop(int i) {
    if (i < 0 || i >= MAX_TARGETS) return;
    if (sTargetCol[i]) { ps3_be_tex_destroy((GsTex)(uintptr_t)sTargetCol[i]); sTargetCol[i] = NULL; }
    if (sTargetAux[i]) { ps3_be_tex_destroy((GsTex)(uintptr_t)sTargetAux[i]); sTargetAux[i] = NULL; }
    if (sTargetDep[i]) { ps3_be_tex_destroy((GsTex)(uintptr_t)sTargetDep[i]); sTargetDep[i] = NULL; }
}

static GsTex ps3_be_target_color(int i) { return (i >= 0 && i < MAX_TARGETS) ? (GsTex)(uintptr_t)sTargetCol[i] : 0; }
static GsTex ps3_be_target_aux(int i)   { return (i >= 0 && i < MAX_TARGETS) ? (GsTex)(uintptr_t)sTargetAux[i] : 0; }
static GsTex ps3_be_target_depth(int i) { return (i >= 0 && i < MAX_TARGETS) ? (GsTex)(uintptr_t)sTargetDep[i] : 0; }
static int   ps3_be_pipe_get(uint32_t key) { (void)key; return 1; }
static void  ps3_be_scale_changed(void) {}

static inline void plot_px(uint32_t *fb, int fw, int fh, int x, int y, uint32_t argb, uint8_t a) {
    if ((unsigned)x >= (unsigned)fw || (unsigned)y >= (unsigned)fh || a == 0) return;
    if (a >= 250) { fb[y * fw + x] = argb; return; }
    uint32_t dst = fb[y * fw + x];
    uint32_t inv = 255u - a;
    uint32_t r = (((argb >> 16) & 0xFF) * a + ((dst >> 16) & 0xFF) * inv) >> 8;
    uint32_t g = (((argb >> 8)  & 0xFF) * a + ((dst >> 8)  & 0xFF) * inv) >> 8;
    uint32_t b = (( argb        & 0xFF) * a + ( dst        & 0xFF) * inv) >> 8;
    fb[y * fw + x] = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline void mul_mat4_vec4(const float m[16], const float v[4], float out[4]) {
    out[0] = m[0]*v[0] + m[4]*v[1] + m[8]*v[2]  + m[12]*v[3];
    out[1] = m[1]*v[0] + m[5]*v[1] + m[9]*v[2]  + m[13]*v[3];
    out[2] = m[2]*v[0] + m[6]*v[1] + m[10]*v[2] + m[14]*v[3];
    out[3] = m[3]*v[0] + m[7]*v[1] + m[11]*v[2] + m[15]*v[3];
}

static inline void mul_mat3_vec3(const float m[16], const float v[3], float out[3]) {
    out[0] = m[0]*v[0] + m[4]*v[1] + m[8]*v[2];
    out[1] = m[1]*v[0] + m[5]*v[1] + m[9]*v[2];
    out[2] = m[2]*v[0] + m[6]*v[1] + m[10]*v[2];
}

typedef struct {
    float sx, sy, sz, invw;
    float u, v;
    float r, g, b, a;
} ScreenVtx3D;

/* Layout oficial de gs_draw.h: 12 floats por vertice -> pos[0..3], normal[4..7], st[8..11] */
static void xform_vu_vert(int vu_mode, const float in[12], const Vu0Uniform *u, int fw, int fh, ScreenVtx3D *out) {
    float s[4];
    if (vu_mode == 1) {
        float w = (u->misc[3] == 4.0f) ? 1.0f : in[3];
        float da[4] = { in[0] - u->pivotA[0], in[1] - u->pivotA[1], in[2] - u->pivotA[2], 1.0f };
        float db[4] = { in[0] - u->pivotB[0], in[1] - u->pivotB[1], in[2] - u->pivotB[2], 1.0f };
        float pa[4], pb[4], p[4];
        mul_mat4_vec4(u->boneA, da, pa);
        mul_mat4_vec4(u->boneB, db, pb);
        p[0] = pb[0] + (pa[0] - pb[0]) * w;
        p[1] = pb[1] + (pa[1] - pb[1]) * w;
        p[2] = pb[2] + (pa[2] - pb[2]) * w;
        p[3] = 1.0f;
        mul_mat4_vec4(u->screen, p, s);
        if (u->misc[3] == 2.0f && s[3] < 0.0f) { s[0]=-s[0]; s[1]=-s[1]; s[2]=-s[2]; s[3]=-s[3]; }
        if (u->misc[3] == 5.0f) {
            out->u = (u->light[0]*in[4] + u->light[1]*in[5] + u->light[2]*in[6] + u->light[3]) * 0.5f + 0.5f;
            out->v = (u->light2[0]*in[4] + u->light2[1]*in[5] + u->light2[2]*in[6] + u->light2[3]) * 0.5f + 0.5f;
            out->r = u->color1[0]; out->g = u->color1[1]; out->b = u->color1[2]; out->a = u->color1[3];
        } else if (u->misc[3] >= 3.0f) {
            out->u = in[8]; out->v = in[9];
            out->r = in[4]; out->g = in[5]; out->b = in[6];
            out->a = (u->misc[3] == 4.0f) ? u->color0[3] : in[7];
        } else if (u->misc[3] != 1.0f) {
            out->u = in[8]; out->v = in[9];
            out->r = u->color0[0]; out->g = u->color0[1]; out->b = u->color0[2]; out->a = u->color0[3];
        } else {
            float na3[3], nb3[3];
            mul_mat3_vec3(u->boneA, &in[4], na3);
            mul_mat3_vec3(u->boneB, &in[4], nb3);
            float na = u->light[0]*na3[0] + u->light[1]*na3[1] + u->light[2]*na3[2];
            float nb = u->light[0]*nb3[0] + u->light[1]*nb3[1] + u->light[2]*nb3[2];
            out->u = ((nb + (na - nb) * w) + u->light[3]) * 0.5f + 0.5f;
            out->v = 0.0f;
            out->r = u->color1[0]; out->g = u->color1[1]; out->b = u->color1[2]; out->a = u->color1[3];
        }
    } else if (vu_mode == 2) {
        mul_mat4_vec4(u->screen, in, s);
        out->u = in[8]; out->v = in[9];
        out->r = in[4]; out->g = in[5]; out->b = in[6]; out->a = in[7];
    } else {
        float p[4] = { in[0], in[1], in[2], 1.0f };
        float c[4];
        mul_mat4_vec4(u->screen, p, s);
        mul_mat4_vec4(u->boneA, p, c);
        float stx = (c[0] * u->pivotA[0] + 1.0f) * 0.5f;
        float sty = (c[1] * u->pivotA[0] + 1.0f) * 0.5f;
        out->u = stx * u->pivotB[0];
        out->v = sty * u->pivotB[1];
        out->r = in[4]; out->g = in[5]; out->b = in[6]; out->a = in[7];
    }

    if (s[3] <= 0.0001f) { out->invw = 0.0f; return; }
    out->invw = 1.0f / s[3];
    float gx = s[0] * out->invw - u->misc[0];
    float gy = s[1] * out->invw - u->misc[1];
    out->sx = (gx / 1024.0f) * (float)fw;
    out->sy = (gy / 1024.0f) * (float)fh;
    out->sz = (u->misc[2] > 0.0f) ? (s[2] / u->misc[2]) * out->invw : 0.5f;
}

static void draw_tri_3d(uint32_t *fb, float *zb, int fw, int fh,
                        const ScreenVtx3D *v0, const ScreenVtx3D *v1, const ScreenVtx3D *v2,
                        const Ps3TexObj *tex) {
    if (v0->invw <= 0.0f || v1->invw <= 0.0f || v2->invw <= 0.0f) return;
    float area = (v1->sx - v0->sx)*(v2->sy - v0->sy) - (v2->sx - v0->sx)*(v1->sy - v0->sy);
    if (fabsf(area) < 0.01f) return;
    float inv_area = 1.0f / area;

    int minx = (int)floorf(fminf(v0->sx, fminf(v1->sx, v2->sx)));
    int maxx = (int)ceilf (fmaxf(v0->sx, fmaxf(v1->sx, v2->sx)));
    int miny = (int)floorf(fminf(v0->sy, fminf(v1->sy, v2->sy)));
    int maxy = (int)ceilf (fmaxf(v0->sy, fmaxf(v1->sy, v2->sy)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= fw) maxx = fw - 1;
    if (maxy >= fh) maxy = fh - 1;

    for (int y = miny; y <= maxy; y++) {
        float py = (float)y + 0.5f;
        for (int x = minx; x <= maxx; x++) {
            float px = (float)x + 0.5f;
            float w0 = ((v1->sx - px)*(v2->sy - py) - (v2->sx - px)*(v1->sy - py)) * inv_area;
            float w1 = ((v2->sx - px)*(v0->sy - py) - (v0->sx - px)*(v2->sy - py)) * inv_area;
            float w2 = 1.0f - w0 - w1;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

            float z = w0 * v0->sz + w1 * v1->sz + w2 * v2->sz;
            if (z < 0.0f || z > 1.0f) continue;
            int idx = y * fw + x;
            if (zb && z < zb[idx]) continue;
            if (zb) zb[idx] = z;

            uint32_t c = 0xFFFFFFFFu;
            if (tex && tex->rgba) {
                float u = w0 * v0->u + w1 * v1->u + w2 * v2->u;
                float v = w0 * v0->v + w1 * v1->v + w2 * v2->v;
                int tx = ((int)(u * (float)tex->w)) & (tex->w - 1);
                int ty = ((int)(v * (float)tex->h)) & (tex->h - 1);
                c = tex->rgba[ty * tex->w + tx];
            }
            float cr = (w0*v0->r + w1*v1->r + w2*v2->r) * (1.0f / 128.0f);
            float cg = (w0*v0->g + w1*v1->g + w2*v2->g) * (1.0f / 128.0f);
            float cb = (w0*v0->b + w1*v1->b + w2*v2->b) * (1.0f / 128.0f);
            float ca = (w0*v0->a + w1*v1->a + w2*v2->a) * (1.0f / 128.0f);
            uint32_t r = (uint32_t)(((c >> 16) & 0xFF) * cr); if (r > 255) r = 255;
            uint32_t g = (uint32_t)(((c >> 8)  & 0xFF) * cg); if (g > 255) g = 255;
            uint32_t b = (uint32_t)(( c        & 0xFF) * cb); if (b > 255) b = 255;
            uint32_t a = (uint32_t)(((c >> 24) & 0xFF) * ca); if (a > 255) a = 255;
            plot_px(fb, fw, fh, x, y, 0xFF000000u | (r << 16) | (g << 8) | b, (uint8_t)a);
        }
    }
}

static void draw_sprite_rsx(uint32_t *fb, int fw, int fh, const Vtx *v0, const Vtx *v1, const Ps3TexObj *tex) {
    float sx = (float)fw / (640.0f * (float)(gsScale > 0 ? gsScale : 1));
    float sy = (float)fh / (448.0f * (float)(gsScale > 0 ? gsScale : 1));
    int x0 = (int)(v0->x * sx), y0 = (int)(v0->y * sy);
    int x1 = (int)(v1->x * sx), y1 = (int)(v1->y * sy);
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    int cx0 = x0 < 0 ? 0 : x0, cy0 = y0 < 0 ? 0 : y0;
    int cx1 = x1 > fw ? fw : x1, cy1 = y1 > fh ? fh : y1;
    for (int y = cy0; y < cy1; y++) {
        float tv = v0->t + (v1->t - v0->t) * ((float)(y - y0) / (float)h);
        int ty = tex ? ((int)(tv * (float)tex->h) & (tex->h - 1)) : 0;
        for (int x = cx0; x < cx1; x++) {
            uint32_t c = 0xFFFFFFFFu;
            if (tex && tex->rgba) {
                float su = v0->s + (v1->s - v0->s) * ((float)(x - x0) / (float)w);
                int tx = (int)(su * (float)tex->w) & (tex->w - 1);
                c = tex->rgba[ty * tex->w + tx];
            }
            uint8_t a = (uint8_t)(((c >> 24) * v1->a) >> 8);
            uint8_t r = (uint8_t)((((c >> 16) & 0xFF) * v1->r) >> 7);
            uint8_t g = (uint8_t)((((c >> 8)  & 0xFF) * v1->g) >> 7);
            uint8_t b = (uint8_t)((( c        & 0xFF) * v1->b) >> 7);
            plot_px(fb, fw, fh, x, y, 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b, a);
        }
    }
}

static void ps3_be_frame_end(void) {
    int fw = 0, fh = 0;
    uint32_t *fb = Rsx_GetFb(&fw, &fh);
    if (fb && fw > 0 && fh > 0 && gsDraws) {
        if (!sZBuf || sZW != fw || sZH != fh) {
            free(sZBuf);
            sZBuf = (float *)malloc((size_t)fw * (size_t)fh * sizeof(float));
            sZW = fw; sZH = fh;
        }
        memset(fb, 0, (size_t)fw * (size_t)fh * 4);
        if (sZBuf) memset(sZBuf, 0, (size_t)fw * (size_t)fh * sizeof(float));

        for (uint32_t i = 0; i < gsDrawCount; i++) {
            const GsDraw *d = &gsDraws[i];
            if (d->native != 0) continue;
            const Ps3TexObj *tex = (const Ps3TexObj *)(uintptr_t)d->tex;
            if (d->vu == 0 && gsVerts) {
                if (d->count >= 2 && (d->count % 2) == 0) {
                    for (uint32_t k = 0; k + 1 < d->count; k += 2) {
                        if (d->first + k + 1 < gsVertCount)
                            draw_sprite_rsx(fb, fw, fh, &gsVerts[d->first + k], &gsVerts[d->first + k + 1], tex);
                    }
                }
            } else if (d->vu >= 1 && d->vu <= 3 && gsVuVerts && gsVuIdx && gsVuUni &&
                       d->uniform >= 0 && (uint32_t)d->uniform < gsVuUniCount) {
                const Vu0Uniform *u = &gsVuUni[d->uniform];
                for (uint32_t k = 0; k + 2 < d->count; k += 3) {
                    if (d->first + k + 2 >= gsVuIdxCount) break;
                    uint32_t i0 = gsVuIdx[d->first + k];
                    uint32_t i1 = gsVuIdx[d->first + k + 1];
                    uint32_t i2 = gsVuIdx[d->first + k + 2];
                    if (i0 >= gsVuVertCount || i1 >= gsVuVertCount || i2 >= gsVuVertCount) continue;
                    ScreenVtx3D sv0, sv1, sv2;
                    xform_vu_vert(d->vu, &gsVuVerts[i0 * 12], u, fw, fh, &sv0);
                    xform_vu_vert(d->vu, &gsVuVerts[i1 * 12], u, fw, fh, &sv1);
                    xform_vu_vert(d->vu, &gsVuVerts[i2 * 12], u, fw, fh, &sv2);
                    draw_tri_3d(fb, sZBuf, fw, fh, &sv0, &sv1, &sv2, tex);
                }
            }
        }
        Rsx_PresentRaw(fb, fw, fh);
    }
    gsDrawCount = 0;
    gsVertCount = 0;
    gsVuVertCount = 0;
    gsVuIdxCount = 0;
    gsVuUniCount = 0;
}

GsBackend sVulkanBackend = {
    "ps3-rsx-3d", ps3_be_init, ps3_be_frame_end, ps3_be_scale_changed, ps3_be_white,
    ps3_be_tex_create, ps3_be_tex_upload, ps3_be_tex_destroy, ps3_be_tex_slots,
    ps3_be_target_ensure, ps3_be_target_drop, ps3_be_target_color, ps3_be_target_aux,
    ps3_be_target_depth, ps3_be_pipe_get
};

GsBackend sGlBackend = {
    "ps3-rsx-3d-gl", ps3_be_init, ps3_be_frame_end, ps3_be_scale_changed, ps3_be_white,
    ps3_be_tex_create, ps3_be_tex_upload, ps3_be_tex_destroy, ps3_be_tex_slots,
    ps3_be_target_ensure, ps3_be_target_drop, ps3_be_target_color, ps3_be_target_aux,
    ps3_be_target_depth, ps3_be_pipe_get
};
