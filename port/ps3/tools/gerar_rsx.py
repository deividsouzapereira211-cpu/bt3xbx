import pathlib

p1 = """#include <stdio.h>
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
#define HOST_BUF_SIZE (32 * 1024 * 1024)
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
"""
pathlib.Path("port/ps3/src/gs_rsx.c").write_text(p1)
print("Passo A OK!")
