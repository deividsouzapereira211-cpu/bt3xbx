#!/usr/bin/env python3
import concurrent.futures, os, pathlib, re, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "port/tools"))
import eeconst, portsrc

BUILD = ROOT / "port/build/ps3_cli"
OBJ = BUILD / "obj"
BUILD.mkdir(parents=True, exist_ok=True)
OBJ.mkdir(parents=True, exist_ok=True)

CC = ["clang", "-m32", "-O1", "-g", "-fno-strict-aliasing", "-ffp-contract=off", "-fno-builtin", "-w", "-Wno-error=return-type", "-DPORT", "-DPORT_PS3", "-DPORT_PS3_CLI", "-Iport/build/ps3_cli", "-DsPs3LowLock=sLowLock"]

def run(cmd):
    return subprocess.run([str(c) for c in cmd], cwd=ROOT, capture_output=True, text=True)

def compile_ee(cmd, src, o, ee=True):
    r = run([a for a in cmd if a != "-c"] + ["-E", src])
    if r.returncode:
        return r
    i = pathlib.Path(str(o)[:-2] + ".i")
    i.write_text(eeconst.transform(r.stdout) if ee else r.stdout)
    c, skip = [], False
    for a in cmd:
        if skip: skip = False
        elif a == "-include": skip = True
        else: c.append(a)
    return run(c + ["-x", "cpp-output", i, "-o", o])

def comp_jogo(f):
    o = OBJ / (str(f.relative_to(ROOT / "src")).replace("/", "_")[:-2] + ".o")
    if o.exists() and o.stat().st_mtime >= f.stat().st_mtime:
        return o, f, subprocess.CompletedProcess([], 0)
    src, _, _ = portsrc.prepare(f)
    cmd = CC + ["-std=gnu89", "-c", "-fcommon", "-include", "port_libm.h", "-Iinclude", "-Iport/include", "-include", "port_compat.h", f"-I{f.parent}"]
    return o, f, compile_ee(cmd, src, o, ee=True)

def main():
    print("1/4 Verificando os 269 arquivos do jogo (src/)...", flush=True)
    with concurrent.futures.ProcessPoolExecutor(os.cpu_count() or 2) as ex:
        res = list(ex.map(comp_jogo, portsrc.sources()))
    falhas = [(f, r) for o, f, r in res if r.returncode]
    if falhas:
        print("FALHA src:", falhas[0][0], falhas[0][1].stderr[:400], flush=True)
        return 1
    objs = [str(o) for o, f, r in res]

    print("2/4 Verificando dados, libm e runtime port/src/...", flush=True)
    for s in sorted((ROOT / "port/build/gen/data").glob("*.s")) if (ROOT / "port/build/gen/data").exists() else sorted((ROOT / "port/data").glob("*.s")):
        o = OBJ / ("data_" + s.stem + ".o")
        if not o.exists():
            r = run(["as", "--32", s, "-o", o])
            if r.returncode: print("ERRO asm:", s, r.stderr[:200], flush=True); return 1
        objs.append(str(o))

    for f in sorted((ROOT / "port/third_party/newlib_libm").glob("*.c")):
        o = OBJ / ("nl_" + f.stem + ".o")
        if not o.exists():
            r = compile_ee(CC + ["-std=gnu89", "-c", "-Iport/include", f"-I{f.parent}", "-include", "newlib_shim.h"], f, o, ee=True)
            if r.returncode: print("ERRO nl:", f, r.stderr[:200], flush=True); return 1
        objs.append(str(o))

    for f in sorted((ROOT / "port/src/gs").glob("*.c")):
        if f.stem in {"gs_core", "gs_sony", "gs_vu1", "namefont", "state", "snd_adx", "snd_se"}:
            o = OBJ / ("gs_" + f.stem + ".o")
            if not o.exists():
                r = compile_ee(CC + ["-std=gnu99", "-c", "-Iport/x360/headless", f"-I{ROOT / 'port/build/gen/gs'}"], f, o, ee=False)
                if r.returncode: print("ERRO gs:", f, r.stderr[:200], flush=True); return 1
            objs.append(str(o))

    for f in [ROOT / "src/port/vu0_a.c", ROOT / "src/port/vu0_b.c"] + sorted((ROOT / "port/src").glob("*.c")):
        if f.name in ("plat_mpeg2.c",): continue
        o = OBJ / ("pc_" + f.stem + ".o")
        nomes = ["-include", "vu0_names.h", "-DREF_VU0_EXTERN_ARITH"] if f.parent.name == "port" and f.parent.parent.name == "src" else []
        ponte = f.name in ("plat_libm.c", "plat_fastvec.c")
        inc_extra = [] if ponte else ["-include", "math.h", "-include", "stdlib.h", "-include", "port_libm.h"]
        if not o.exists():
            r = compile_ee(CC + ["-std=gnu99", "-c", "-Iinclude", "-Iport/include", "-Iport/src", "-Iport/x360/headless"] + inc_extra + nomes, f, o, ee=not ponte and not nomes)
            if r.returncode: print("ERRO pc:", f, r.stderr[:200], flush=True); return 1
        objs.append(str(o))

    print("3/4 Compilando camada PS3 (ps2_bios_ps3.c + runner CLI com arena 32-bit)...", flush=True)
    cli_c = BUILD / "cli_runner.c"
    cli_c.write_text('''
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/mman.h>

static uint8_t *sArena = NULL;
static size_t sArenaOff = 0;
static const size_t ARENA_SIZE = 64 * 1024 * 1024;

static void arena_init(void) {
    if (sArena) return;
    /* Mapeia 64 MB na faixa baixa (0x01000000) com prot READ|WRITE|EXEC para overlays e heap! */
    sArena = (uint8_t *)mmap((void *)0x01000000, ARENA_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    if (sArena == MAP_FAILED) {
        sArena = (uint8_t *)mmap(NULL, ARENA_SIZE, PROT_READ | PROT_WRITE,
                                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    }
}

void *__wrap_malloc(size_t size) {
    arena_init();
    size = (size + 63) & ~63u;
    if (sArena && sArenaOff + size <= ARENA_SIZE) {
        void *p = sArena + sArenaOff;
        sArenaOff += size;
        memset(p, 0, size);
        return p;
    }
    return NULL;
}
void *__wrap_calloc(size_t n, size_t s) { return __wrap_malloc(n * s); }
void __wrap_free(void *p) { (void)p; }

uint32_t Port_Ps3GetHeapBase(void) { arena_init(); return (uint32_t)(uintptr_t)sArena; }
uint32_t Port_Ps3GetLowBase(void)  { arena_init(); return (uint32_t)(uintptr_t)sArena; }
int Port_InitMemory(void) { arena_init(); return 1; }

void rsx_log(const char *msg) { printf("[PS3-CLI] %s\\n", msg); fflush(stdout); }

typedef struct { char nome[64]; uint32_t lba; uint32_t size; } IsoEnt;
static IsoEnt sIsoEnts[32];
static int sIsoCount = 0;
static FILE *sIsoFp = NULL;

static void iso_scan_dir(uint32_t lba, uint32_t bytes, const char *prefix) {
    if (!sIsoFp || bytes == 0 || bytes > 65536) return;
    uint8_t *buf = (uint8_t *)__wrap_malloc(bytes);
    if (!buf) return;
    fseeko(sIsoFp, (off_t)lba * 2048LL, SEEK_SET);
    if (fread(buf, 1, bytes, sIsoFp) != bytes) return;
    uint32_t off = 0;
    while (off < bytes) {
        uint8_t rlen = buf[off];
        if (rlen == 0) { off = (off + 2048) & ~2047u; continue; }
        if (off + rlen > bytes) break;
        uint32_t elba = buf[off+2] | (buf[off+3]<<8) | (buf[off+4]<<16) | (buf[off+5]<<24);
        uint32_t esize = buf[off+10] | (buf[off+11]<<8) | (buf[off+12]<<16) | (buf[off+13]<<24);
        uint8_t flags = buf[off+25];
        uint8_t nlen = buf[off+32];
        if (nlen > 0 && !(nlen == 1 && (buf[off+33] == 0 || buf[off+33] == 1))) {
            char name[64] = {0};
            size_t copy = nlen < 63 ? nlen : 63;
            memcpy(name, &buf[off+33], copy);
            char *semi = strchr(name, ';');
            if (semi) *semi = '\\0';
            char full[64];
            if (prefix[0]) snprintf(full, sizeof(full), "%s/%s", prefix, name);
            else snprintf(full, sizeof(full), "%s", name);
            if (flags & 2) {
                iso_scan_dir(elba, esize, full);
            } else if (sIsoCount < 32) {
                snprintf(sIsoEnts[sIsoCount].nome, 64, "%s", full);
                sIsoEnts[sIsoCount].lba = elba;
                sIsoEnts[sIsoCount].size = esize;
                sIsoCount++;
            }
        }
        off += rlen;
    }
}

static void iso_init_cli(void) {
    if (sIsoFp) return;
    sIsoFp = fopen("port/build/bt3-ps3.iso", "rb");
    if (!sIsoFp) return;
    uint8_t pvd[2048];
    fseeko(sIsoFp, 16LL * 2048LL, SEEK_SET);
    if (fread(pvd, 1, 2048, sIsoFp) == 2048) {
        uint32_t rlba = pvd[158] | (pvd[159]<<8) | (pvd[160]<<16) | (pvd[161]<<24);
        uint32_t rsize = pvd[166] | (pvd[167]<<8) | (pvd[168]<<16) | (pvd[169]<<24);
        iso_scan_dir(rlba, rsize, "");
    }
}

static const IsoEnt *iso_find(const char *rel) {
    iso_init_cli();
    int i;
    for (i = 0; i < sIsoCount; i++) {
        if (strcasecmp(sIsoEnts[i].nome, rel) == 0) return &sIsoEnts[i];
    }
    return NULL;
}

long IsoPs3_Size(const char *rel) {
    const IsoEnt *e = iso_find(rel);
    return e ? (long)e->size : -1L;
}

size_t IsoPs3_ReadAt(const char *rel, long offset, void *buf, size_t bytes, int *handled) {
    const IsoEnt *e = iso_find(rel);
    if (!e || !sIsoFp || offset < 0 || (uint32_t)offset >= e->size) {
        if (handled) *handled = 0;
        return 0;
    }
    if ((uint32_t)offset + bytes > e->size) bytes = e->size - (uint32_t)offset;
    if (handled) *handled = 1;
    fseeko(sIsoFp, (off_t)e->lba * 2048LL + (off_t)offset, SEEK_SET);
    return fread(buf, 1, bytes, sIsoFp);
}

void Ps3_IniciarWatchdog(void) {}
void sysProcessExit(int code) { printf("[PS3-CLI] sysProcessExit(%d)\\n", code); _exit(code); }
void __real_exit(int code) { _exit(code); }
int GsGpu_Init(void) { rsx_log("GsGpu_Init (CLI) -> OK"); return 1; }
void GsGpu_Present(void) {}
void GsGpu_Shutdown(void) {}
''')

    bios_src = (ROOT / "port/ps3/src/ps2_bios_ps3.c").read_text()
    bios_src = bios_src.split("#include <sys/thread.h>")[0] + '''
int32_t __wrap_func_00296B48(int32_t priority) { (void)priority; rsx_log("PS2 BIOS: func_00296B48 -> OK"); return 0; }
void __wrap_Snd_RpcInit(void) { rsx_log("PS2 BIOS: Snd_RpcInit -> OK"); }
'''
    bios_cli = BUILD / "ps2_bios_cli.c"
    bios_cli.write_text(bios_src)

    for name, src in [("bios_cli", bios_cli), ("cli_runner", cli_c)]:
        o = OBJ / f"{name}.o"
        r = run(CC + ["-std=gnu99", "-c", str(src), "-o", str(o)])
        if r.returncode: print("ERRO cli:", name, r.stderr[:400], flush=True); return 1
        objs.append(str(o))

    print("4/4 Linkando executavel de teste CLI...", flush=True)
    exe = BUILD / "test_motor_cli"
    rsp = BUILD / "objs.rsp"
    rsp.write_text("\n".join(objs))
    wraps = [
        "-Wl,--defsym=D_3BE71C=0x3BE71C", "-Wl,--allow-multiple-definition",
        "-Wl,--wrap=malloc", "-Wl,--wrap=calloc", "-Wl,--wrap=free",
        "-Wl,--wrap=exit", "-Wl,--wrap=Gfx_SetDisplayRegs",
        "-Wl,--wrap=Dma_SendGif", "-Wl,--wrap=Dma_SendGifChain", "-Wl,--wrap=Dma_SendVif1",
        "-Wl,--wrap=sceGsSyncPath", "-Wl,--wrap=sceGsSyncV", "-Wl,--wrap=sceGsResetPath",
        "-Wl,--wrap=IopHeap_Alloc", "-Wl,--wrap=IopHeap_Free",
        "-Wl,--wrap=sceSifCallRpc", "-Wl,--wrap=sceSifSetDma",
        "-Wl,--wrap=func_00296B48", "-Wl,--wrap=Snd_RpcInit", "-Wl,--wrap=Progress_Main"
    ]
    def link(extra):
        return run(["clang", "-m32", "-no-pie", "-w", "-Wl,-Ttext-segment=0x20000000", f"@{rsp}"] + extra + wraps + ["-lm", "-lpthread", "-o", str(exe)])

    r = link([])
    need = sorted(set(re.findall(r"undefined reference to [`'](\w+)[`']", r.stderr)))
    stubs_c = BUILD / "stubs_cli.c"
    stubs_o = OBJ / "stubs_cli.o"
    stubs_c.write_text(
        '#include <stdio.h>\nstatic void st(const char *n){printf("[STUB-CLI] %s\\n",n);fflush(stdout);}\n' +
        "\n".join(f'int {s}(void){{st("{s}");return 0;}}' for s in need) + "\n"
    )
    run(["clang", "-m32", "-c", str(stubs_c), "-o", str(stubs_o)])
    r = link([str(stubs_o)])
    if r.returncode:
        print("ERRO link CLI:", r.stderr[:800], flush=True)
        return 1
    print(f"EXECUTAVEL CLI PRONTO ({len(need)} stubs): {exe}", flush=True)
    return 0

if __name__ == "__main__":
    sys.exit(main())
