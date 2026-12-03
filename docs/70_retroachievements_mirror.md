## RetroAchievements memory agent (SummerCart64, experimental)

> [!WARNING]
> **EXPERIMENTAL.** Runs on a real console with Mario Kart 64; other games are untested.

Lets a bridge on the cart's USB port ([SC64 Link](https://github.com/hudsonbrendon/sc64-link))
evaluate RetroAchievements against a game running on a **real N64**. The N64's RDRAM is not
visible on the cartridge bus, so the menu installs a tiny agent that copies the RAM ranges the
achievement set reads into the cart's SDRAM, where the bridge reads them over USB.

### Requirements

- SummerCart64 (firmware 2.20.2+), ROM up to 56 MiB. No Expansion Pak needed.
- `ra_mirror_enabled=1` under `[menu]` in `sd:/menu/config.ini`.
- Same constraints as cheats: retail libultra IPL3 only (the agent reuses the cheat-engine hook).

### How it works

1. On ROM load, `ra_mirror_prepare()` enables `ROM_WRITE_ENABLE` and writes a control block at
   SDRAM `0x03800000`: `SC64RA03`, ROM size, and an empty range list at `+0x400`.
2. `boot()` stages the agent (`src/boot/ra_agent/agent.S`, 79 instructions) and the cheat-engine
   patcher copies it into the libultra boot area (`0x80000130`-`0x800002FF`) after the IPL3 ran.
   The engine ends with a jump into it instead of the relocated game handler.
3. A VI interrupt marks a snapshot as due. On the first exception that finds the PI idle the
   agent walks the list and copies each range into the snapshot at `+0x10000` with one small PI
   DMA, waiting for each to finish. It then puts `PI_DRAM_ADDR`/`PI_CART_ADDR` back, clears the
   PI interrupt flag unless the game had one pending, and only then enters the game's handler.
4. The bridge writes the list (derived from rcheevos memory reads) and reads the snapshot. The
   agent's state block (RDRAM `0x30`) is listed first and last: a snapshot read over USB is whole
   when both copies match, and the counter in it tells one snapshot from the next.

A list entry is `RDRAM address (multiple of 16) | number of 16-byte blocks - 1`; any word with a
non-zero top byte ends the list, and the agent stops at 256 entries whatever the cart holds.

### Why it must not let a transfer outlive the exception

The first agent started one 4 KiB DMA per game PI interrupt and returned. Its completion
interrupt could land between the agent's look at `MI_INTR` and libultra's own, a few
microseconds later: libultra then took it for the completion of the game's transfer and the game
used data that had not arrived from the cart yet. Hence the rule in `agent.S`: every cart access
starts and ends inside one exception.

### Known limitations

- Costs the console about 4 us per range and 0.2 us per byte with interrupts masked, every frame.
  The bridge caps the list; an empty list costs one PI read per frame.
- The bridge sees most frames, not all. Softcore only.
- 64 MiB ROMs leave no SDRAM for the control block; the agent is not installed.
