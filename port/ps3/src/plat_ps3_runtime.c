#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#ifdef PORT_PS3_CLI_TEST
#include <sys/mman.h>
#else
#include <malloc.h>
#include <sys/memory.h>
#endif

extern long IsoPs3_Size(const char *rel);
extern size_t IsoPs3_ReadAt(const char *rel, long offset, void *buf, size_t bytes, int *handled);
extern void Port_GsVif1Chain(uint32_t tadr, int tte);
extern void Port_GsGifChannel(uint32_t addr, uint32_t qwc, int chain);

#define HEAP_BASE  0x003BE000u
#define HEAP_FIRST 0x003BE730u

static uint32_t sHeapNext = 0, sHeapEnd = 0;
static uint8_t *sLowArena = NULL;
static size_t sLowOff = 0;
static const size_t LOW_CAP = 8 * 1024 * 1024;

static int alloc_under_4gb(size_t sz, uint8_t **out_ptr, size_t *out_sz) {
#ifdef PORT_PS3_CLI_TEST
    void *m = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (m != MAP_FAILED && (uint64_t)(uintptr_t)m + sz <= 0xFFFFFFFFull) { *out_ptr = (uint8_t *)m; *out_sz = sz; return 1; }
    return 0;
#else
    sys_addr_t addr = 0;
    if (sysMemoryAllocate(sz, SYS_MEMORY_PAGE_SIZE_64K, &addr) == 0 && (uint64_t)addr > 0 && (uint64_t)addr + sz <= 0xFFFFFFFFull) {
        *out_ptr = (uint8_t *)(uintptr_t)addr; *out_sz = sz; return 1;
    }
    void *m = memalign(64, sz);
    if (m && (uint64_t)(uintptr_t)m + sz <= 0xFFFFFFFFull) { *out_ptr = (uint8_t *)m; *out_sz = sz; return 1; }
    return 0;
#endif
}

void Port_InitMemory(void) {
    size_t cands[] = { 0x01C50000u, 0x01800000u, 0x01400000u, 0x01000000u };
    uint8_t *p = NULL; size_t sz = 0; int i;
    if (sHeapNext != 0) return;
    for (i = 0; i < 4; i++) if (alloc_under_4gb(cands[i], &p, &sz)) break;
    if (!p) { fprintf(stderr, "bt3: falha ao alocar heap < 4GB\n"); exit(2); }
    memset(p, 0, sz);
    sHeapNext = (uint32_t)(uintptr_t)p + (HEAP_FIRST - HEAP_BASE);
    sHeapEnd  = (uint32_t)(uintptr_t)p + (uint32_t)sz;
}

void *Port_Malloc(size_t size) {
    uint32_t r;
    if (sHeapNext == 0) Port_InitMemory();
    size = (size + 15u) & ~15u;
    if (size > sHeapEnd - sHeapNext) return NULL;
    r = sHeapNext; sHeapNext += (uint32_t)size;
    return (void *)(uintptr_t)r;
}
void *Port_Calloc(size_t n, size_t s) { size_t tot = n * s; void *p = Port_Malloc(tot); if (p) memset(p, 0, tot); return p; }
void *Port_Realloc(void *ptr, size_t size) { void *n = Port_Malloc(size); if (n && ptr) memcpy(n, ptr, size); return n; }
void Port_Free(void *ptr) { (void)ptr; }

void *Port_LowAlloc(size_t size) {
    size_t got = 0;
    if (!sLowArena && alloc_under_4gb(LOW_CAP, &sLowArena, &got)) memset(sLowArena, 0, LOW_CAP);
    size = (size + 63u) & ~63u;
    if (sLowArena && sLowOff + size <= LOW_CAP) { void *p = sLowArena + sLowOff; sLowOff += size; return p; }
    return NULL;
}
uint32_t Port_Ps3GetHeapBase(void) { return sHeapNext ? (sHeapNext - (HEAP_FIRST - HEAP_BASE)) : 0; }
uint32_t Port_Ps3GetLowBase(void)  { Port_LowAlloc(64); return (uint32_t)(uintptr_t)sLowArena; }

static uint32_t sDmaRegs[0x4000 / 4];
static inline volatile uint32_t *dma_reg(uint32_t a) {
    if (a >= 0x10008000u && a < 0x1000C000u) return (volatile uint32_t *)&sDmaRegs[(a - 0x10008000u) >> 2];
    static uint32_t dummy = 0; return (volatile uint32_t *)&dummy;
}
volatile uint32_t *Port_DmaChcr(int channel) {
    volatile uint32_t *chcr = dma_reg(0x10008000u + 0x1000u * (uint32_t)channel - (channel == 4 ? 0xC00u : 0u));
    if (*chcr & 0x100u) {
        if (channel == 1 && ((*dma_reg(0x10009000u) >> 2) & 3) == 1) Port_GsVif1Chain(*dma_reg(0x10009030u), (int)((*dma_reg(0x10009000u) >> 6) & 1));
        else if (channel == 2) { int chain = ((*dma_reg(0x1000A000u) >> 2) & 3) == 1; Port_GsGifChannel(chain ? *dma_reg(0x1000A030u) : *dma_reg(0x1000A010u), *dma_reg(0x1000A020u), chain); }
        *chcr &= ~0x100u;
    }
    return chcr;
}

long Port_FileSize(const char *rel) {
    long s = IsoPs3_Size(rel); if (s >= 0) return s;
    char path[512]; const char *base = getenv("BT3_DATA");
    snprintf(path, sizeof(path), "%s/%s", base ? base : "/dev_hdd0/game/BT3PS3000/USRDIR/data", rel);
    FILE *f = fopen(path, "rb"); if (!f) return -1L;
    fseek(f, 0, SEEK_END); s = ftell(f); fclose(f); return s;
}
size_t Port_FileReadAt(const char *rel, long offset, void *buf, size_t bytes) {
    int handled = 0; size_t r = IsoPs3_ReadAt(rel, offset, buf, bytes, &handled); if (handled) return r;
    char path[512]; const char *base = getenv("BT3_DATA");
    snprintf(path, sizeof(path), "%s/%s", base ? base : "/dev_hdd0/game/BT3PS3000/USRDIR/data", rel);
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    fseek(f, offset, SEEK_SET); r = fread(buf, 1, bytes, f); fclose(f); return r;
}

int posix_memalign(void **memptr, size_t alignment, size_t size) {
    if (!memptr) return 22;
    void *p = memalign(alignment < 16 ? 16 : alignment, size ? size : 16);
    if (!p) return 12;
    *memptr = p;
    return 0;
}
void *Port_GameBigAlloc(size_t size) { return Port_LowAlloc(size); }
void Port_GameBigFree(void *ptr) { (void)ptr; }
void Port_LowFree(void *ptr) { (void)ptr; }
void GsGpu_Shutdown(void) {}

/* Blindagem global de ponteiros < 4 GB (arena 32-bit safe no Cell PPU 64-bit) */
static uint8_t *sWrapArena = NULL;
static size_t   sWrapOff   = 0;
static const size_t WRAP_CAP = 32 * 1024 * 1024;

void *__wrap_memalign(size_t alignment, size_t size) {
    size_t got = 0;
    if (!sWrapArena && alloc_under_4gb(WRAP_CAP, &sWrapArena, &got)) memset(sWrapArena, 0, WRAP_CAP);
    if (alignment < 16) alignment = 16;
    if (size == 0) size = 16;
    size_t cur = (size_t)(uintptr_t)sWrapArena + sWrapOff;
    size_t aligned = (cur + (alignment - 1u)) & ~(alignment - 1u);
    size_t new_off = (aligned - (size_t)(uintptr_t)sWrapArena) + size;
    if (sWrapArena && new_off <= WRAP_CAP) {
        sWrapOff = (new_off + 15u) & ~15u;
        return (void *)(uintptr_t)aligned;
    }
    return NULL;
}

void *__wrap_malloc(size_t size) { return __wrap_memalign(16, size); }
void *__wrap_calloc(size_t n, size_t s) { size_t t = n * s; void *p = __wrap_memalign(16, t); if (p) memset(p, 0, t); return p; }
void *__wrap_realloc(void *ptr, size_t size) { void *n = __wrap_memalign(16, size); if (n && ptr) memcpy(n, ptr, size); return n; }
void  __wrap_free(void *ptr) { (void)ptr; }
