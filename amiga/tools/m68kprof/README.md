# m68kprof — exact 68000 cycle profiler for the VVVVVV port

Runs the game code (original logic + the Amiga renderer front end, `vvvbench.elf`) as a
bare-metal 68000 program inside Musashi and charges every executed cycle to its program
counter. Display primitives are stubs (`guest/bench.c`), so this measures CPU work in the game
and renderer front end, not blitter time. Cycle counts are ideal 68000 timings; on the emulated
A500 (1 MB chip + 1 MB slow, 5-plane display) calibration loops run 1.2-1.3x slower.
25 Hz needs about 624 raster lines per tick, i.e. roughly 218k profiler cycles.

```sh
# once: Musashi (MIT-style licence) outside the repo
git clone https://github.com/kstenerud/Musashi ~/vvvvvv-data/tools/Musashi
sh amiga/tools/m68kprof/build.sh /tmp/m68kprof            # host tool
cmake -S amiga/game -B <build> -DVVV_BENCH=ON ... && cmake --build <build> --target vvvbench.elf
cp amiga/tools/m68kprof/replays/intro.txt <build>/data/bench_replay.txt   # or any host replay
/tmp/m68kprof/m68kprof <build>/vvvbench.elf --root <build> --out prof.bin
python3 amiga/tools/m68kprof/report.py prof.bin <build>/vvvbench.elf --ticks N
sh amiga/tools/m68kprof/callers.sh /tmp/m68kprof/m68kprof <build>/vvvbench.elf <build> N SYMBOL...
```
Replays use the host format (`amiga/port/host/replays`), including `@start rx,ry,x,y[,g]`;
`@reset` clears the profile at that point (e.g. after the menus).
