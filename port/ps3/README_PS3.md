# Dragon Ball Z: Budokai Tenkaichi 3 — Porte Nativo para PlayStation 3 (PSL1GHT)

* **Criador do Porte PS3:** **@Psxps3** (Pesquisar no YouTube: `@Psxps3` / `PSX PS3`)
* **Base Original (Recompilação Estática / Xbox 360):** Projeto `bt3xbx` (`Lucas-Tito`)
* **SDK Utilizado:** PSL1GHT / PS3DEV (64-bit PPU + RSX 720p)

---

## 1. Como Instalar e Rodar no PS3 (HEN / CFW)

1. Instale o arquivo `BT3PS3000_PRO_FINAL.pkg` pelo **Package Manager** do PS3.
2. Abra a pasta `dev_hdd0`, entre em `game`, abra a pasta **`BT3PS3000`** e entre na pasta **`USRDIR`**.
3. Coloque a ISO americana (`SLUS-21678`, ~2,81 GiB) renomeada como **`bt3.iso`** dentro da pasta `USRDIR` (`/dev_hdd0/game/BT3PS3000/USRDIR/bt3.iso`).
4. Abra o jogo na XMB e aguarde a conversão inicial concluir.

---

## 2. Como Compilar o `.pkg` do PlayStation 3

```bash
export PS3DEV="\$PWD/ps3sdk/ps3dev"
export PSL1GHT="\$PS3DEV/ppu"

python3 port/x360/tools/preparar_iso_console.py --saida port/ps3/src
python3 port/ps3/tools/build_jogo.py

cp -f port/build/ps3_full/bt3_ps3_full.elf port/build/ps3_full/bt3_stripped.elf
./ps3sdk/ps3dev/ppu/bin/ppu-strip port/build/ps3_full/bt3_stripped.elf
./ps3sdk/ps3dev/bin/sprxlinker port/build/ps3_full/bt3_stripped.elf
./ps3sdk/ps3dev/bin/make_self_npdrm port/build/ps3_full/bt3_stripped.elf port/build/BT3PS3000/USRDIR/EBOOT.BIN UP0001-BT3PS3000_00-0000000000000000

PYTHONPATH="ps3sdk/PSL1GHT/tools/ps3py" python3 ps3sdk/PSL1GHT/tools/ps3py/pkg.py \
  -c UP0001-BT3PS3000_00-0000000000000000 port/build/BT3PS3000/ port/build/BT3PS3000_PRO_FINAL.pkg
./ps3sdk/ps3dev/bin/package_finalize port/build/BT3PS3000_PRO_FINAL.pkg
```

---

## 3. Guia para Futuros Portes (Ex.: *Budokai Tenkaichi 4* / Mods)

Para adaptar este porte do PS3 para o mod **Dragon Ball Z: Budokai Tenkaichi 4 (BT4)** ou outras modificações baseadas na ISO americana (`SLUS-21678`):

1. **Validação e Selo da ISO (`port/x360/conv/`):** Atualizar os hashes SHA-1 e índices dos arquivos `.AFS` modificados em `port/x360/conv/iso_conv.c` e regerar o cabeçalho `port/ps3/src/iso_selo.h` via `preparar_iso_console.py`.
2. **Tabelas de Personagens, Trajes e Músicas (`port/data/`):** Atualizar as tabelas estáticas de slots, transformações e trilhas sonoras em `port/data/` conforme as adições do BT4.
3. **Regras Críticas do Hardware PS3 (Já Implementadas):**
   * **GPU RSX (`port/ps3/src/render/gs_rsx.c`):** Buffer de comandos alocado em páginas de `1 MB` via `sysMemoryAllocate(..., SYS_MEMORY_PAGE_SIZE_1M, ...)` e espera de VSYNC via `gcmGetFlipStatus()` antes de cada `gcmSetFlip()`.
   * **Threads LV2 (`port/ps3/src/iso_ps3.c`):** Estruturas compartilhadas entre threads (`ConvArg`) em memória global `static`, pois a stack de cada thread no Cell LV2 é isolada.
