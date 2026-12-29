#include <stdint.h>
#include <stddef.h>

void Port_GsMarker(const char *m) { (void)m; }
void TexPack_Init(void) {}
int  TexPack_Count(void) { return 0; }
const char *TexPack_Lookup(uint32_t tbp, uint32_t tbw, uint32_t psm, uint32_t tw, uint32_t th, uint32_t tcc, uint32_t cbp, uint32_t cpsm, uint32_t *maxAlpha) {
    (void)tbp;(void)tbw;(void)psm;(void)tw;(void)th;(void)tcc;(void)cbp;(void)cpsm;(void)maxAlpha;
    return NULL;
}
int  TexPack_Load(const char *path, void *img) { (void)path;(void)img; return 0; }
void TexPack_Free(void *img) { (void)img; }
