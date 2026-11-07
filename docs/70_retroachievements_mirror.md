## RetroAchievements mirror agent (SummerCart64, experimental)

> [!WARNING]
> **EXPERIMENTAL AND UNTESTED ON REAL HARDWARE.** Written 2026-11-07; see the `feat/ra-mirror` branch.

Lets a PC bridge ([sc64-ra](https://github.com/hudsonbrendon/sc64-ra)) evaluate RetroAchievements
against a game running on a **real N64**. The N64's RDRAM is not visible on the cartridge bus, so the
menu installs a tiny agent that copies the RAM pages the achievement set needs into the cart's SDRAM,
where the PC reads them over USB.

### Requirements

- SummerCart64 (firmware 2.20.2+), Expansion Pak installed, ROM up to 60 MiB.
- `ra_mirror_enabled=1` under `[menu]` in `sd:/menu/config.ini`.
- Same constraints as cheats: retail libultra IPL3 only (the agent reuses the cheat-engine hook).

### How it works

1. On ROM load, `ra_mirror_prepare()` enables `ROM_WRITE_ENABLE` and writes a control block at
   SDRAM `0x03C00000` (`SC64RA01`, ROM size, tick, bitmap generation, 256-byte page bitmap).
2. `boot()` copies the agent blob (`src/boot/ra_agent`, ~800 bytes) to `0x807C0000` and asks the
   cheat engine to end with a jump into it instead of the relocated game handler.
3. On every exception the agent: consumes the completion interrupt of its own PI DMA; if the PI is
   idle, issues **one** 4 KiB DMA, either refreshing its copy of the bitmap from the cart or copying
   the next flagged RDRAM page into the mirror (`0x03C01000 + slot * 4 KiB`).
4. The PC bridge writes the bitmap (derived from rcheevos memrefs), polls the mirror at ~30 Hz,
   and runs `rc_client_do_frame`.

Memory map used by the agent: `0x807C0000-0x807C5BFF` (code, 4 KiB bitmap shadow, 1 KiB stack),
just below the cheat engine's default location (`0x807C5C00`).

### Known limitations

- Not frame-perfect: pages refresh round-robin, one per exception. Softcore only.
- 64 MiB ROMs leave no SDRAM for the mirror; the agent is not installed.
- Games that use the top of Expansion Pak memory may conflict (same caveat as cheats).
