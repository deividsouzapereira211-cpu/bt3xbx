import pathlib
#!/usr/bin/env python3
import concurrent.futures, os, pathlib, re, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "port/tools"))
import portsrc, eeconst

PS3DEV = pathlib.Path(os.environ.get("PS3DEV", ROOT / "ps3sdk/ps3dev"))
PSL1GHT = pathlib.Path(os.environ.get("PSL1GHT", ROOT / "ps3sdk/PSL1GHT/build"))
PPU_GCC = str(PS3DEV / "ppu/bin/ppu-gcc")
PPU_AS = str(PS3DEV / "ppu/bin/ppu-as")
FSELF = str(ROOT / "ps3sdk/PSL1GHT/tools/fself/fself")

BUILD = ROOT / "port/build/ps3_full"
OBJ = BUILD / "obj"
DATA_OBJ = BUILD / "data"
GEN = BUILD / "gen"
for d in (OBJ, DATA_OBJ, GEN):
    d.mkdir(parents=True, exist_ok=True)

MACHDEP = ["-mcpu=cell", "-mhard-float", "-mminimal-toc"]
INC_PS3 = [f"-I{PSL1GHT}/ppu/include", f"-I{PS3DEV}/ppu/include"]
COMMON_FLAGS = MACHDEP + ["-O2", "-g", "-fsigned-char", "-fno-strict-aliasing", "-ffp-contract=off",
                          "-fcommon", "-w", "-DPORT_BIG_ENDIAN", "-DPORT_PS3", "-DCLOCK_MONOTONIC=1", "-DCLOCK_THREAD_CPUTIME_ID=1"]

GAME_CC = [PPU_GCC, "-std=gnu89", "-c"] + COMMON_FLAGS + [
    "-fno-builtin", "-include", "port_libm.h", "-Iinclude", "-Iport/include", "-include", "port_compat.h"
] + INC_PS3

def run_cmd(cmd):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)

def compile_game_file(f):
    o = OBJ / ("game_" + str(f.relative_to(ROOT / "src")).replace("/", "_")[:-2] + ".o")
    if o.exists(): return o, f, ""
    src, _, _ = portsrc.prepare(f)
    cmd_base = GAME_CC + [f"-I{f.parent}"]
    pre = [a for a in cmd_base if a != "-c"] + ["-E", str(src)]
    r = run_cmd(pre)
    if r.returncode != 0:
        return None, f, r.stderr
    i_file = GEN / (o.stem + ".i")
    i_file.write_text(eeconst.transform(r.stdout))
    r2 = run_cmd(cmd_base + ["-fpreprocessed", str(i_file), "-o", str(o)])
    if r2.returncode != 0:
        return None, f, r2.stderr
    return o, f, ""

def main():
    print("1/5 Compilando fontes do jogo (src/)...")
    fs = portsrc.sources()
    with concurrent.futures.ProcessPoolExecutor(os.cpu_count() or 4) as ex:
        res = list(ex.map(compile_game_file, fs))
    bad = [(f, e) for o, f, e in res if o is None]
    if bad:
        print(f"ERRO: {len(bad)} arquivos falharam. Primeiro: {bad[0][0]}")
        print(bad[0][1][:800])
        return 1
    objs = [str(o) for o, _, _ in res if o]
    print(f"    OK: {len(objs)} arquivos do jogo compilados.")

    print("2/5 Montando tabelas de dados (port/data/*.s)...")
    for s in sorted((ROOT / "port/data").glob("*.s")):
        o = DATA_OBJ / (s.name[:-2] + ".o")
        r = run_cmd([PPU_AS, "-mcell", "-many", str(s), "-o", str(o)])
        if r.returncode != 0:
            print(f"ERRO ao montar {s.name}: {r.stderr[:400]}")
            return 1
        objs.append(str(o))
    print(f"    OK: {len(list(DATA_OBJ.glob('*.o')))} tabelas montadas.")

    print("3/5 Compilando newlib_libm e runtime port/src/...")
    for f in sorted((ROOT / "port/third_party/newlib_libm").glob("*.c")):
        o = OBJ / ("nl_" + f.stem + ".o")
        cmd = [PPU_GCC, "-std=gnu89", "-c"] + COMMON_FLAGS + [
            "-fno-builtin", "-Iport/include", f"-I{f.parent}", "-include", "newlib_shim.h"
        ] + INC_PS3
        pre = [a for a in cmd if a != "-c"] + ["-E", str(f)]
        r = run_cmd(pre)
        if r.returncode != 0:
            print(f"ERRO {f.name}: {r.stderr[:400]}")
            return 1
        i_file = GEN / (o.stem + ".i")
        i_file.write_text(eeconst.transform(r.stdout))
        r2 = run_cmd(cmd + ["-fpreprocessed", str(i_file), "-o", str(o)])
        if r2.returncode != 0:
            print(f"ERRO {f.name}: {r2.stderr[:400]}")
            return 1
        objs.append(str(o))

    port_c_files = [
        ROOT / "src/port/vu0_a.c", ROOT / "src/port/vu0_b.c",
        ROOT / "port/src/mathf_pc.c", ROOT / "port/src/plat_extras.c",
        ROOT / "port/src/plat_fastvec.c", # ROOT / "port/src/plat_fcache.c",
        ROOT / "port/src/plat_file.c", # ROOT / "port/src/plat_gs.c",
        ROOT / "port/src/plat_libm.c", ROOT / "port/src/plat_mc.c",
        # ROOT / "port/src/plat_mem.c", ROOT / "port/src/plat_movie.c",
        ROOT / "port/src/plat_mpeg2.c", ROOT / "port/src/plat_settings.c",
        ROOT / "port/src/plat_sndstate.c", ROOT / "port/src/plat_songs.c",
        ROOT / "port/src/plat_stages.c", ROOT / "port/src/plat_stub.c",
        ROOT / "port/src/plat_sys.c", ROOT / "port/src/softfloat_ps2.c",
        ROOT / "port/src/gs/gs_core.c", ROOT / "port/src/gs/gs_vu1.c",
        ROOT / "port/src/plat_movie.c", ROOT / "port/src/gs/gs_sony.c", ROOT / "port/src/gs/gs_draw.c",
        ROOT / "port/src/gs/snd_adx.c", ROOT / "port/src/gs/snd_se.c",
        ROOT / "port/x360/src/som/som_nucleo.c",
    ]
    for f in port_c_files:
        if not f.exists():
            continue
        o = OBJ / ("port_" + f.stem + ".o")
        is_vu = f.parent.name == "port" and f.parent.parent.name == "src"
        extra = ["-include", "vu0_names.h", "-DREF_VU0_EXTERN_ARITH"] if is_vu else []
        if f.name in ("snd_adx.c", "snd_se.c", "som_nucleo.c"):
            extra += ["-include", "som_nucleo.h"]
        if f.name not in ("plat_libm.c", "plat_fastvec.c", "gs_core.c", "gs_draw.c", "gs_vu1.c", "gs_sony.c") and not is_vu:
            extra += ["-DSF_FAST_CALLS", "-include", "math.h", "-include", "stdlib.h", "-include", "port_libm.h"]
        cmd = [PPU_GCC, "-std=gnu99", "-c"] + COMMON_FLAGS + [
            "-Iinclude", "-Iport/include", "-Iport/ps3/include", "-Iport/build/ps3_shaders", "-Iport/x360/conv", "-Iport/x360/src/som", "-Iport/src", "-Iport/src/gs"
        ] + extra + INC_PS3 + [str(f), "-o", str(o)]
        r = run_cmd(cmd)
        if r.returncode != 0:
            print(f"ERRO em {f.name}:")
            print(r.stderr[:800])
            return 1
        objs.append(str(o))

    for f in sorted((ROOT / "port/x360/conv").glob("*.c")):
        if f.name == "conv_tool.c": continue
        o = OBJ / ("conv_" + f.stem + ".o")
        if not o.exists():
            cmd = [PPU_GCC, "-std=gnu89", "-c"] + COMMON_FLAGS + ["-Iport/x360/conv", "-Iport/x360/src/som", "-Iport/include"] + INC_PS3 + [str(f), "-o", str(o)]
            r = run_cmd(cmd)
            if r.returncode != 0:
                print(f"ERRO conv {f.name}: {r.stderr[:600]}")
                return 1
        objs.append(str(o))

    print("4/5 Compilando camada PS3 (port/ps3/src/*.c)...")
    for f in sorted((ROOT / "port/ps3/src").rglob("*.c")):
        o = OBJ / ("ps3_" + f.stem + ".o")
        cmd = [PPU_GCC, "-std=gnu99", "-c"] + COMMON_FLAGS + [
            "-Iinclude", "-Iport/include", "-Iport/ps3/include", "-Iport/build/ps3_shaders", "-Iport/x360/conv", "-Iport/x360/src/som", "-Iport/src", "-Iport/src/gs", "-Iport/ps3/include", "-Iport/build/ps3_shaders", "-Iport/x360/conv"
        ] + INC_PS3 + [str(f), "-o", str(o)]
        r = run_cmd(cmd)
        if r.returncode != 0:
            print(f"ERRO em {f.name}: {r.stderr[:800]}")
            return 1
        objs.append(str(o))

    print("5/5 Linkando ELF e gerando stubs automaticos...")
    elf = BUILD / "bt3_ps3_full.elf"
    eboot = ROOT / "port/build/ps3/EBOOT.BIN"
    eboot.parent.mkdir(parents=True, exist_ok=True)
    clean_objs = [o for o in objs if not o.endswith("ps3_stubs.o")]
    rsp = BUILD / "objs.rsp"
    rsp.write_text("\n".join(clean_objs))

    def do_link(extra_objs):
        cmd = [PPU_GCC] + MACHDEP + [
            f"-L{PSL1GHT}/ppu/lib", f"-L{PS3DEV}/ppu/lib",
            f"-Wl,-Map,{BUILD}/bt3_ps3.map",
            "-Wl,--wrap=main", "-Wl,--wrap=malloc", "-Wl,--wrap=calloc", "-Wl,--wrap=realloc", "-Wl,--wrap=memalign", "-Wl,--wrap=free", "-Wl,--wrap=exit", "-Wl,--wrap=Gfx_SetDisplayRegs", "-Wl,--wrap=Dma_SendGif", "-Wl,--wrap=IopHeap_Alloc", "-Wl,--wrap=IopHeap_Free", "-Wl,--wrap=sceSifCallRpc", "-Wl,--wrap=sceSifSetDma", "-Wl,--wrap=func_00296B48", "-Wl,--wrap=Snd_RpcInit", "-Wl,--wrap=Dma_SendGifChain", "-Wl,--wrap=Dma_SendVif1", "-Wl,--wrap=sceGsSyncPath", "-Wl,--wrap=sceGsSyncV", "-Wl,--wrap=sceGsResetPath", "-Wl,--defsym=D_3BE71C=0x3BE71C",
            "-Wl,--wrap=Progress_Main", "-Wl,--allow-multiple-definition",
            f"@{rsp}"
        ] + extra_objs + ["-lrsx", "-lgcm_sys", "-laudio", "-lrt", "-llv2", "-lio", "-lsysutil", "-lsysmodule", "-lsysfs", "-lm", "-o", str(elf)]
        return run_cmd(cmd)

    r = do_link([])
    need = sorted(set(re.findall(r"undefined reference to [`\x27](\w+)[`\x27]", r.stderr)))
    stubs_c = GEN / "stubs_ps3.c"
    stubs_o = OBJ / "ps3_stubs.o"
    lines = [
        "#include <stdio.h>",
        'static void missing(const char *n) { FILE *f = fopen("/dev_hdd0/game/BT3PS3000/USRDIR/bt3ps3.log", "a"); if (f) { fprintf(f, "[STUB] %s\\n", n); fclose(f); } }'
    ] + [f'int {s}(void) {{ missing("{s}"); return 0; }}' for s in need]
    stubs_c.write_text("\n".join(lines) + "\n")
    (BUILD / "stubs.txt").write_text("\n".join(need) + "\n")
    rc = run_cmd([PPU_GCC, "-std=gnu99", "-c"] + MACHDEP + [str(stubs_c), "-o", str(stubs_o)])
    if rc.returncode != 0:
        print("ERRO stubs:", rc.stderr)
        return 1
    r = do_link([str(stubs_o)])
    if r.returncode != 0:
        print("ERRO no link final:")
        print(r.stderr[:1200])
        return 1

    r_fself = run_cmd([FSELF, str(elf), str(eboot)])
    if r_fself.returncode != 0:
        print("ERRO no fself:", r_fself.stderr)
        return 1

    print(f"SUCESSO! EBOOT.BIN completo gerado em: {eboot} ({eboot.stat().st_size / 1024:.1f} KB, {len(need)} stubs)")
    return 0

if __name__ == "__main__":
    sys.exit(main())
