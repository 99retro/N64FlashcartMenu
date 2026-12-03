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

### The box over the game

From revision 2 (control block `+0x0C`) the agent also draws. The bridge renders an "achievement
unlocked" box, stores its pixels in cart memory at `+0x20000`, writes a list of rows at `+0x900`
or `+0xA00` (pairs of words: byte offset from `VI_ORIGIN`, length - 1; a negative word ends it;
32 rows at most) and points `+0x800` at the list in use, with the `VI_WIDTH` it was laid out
for at `+0x804`. The agent copies the rows into each frame buffer once, when it first shows up
in `VI_ORIGIN`, and only while the video mode has that width. To catch the buffer the game has
just put on screen, the snapshot and the box are done on the first exception *after* the one
that carries the VI interrupt. The box moves by writing the next list into the slot that is not
in use and switching `+0x800` to it. Cost: about 0.2 us per byte with interrupts masked, per new
frame buffer (3 ms for a 240 x 32 box).

The agent occupies four gaps of the boot area: `0x80000090` (overlay), `0x80000130` (hand back),
`0x80000190` (entry) and `0x80000200` (snapshot), with its state at `0x80000010`-`0x57`.

### Leaving the game

From revision 3 the agent can be asked to give the console up. With the top bit of `+0x800` set,
the rest of the word is the offset in the control block of code to run: the agent jumps to it
straight in cart memory (`0xB3800000 +` offset), with exceptions masked and the PI idle, and never
comes back. The SC64 Link puts there a routine that silences the console, switches the
cartridge back to its bootloader and runs the bootloader's IPL3, which is what the console does
when its reset button is pressed; the menu comes up again. No part of the game is patched for
this, and nothing happens until the Link asks.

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

## Languages of the SC64 Link screens

The SC64 Link view (status, Wi-Fi setup, RetroAchievements) speaks the language the Link is
set to: English, Portuguese, Spanish, French, German, Italian, Japanese or Simplified
Chinese. The Link names it in its status report, and **L** on the status screen moves to the
next one. The texts are in `src/menu/views/link_lang.c`, one block per language, the format
strings with their arguments in the same order. The default font (Firple) has Japanese but
no Simplified Chinese, so a second font is registered for that view (`FNT_LINK_ZH`): a
subset of Noto Sans SC Bold with only the characters those texts use, its line height set to
Firple's. `assets/fonts/make_link_fonts.py` builds it and adds to `assets/fonts/charset.txt` what the
other languages need. The rest of the menu is in English.

## USB commands for the SC64 Link

The menu answers text commands on the cartridge's USB port (`src/menu/usb_comm.c`); the Link
uses them for its screens on the TV and for its web interface.

| Command | Answer |
|---|---|
| `version` | `version <revision>`: what this menu knows (`LINK_MENU_REVISION`). |
| `link?` (sent by the menu) | `link version\|network\|address\|signal\|clock\|language` |
| `link-lang <code>` (sent by the menu) | The Link switches language and answers as to `link?`. |
| `link-scan`, `link-wifi<TAB>name<TAB>password` (sent by the menu) | `link-networks ...`, `link-wifi-result 0\|1` |
| `link-ra?`, `link-ra-enable N`, `link-ra-login<TAB>user<TAB>password`, `link-ra-logout`, `link-ra-list N` (sent by the menu) | `link-ra enabled\|user\|login\|game\|unlocked\|total\|items`, `link-ra-items first\|...` |
| `fs-ls <path>` | Listing staged in cart memory; `fs ok <bytes> <entries>` |
| `fs-get <offset> <length> <path>` | Part of a file staged; `fs ok <bytes> <file size>` |
| `fs-put <offset> <length> <path>` | Writes the staged bytes (offset 0 creates the file, otherwise it must continue it) |
| `fs-rm <path>`, `fs-mkdir <path>`, `fs-mv <path><TAB><new path>` | `fs ok` or `fs err <reason>` |
| `launch <path>` | Opens the screen of that ROM; `press a` then starts it |
| `reboot`, `press <button>`, `screenshot`, `file-crc <path>`, `send-file` | As their names say |

The staging area is cart memory `+32 MiB` (PI `0x12000000`), 1 MiB: far above the menu ROM and
free while the menu runs. Text is the control channel only, so a transfer is not bound by the
size of a USB text packet.
