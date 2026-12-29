#include <sys/memory.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <rsx/rsx.h>
#include <rsx/gcm_sys.h>
#include <sysutil/video.h>
#include "gs_internal.h"
#include "gs_draw.h"
#include "gs_vp.h"
#include "vu0_vp.h"
#include "vu4_vp.h"
#include "vu6_vp.h"
#include "gs_fp.h"

#define GCM_LABEL_INDEX 255
#define HOST_BUF_SIZE (4 * 1024 * 1024)
#define MAX_RSX_TEX 2048
#define MAX_RSX_PIPES 1024

typedef struct { int used, w, h, fmt; uint32_t pitch, offset; uint8_t *ptr; } RsxTexSlot;
typedef struct { uint32_t key, bkey; int ztst, zwrite, topo, vu, fx; uint32_t wmask; } RsxPipe;

static gcmContextData *sCtx = NULL;
static void *sHostAddr = NULL;
static uint32_t sDispW = 1280, sDispH = 720, sColorPitch = 0, sDepthPitch = 0;
static uint32_t sColorOff[2], sDepthOff = 0, *sColorBuf[2], *sDepthBuf = NULL;
static uint32_t sCurrFb = 0, sFirstFb = 1, sLabelVal = 1;
static rsxVertexProgram *sVpProg[4];
static void *sVpUcode[4];
static rsxFragmentProgram *sFpProg = NULL;
static uint8_t *sFpBuf = NULL;
static uint32_t sFpOff = 0;
static rsxProgramConst *cVu0BoneA, *cVu0BoneB, *cVu0PivotA, *cVu0PivotB, *cVu0Screen, *cVu0Light, *cVu0Color0, *cVu0Color1, *cVu0Misc, *cVu0Light2;
static rsxProgramConst *cVu4Screen, *cVu4Misc;
static rsxProgramConst *cVu6Shadow, *cVu6Scale, *cVu6TexScale, *cVu6Screen, *cVu6Misc;
static rsxProgramConst *cFpMode, *cFpMisc, *cFpRect;
static int32_t sFpTexUnit = 0;
static uint8_t *sVbo2d = NULL, *sVboVu = NULL, *sIboVu = NULL;
static uint32_t sVbo2dOff = 0, sVbo2dCap = 0, sVboVuOff = 0, sVboVuCap = 0, sIboVuOff = 0, sIboVuCap = 0;
static RsxTexSlot sTex[MAX_RSX_TEX];
static int sWhiteTexId = 0, sPipeCount = 0;
static RsxPipe sPipes[MAX_RSX_PIPES];

static void rsx_wait_idle(void) {
    rsxSetWriteBackendLabel(sCtx, GCM_LABEL_INDEX, sLabelVal);
    rsxSetWaitLabel(sCtx, GCM_LABEL_INDEX, sLabelVal++);
    rsxSetWriteBackendLabel(sCtx, GCM_LABEL_INDEX, sLabelVal);
    rsxFlushBuffer(sCtx);
    while (*(vu32 *)gcmGetLabelAddress(GCM_LABEL_INDEX) != sLabelVal) usleep(30);
    sLabelVal++;
}

static void rsx_set_main_rt(uint32_t idx) {
    gcmSurface sf;
    memset(&sf, 0, sizeof(sf));
    sf.colorFormat = GCM_SURFACE_X8R8G8B8;
    sf.colorTarget = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = sf.colorLocation[1] = sf.colorLocation[2] = sf.colorLocation[3] = GCM_LOCATION_RSX;
    sf.colorOffset[0] = sColorOff[idx];
    sf.colorPitch[0] = sColorPitch;
    sf.colorPitch[1] = sf.colorPitch[2] = sf.colorPitch[3] = 64;
    sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    sf.depthLocation = GCM_LOCATION_RSX;
    sf.depthOffset = sDepthOff;
    sf.depthPitch = sDepthPitch;
    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.width = sDispW; sf.height = sDispH;
    rsxSetSurface(sCtx, &sf);
}

static int rsx_tex_create(int w, int h, int fmt) {
    int id; uint32_t pitch, bytes; uint8_t *p;
    for (id = 1; id < MAX_RSX_TEX; id++) if (!sTex[id].used) break;
    if (id >= MAX_RSX_TEX) return 0;
    if (w < 1) w = 1; if (h < 1) h = 1;
    pitch = (uint32_t)w * 4; bytes = pitch * (uint32_t)h;
    p = (uint8_t *)rsxMemalign(128, bytes);
    if (!p) return 0;
    memset(p, 0xFF, bytes);
    sTex[id].used = 1; sTex[id].w = w; sTex[id].h = h; sTex[id].fmt = fmt;
    sTex[id].pitch = pitch; sTex[id].ptr = p;
    rsxAddressToOffset(p, &sTex[id].offset);
    return id;
}

static void rsx_tex_upload(int tex, int x, int y, int w, int h, const void *rgba) {
    const uint8_t *src = (const uint8_t *)rgba;
    int row, col;
    if (tex <= 0 || tex >= MAX_RSX_TEX || !sTex[tex].used || !src) return;
    for (row = 0; row < h; row++) {
        int dy = y + row; uint8_t *dst;
        if (dy < 0 || dy >= sTex[tex].h) continue;
        dst = sTex[tex].ptr + (size_t)dy * sTex[tex].pitch;
        for (col = 0; col < w; col++) {
            int dx = x + col; const uint8_t *s = src + ((size_t)row * (size_t)w + (size_t)col) * 4; uint8_t *d;
            if (dx < 0 || dx >= sTex[tex].w) continue;
            d = dst + (size_t)dx * 4;
            d[0] = s[3]; d[1] = s[0]; d[2] = s[1]; d[3] = s[2];
        }
    }
}

static void rsx_tex_destroy(int tex) {
    if (tex <= 0 || tex >= MAX_RSX_TEX || !sTex[tex].used) return;
    if (sTex[tex].ptr) rsxFree(sTex[tex].ptr);
    memset(&sTex[tex], 0, sizeof(sTex[tex]));
}

static int rsx_white_tex(void) { return sWhiteTexId; }
static void rsx_target_ensure(int target) { (void)target; }
static void rsx_target_drop(int target) { (void)target; }
static int rsx_target_tex(int target, int aux) { (void)target; (void)aux; return sWhiteTexId; }
static void rsx_fb_upload(int second) { (void)second; }
static void rsx_native(int effect) { (void)effect; }

static int rsx_pipe_get(uint32_t key) {
    int i; RsxPipe *p;
    for (i = 0; i < sPipeCount; i++) if (sPipes[i].key == key) return i;
    if (sPipeCount >= MAX_RSX_PIPES) return 0;
    p = &sPipes[sPipeCount];
    p->key = key; p->bkey = key & 0x1FF; p->ztst = (int)((key >> 10) & 3);
    p->zwrite = (int)((key >> 12) & 1); p->topo = (int)((key >> 13) & 3);
    p->vu = (int)((key >> 20) & 3); p->fx = (int)((key >> 22) & 1); p->wmask = (key >> 16) & 15;
    return sPipeCount++;
}

static void rsx_bind_tex(int texId, int filt, int clampU, int clampV) {
    gcmTexture gt;
    uint32_t mag = filt ? GCM_TEXTURE_LINEAR : GCM_TEXTURE_NEAREST;
    uint32_t wu = clampU ? GCM_TEXTURE_CLAMP : 1;
    uint32_t wv = clampV ? GCM_TEXTURE_CLAMP : 1;
    if (texId <= 0 || texId >= MAX_RSX_TEX || !sTex[texId].used) texId = sWhiteTexId;
    memset(&gt, 0, sizeof(gt));
    gt.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
    gt.mipmap = 1; gt.dimension = GCM_TEXTURE_DIMS_2D; gt.cubemap = GCM_FALSE;
    gt.remap = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
                (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
                (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
                (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
                (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
                (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
                (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
                (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));
    gt.width = (u16)sTex[texId].w; gt.height = (u16)sTex[texId].h; gt.depth = 1;
    gt.location = GCM_LOCATION_RSX; gt.pitch = sTex[texId].pitch; gt.offset = sTex[texId].offset;
    rsxLoadTexture(sCtx, (u8)sFpTexUnit, &gt);
    rsxTextureControl(sCtx, (u8)sFpTexUnit, GCM_TRUE, 0 << 8, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(sCtx, (u8)sFpTexUnit, 0, mag, mag, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(sCtx, (u8)sFpTexUnit, wu, wv, GCM_TEXTURE_CLAMP, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

static void rsx_apply_pipe(const RsxPipe *p) {
    uint32_t cmask = 0;
    if (p->wmask & GS_CC_R) cmask |= GCM_COLOR_MASK_R;
    if (p->wmask & GS_CC_G) cmask |= GCM_COLOR_MASK_G;
    if (p->wmask & GS_CC_B) cmask |= GCM_COLOR_MASK_B;
    if (p->wmask & GS_CC_A) cmask |= GCM_COLOR_MASK_A;
    rsxSetColorMask(sCtx, cmask);
    if (p->bkey & 1) {
        int k0 = (int)((p->bkey >> 1) & 7), k1 = (int)((p->bkey >> 4) & 7), C = (int)((p->bkey >> 7) & 3);
        u16 fc = (C == 0) ? GCM_SRC_ALPHA : (C == 1) ? GCM_DST_ALPHA : GCM_CONSTANT_COLOR;
        u16 fi = (C == 0) ? GCM_ONE_MINUS_SRC_ALPHA : (C == 1) ? GCM_ONE_MINUS_DST_ALPHA : GCM_ONE_MINUS_CONSTANT_COLOR;
        u16 f0 = (k0 == 0) ? GCM_ZERO : (k0 == 1 || k0 == 5) ? GCM_ONE : (k0 == 4) ? fi : fc;
        u16 f1 = (k1 == 0) ? GCM_ZERO : (k1 == 1 || k1 == 5) ? GCM_ONE : (k1 == 4) ? fi : fc;
        u16 eq = (k0 == 3) ? GCM_FUNC_REVERSE_SUBTRACT : (k1 == 3) ? GCM_FUNC_SUBTRACT : GCM_FUNC_ADD;
        rsxSetBlendEnable(sCtx, GCM_TRUE);
        rsxSetBlendFunc(sCtx, f0, f1, GCM_ONE, GCM_ZERO);
        rsxSetBlendEquation(sCtx, eq, GCM_FUNC_ADD);
    } else {
        rsxSetBlendEnable(sCtx, GCM_FALSE);
    }
    if (p->fx) {
        rsxSetDepthTestEnable(sCtx, GCM_FALSE); rsxSetDepthWriteEnable(sCtx, GCM_FALSE);
    } else {
        u16 zf = (p->ztst == 0) ? GCM_NEVER : (p->ztst == 1) ? GCM_ALWAYS : (p->ztst == 2) ? GCM_GEQUAL : GCM_GREATER;
        rsxSetDepthTestEnable(sCtx, GCM_TRUE);
        rsxSetDepthWriteEnable(sCtx, p->zwrite ? GCM_TRUE : GCM_FALSE);
        rsxSetDepthFunc(sCtx, zf);
    }
}

static void rsx_frame_end(void) {
    uint32_t i; size_t b2d, bvu, bi; int lastVp = -1;
    f32 scale[4] = { sDispW * 0.5f, sDispH * -0.5f, 0.5f, 0.0f };
    f32 offset[4] = { sDispW * 0.5f, sDispH * 0.5f, 0.5f, 0.0f };
    if (!sCtx) return;
    rsx_set_main_rt(sCurrFb);
    rsxSetViewport(sCtx, 0, 0, (u16)sDispW, (u16)sDispH, 0.0f, 1.0f, scale, offset);
    rsxSetScissor(sCtx, 0, 0, (u16)sDispW, (u16)sDispH);
    rsxSetColorMask(sCtx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(sCtx, 0);
    rsxSetShadeModel(sCtx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetCullFaceEnable(sCtx, GCM_FALSE);
    rsxSetZMinMaxControl(sCtx, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    for (i = 0; i < 8; i++) rsxSetViewportClip(sCtx, (u8)i, (u16)sDispW, (u16)sDispH);
    rsxSetClearColor(sCtx, 0xFF000818);
    rsxSetClearDepthStencil(sCtx, 0x00000000);
    rsxClearSurface(sCtx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_Z | GCM_CLEAR_S);

    b2d = (size_t)gsVertCount * sizeof(Vtx);
    if (b2d > 0) {
        if (b2d > sVbo2dCap) { if (sVbo2d) rsxFree(sVbo2d); sVbo2dCap = (uint32_t)(b2d + 1048576); sVbo2d = (uint8_t *)rsxMemalign(128, sVbo2dCap); rsxAddressToOffset(sVbo2d, &sVbo2dOff); }
        memcpy(sVbo2d, gsVerts, b2d);
    }
    bvu = (size_t)gsVuVertCount * 48;
    if (bvu > 0) {
        if (bvu > sVboVuCap) { if (sVboVu) rsxFree(sVboVu); sVboVuCap = (uint32_t)(bvu + 2097152); sVboVu = (uint8_t *)rsxMemalign(128, sVboVuCap); rsxAddressToOffset(sVboVu, &sVboVuOff); }
        memcpy(sVboVu, gsVuVerts, bvu);
    }
    bi = (size_t)gsVuIdxCount * sizeof(uint32_t);
    if (bi > 0) {
        if (bi > sIboVuCap) { if (sIboVu) rsxFree(sIboVu); sIboVuCap = (uint32_t)(bi + 1048576); sIboVu = (uint8_t *)rsxMemalign(128, sIboVuCap); rsxAddressToOffset(sIboVu, &sIboVuOff); }
        memcpy(sIboVu, gsVuIdx, bi);
    }
    rsxInvalidateVertexCache(sCtx);
    rsxInvalidateTextureCache(sCtx, GCM_INVALIDATE_TEXTURE);

    for (i = 0; i < gsDrawCount; i++) {
        const GsDraw *d = &gsDraws[i];
        const RsxPipe *p = &sPipes[d->pipeline < sPipeCount ? d->pipeline : 0];
        int vpIdx = (d->vu >= 1 && d->vu <= 3) ? d->vu : 0;
        if (d->count == 0 || d->native != 0 || p->fx) continue;
        rsx_apply_pipe(p);
        rsxSetBlendColor(sCtx, (u32)((int)(d->blendc * 128.0f) & 0xFF) * 0x01010101u, 0);
        if (d->scissor[2] > 0 && d->scissor[3] > 0) {
            int sx = (int)(d->scissor[0] * (float)sDispW / 640.0f);
            int sy = (int)(d->scissor[1] * (float)sDispH / 448.0f);
            int sw = (int)(d->scissor[2] * (float)sDispW / 640.0f);
            int sh = (int)(d->scissor[3] * (float)sDispH / 448.0f);
            rsxSetScissor(sCtx, (u16)(sx < 0 ? 0 : sx), (u16)(sy < 0 ? 0 : sy), (u16)(sw < 1 ? 1 : sw), (u16)(sh < 1 ? 1 : sh));
        } else {
            rsxSetScissor(sCtx, 0, 0, (u16)sDispW, (u16)sDispH);
        }
        rsx_bind_tex((int)d->tex, d->sampler & 1, (d->sampler >> 1) & 1, (d->sampler >> 2) & 1);
        rsxSetFragmentProgramParameter(sCtx, sFpProg, cFpMode, (float *)d->mode, sFpOff, GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(sCtx, sFpProg, cFpMisc, (float *)d->misc, sFpOff, GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(sCtx, sFpProg, cFpRect, (float *)d->rect, sFpOff, GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(sCtx, sFpProg, sFpOff, GCM_LOCATION_RSX);
        if (lastVp != vpIdx) { rsxLoadVertexProgram(sCtx, sVpProg[vpIdx], sVpUcode[vpIdx]); lastVp = vpIdx; }
        if (vpIdx == 0) {
            u8 prim = (p->topo == 0) ? GCM_TYPE_POINTS : (p->topo == 1) ? GCM_TYPE_LINES : GCM_TYPE_TRIANGLES;
            if (!sVbo2d) continue;
            rsxBindVertexArrayAttrib(sCtx, GCM_VERTEX_ATTRIB_POS, 0, sVbo2dOff + offsetof(Vtx, x), sizeof(Vtx), 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(sCtx, GCM_VERTEX_ATTRIB_COLOR0, 0, sVbo2dOff + offsetof(Vtx, r), sizeof(Vtx), 4, GCM_VERTEX_DATA_TYPE_U8, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(sCtx, GCM_VERTEX_ATTRIB_TEX0, 0, sVbo2dOff + offsetof(Vtx, s), sizeof(Vtx), 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxDrawVertexArray(sCtx, prim, d->first, d->count);
        } else {
            const Vu0Uniform *u; uint32_t vbase = d->first * 0;
            if (!sVboVu || !sIboVu || (uint32_t)d->uniform >= gsVuUniCount) continue;
            u = &gsVuUni[d->uniform];
            if (vpIdx == 1) {
                rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0BoneA, (float *)u->boneA); rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0BoneB, (float *)u->boneB);
                rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0PivotA, (float *)u->pivotA); rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0PivotB, (float *)u->pivotB);
                rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0Screen, (float *)u->screen); rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0Light, (float *)u->light);
                rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0Color0, (float *)u->color0); rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0Color1, (float *)u->color1);
                rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0Misc, (float *)u->misc); rsxSetVertexProgramParameter(sCtx, sVpProg[1], cVu0Light2, (float *)u->light2);
            } else if (vpIdx == 2) {
                rsxSetVertexProgramParameter(sCtx, sVpProg[2], cVu4Screen, (float *)u->screen); rsxSetVertexProgramParameter(sCtx, sVpProg[2], cVu4Misc, (float *)u->misc);
            } else {
                rsxSetVertexProgramParameter(sCtx, sVpProg[3], cVu6Shadow, (float *)u->boneA); rsxSetVertexProgramParameter(sCtx, sVpProg[3], cVu6Scale, (float *)u->pivotA);
                rsxSetVertexProgramParameter(sCtx, sVpProg[3], cVu6TexScale, (float *)u->pivotB); rsxSetVertexProgramParameter(sCtx, sVpProg[3], cVu6Screen, (float *)u->screen);
                rsxSetVertexProgramParameter(sCtx, sVpProg[3], cVu6Misc, (float *)u->misc);
            }
            rsxBindVertexArrayAttrib(sCtx, GCM_VERTEX_ATTRIB_POS, 0, sVboVuOff + vbase + 0, 48, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(sCtx, GCM_VERTEX_ATTRIB_NORMAL, 0, sVboVuOff + vbase + 16, 48, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(sCtx, GCM_VERTEX_ATTRIB_TEX0, 0, sVboVuOff + vbase + 32, 48, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxDrawIndexArray(sCtx, GCM_TYPE_TRIANGLES, sIboVuOff + d->first * sizeof(uint32_t), d->count, GCM_INDEX_TYPE_32B, GCM_LOCATION_RSX);
        }
    }
    if (!sFirstFb) { while (gcmGetFlipStatus() != 0) usleep(200); }
    gcmResetFlipStatus();
    gcmSetFlip(sCtx, (u8)sCurrFb);
    rsxFlushBuffer(sCtx);
    gcmSetWaitFlip(sCtx);
    sCurrFb ^= 1; sFirstFb = 0;
}

void rsx_log(const char *m) {
    FILE *f = fopen("/dev_hdd0/game/BT3PS3000/USRDIR/bt3ps3.log", "a");
    if (f) { fprintf(f, "  [RSX] %s\n", m); fclose(f); }
    f = fopen("/dev_usb000/bt3ps3.log", "a");
    if (f) { fprintf(f, "  [RSX] %s\n", m); fclose(f); }
}

int rsx_init(void) {
    videoResolution res; videoConfiguration vcfg; videoState vstate;
    uint32_t fpSize = 0, vpSize = 0; uint8_t whitePx[16]; int i;
    u32 hostMemId = 0;

    rsx_log("rsx_init: alocando 4MB via sysMemoryAllocate");
    if (sysMemoryAllocate(HOST_BUF_SIZE, SYS_MEMORY_PAGE_SIZE_1M, &hostMemId) != 0) {
        rsx_log("rsx_init: sysMemoryAllocate falhou, tentando memalign");
        sHostAddr = memalign(1048576, HOST_BUF_SIZE);
    } else {
        sHostAddr = (void *)(uintptr_t)hostMemId;
    }
    if (!sHostAddr) { rsx_log("rsx_init: FALHA sHostAddr NULL"); return 0; }

    rsx_log("rsx_init: chamando rsxInit");
    rsxInit(&sCtx, 0x100000, HOST_BUF_SIZE, sHostAddr);
    if (!sCtx) { rsx_log("rsx_init: FALHA rsxInit NULL"); return 0; }
    rsx_log("rsx_init: rsxInit OK");

    if (videoGetState(0, 0, &vstate) == 0 && videoGetResolution(vstate.displayMode.resolution, &res) == 0) {
        memset(&vcfg, 0, sizeof(vcfg));
        vcfg.resolution = vstate.displayMode.resolution;
        vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
        vcfg.aspect = vstate.displayMode.aspect;
        vcfg.pitch = (u32)res.width * 4;
        rsx_wait_idle();
        videoConfigure(0, &vcfg, NULL, 0);
        sDispW = res.width; sDispH = res.height;
    }
    rsx_wait_idle();
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    sColorPitch = sDispW * 4; sDepthPitch = sDispW * 4;
    for (i = 0; i < 2; i++) {
        sColorBuf[i] = (uint32_t *)rsxMemalign(64, sDispH * sColorPitch);
        if (!sColorBuf[i]) { rsx_log("rsx_init: FALHA sColorBuf"); return 0; }
        rsxAddressToOffset(sColorBuf[i], &sColorOff[i]);
        gcmSetDisplayBuffer((u8)i, sColorOff[i], sColorPitch, sDispW, sDispH);
    }
    sDepthBuf = (uint32_t *)rsxMemalign(64, sDispH * sDepthPitch);
    if (!sDepthBuf) { rsx_log("rsx_init: FALHA sDepthBuf"); return 0; }
    rsxAddressToOffset(sDepthBuf, &sDepthOff);

    sVpProg[0] = (rsxVertexProgram *)gs_vp_bin; sVpProg[1] = (rsxVertexProgram *)vu0_vp_bin;
    sVpProg[2] = (rsxVertexProgram *)vu4_vp_bin; sVpProg[3] = (rsxVertexProgram *)vu6_vp_bin;
    for (i = 0; i < 4; i++) rsxVertexProgramGetUCode(sVpProg[i], &sVpUcode[i], &vpSize);

    cVu0BoneA = rsxVertexProgramGetConst(sVpProg[1], "boneA"); cVu0BoneB = rsxVertexProgramGetConst(sVpProg[1], "boneB");
    cVu0PivotA = rsxVertexProgramGetConst(sVpProg[1], "pivotA"); cVu0PivotB = rsxVertexProgramGetConst(sVpProg[1], "pivotB");
    cVu0Screen = rsxVertexProgramGetConst(sVpProg[1], "screen"); cVu0Light = rsxVertexProgramGetConst(sVpProg[1], "light");
    cVu0Color0 = rsxVertexProgramGetConst(sVpProg[1], "color0"); cVu0Color1 = rsxVertexProgramGetConst(sVpProg[1], "color1");
    cVu0Misc = rsxVertexProgramGetConst(sVpProg[1], "misc"); cVu0Light2 = rsxVertexProgramGetConst(sVpProg[1], "light2");
    cVu4Screen = rsxVertexProgramGetConst(sVpProg[2], "screen"); cVu4Misc = rsxVertexProgramGetConst(sVpProg[2], "misc");
    cVu6Shadow = rsxVertexProgramGetConst(sVpProg[3], "shadowCam"); cVu6Scale = rsxVertexProgramGetConst(sVpProg[3], "scale");
    cVu6TexScale = rsxVertexProgramGetConst(sVpProg[3], "texScale"); cVu6Screen = rsxVertexProgramGetConst(sVpProg[3], "screen");
    cVu6Misc = rsxVertexProgramGetConst(sVpProg[3], "misc");

    sFpProg = (rsxFragmentProgram *)gs_fp_bin;
    { void *uc = NULL; rsxFragmentProgramGetUCode(sFpProg, &uc, &fpSize); sFpBuf = (uint8_t *)rsxMemalign(64, fpSize); memcpy(sFpBuf, uc, fpSize); rsxAddressToOffset(sFpBuf, &sFpOff); }
    sFpTexUnit = 0;
    cFpMode = rsxFragmentProgramGetConst(sFpProg, "mode"); cFpMisc = rsxFragmentProgramGetConst(sFpProg, "misc"); cFpRect = rsxFragmentProgramGetConst(sFpProg, "rect");

    sWhiteTexId = rsx_tex_create(2, 2, 0);
    memset(whitePx, 0xFF, sizeof(whitePx));
    rsx_tex_upload(sWhiteTexId, 0, 0, 2, 2, whitePx);
    rsx_set_main_rt(sCurrFb);
    rsxSetColorMask(sCtx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(sCtx, 0);
    {
        f32 sc[4] = { sDispW * 0.5f, sDispH * -0.5f, 0.5f, 0.0f };
        f32 of[4] = { sDispW * 0.5f, sDispH * 0.5f, 0.5f, 0.0f };
        rsxSetViewport(sCtx, 0, 0, (u16)sDispW, (u16)sDispH, 0.0f, 1.0f, sc, of);
    }
    rsx_log("rsx_init: COMPLETO 100%");
    return 1;
}

static void rsx_shutdown(void) { if (sCtx) { gcmSetWaitFlip(sCtx); rsxFinish(sCtx, 1); } }


gcmContextData *Rsx_GetCtx(void) { return sCtx; }
uint32_t *Rsx_GetBackBuffer(void) { return sColorBuf[sCurrFb]; }
uint32_t Rsx_GetPitchPixels(void) { return sColorPitch / 4; }
uint32_t Rsx_GetWidth(void) { return sDispW; }
uint32_t Rsx_GetHeight(void) { return sDispH; }
void Rsx_PresentRaw(void) {
    extern s32 sysUtilCheckCallback(void);
    if (!sCtx) return;
    sysUtilCheckCallback();
    if (!sFirstFb) { while (gcmGetFlipStatus() != 0) usleep(500); }
    gcmResetFlipStatus();
    gcmSetFlip(sCtx, (u8)sCurrFb);
    rsxFlushBuffer(sCtx);
    gcmSetWaitFlip(sCtx);
    sCurrFb ^= 1; sFirstFb = 0;
    rsx_set_main_rt(sCurrFb);
    rsxSetColorMask(sCtx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
}

GsBackend sPs3Backend = {
    rsx_init, rsx_shutdown, rsx_tex_create, rsx_tex_upload, rsx_tex_destroy, rsx_white_tex,
    rsx_pipe_get, rsx_target_ensure, rsx_target_drop, rsx_target_tex, rsx_fb_upload, rsx_native, rsx_frame_end
};

int GsGpu_Init_PS3(void) { return rsx_init(); }

int GsGpu_Init_Legacy(void) { return rsx_init(); }
void GsGpu_Shutdown_Legacy(void) {}
void GsGpu_Present(void) { Rsx_PresentRaw(); }
void GsGpu_Flush(void) {}
void GsGpu_BeginFrame(void) {}
void GsGpu_EndFrame(void) { Rsx_PresentRaw(); }

uint32_t *Rsx_GetFb(int *w, int *h) {
    if (!sCtx) return NULL;
    if (w) *w = (int)sDispW;
    if (h) *h = (int)sDispH;
    return sColorBuf[sCurrFb];
}
