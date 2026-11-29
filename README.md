# alternateAP30firmware

An alternative, open firmware for the **HIDIZS AP30 "Music Boy"** music player: a new interface built around the player's own keys, a fast music library, Bluetooth that reconnects by itself, an equaliser, and a Game Boy / Game Boy Color emulator.

It is written from scratch for the player's Rockchip RKNanoD chip. It is not made, checked or supported by Hidizs.

> # ⚠️ READ THIS FIRST
>
> **This is an experiment on one person's own player. It is not a product, and nobody stands behind it.**
>
> - **You can permanently break your player with it.** It replaces the firmware on the internal storage. A mistake, a power cut, a different hardware revision or a bug in these tools can leave you with a device that no longer starts and that you cannot repair.
> - **It has run on exactly one unit**, which shipped with stock firmware V1.7.8. Nothing here is known to work on any other unit, revision or stock version.
> - **You will lose your warranty**, and you may lose what is stored on the player.
> - **There is no support.** No help, no fixes on request, no promise that any of this is correct, safe or complete. Much of what is described below was written quickly and tested little.
> - **The author does not recommend or endorse flashing this to any device, and takes no responsibility for anything that happens if you try.** If you go ahead, you do it alone and entirely at your own risk.
>
> The software is provided "as is", without warranty of any kind, as the licence says (GPL-3.0-or-later, sections 15 and 16).
>
> If you are not ready to lose the player, stop here.

## What it looks like

Pictures from the PC simulator, which runs the same interface code as the player. The music is a made-up demo library.

| | | |
|---|---|---|
| ![Home](docs/img/home.png) | ![Artists](docs/img/artists.png) | ![Albums and songs](docs/img/albums.png) |
| Home | Artists, with a letter jump | An artist's albums and songs |
| ![Now playing](docs/img/playing.png) | ![Equaliser](docs/img/equaliser.png) | ![Bluetooth](docs/img/bluetooth.png) |
| Now playing | Equaliser | Bluetooth |
| ![Settings](docs/img/settings.png) | | |
| Settings | | |

## What it does

- **Music:** FLAC, MP3, AAC and ALAC (M4A), Ogg Vorbis, Opus, WAV, AIFF, Musepack and WavPack, up to 192 kHz. Cover art from embedded JPEG pictures. Shuffle, repeat, favourites, and it remembers where you stopped. It keeps how long each song has played: Select on the favourites shows the most played.
- **Library:** by artist (their albums beside the songs), read from the internal memory and the card. A few thousand songs are indexed in seconds.
- **Bluetooth headphones:** search, connect, and reconnect to the last device by itself. The headphones' own play, pause and next keys work.
- **Equaliser:** seven presets and one curve of your own with ten bands.
- **Games:** Game Boy and Game Boy Color, with sound and saves. You bring your own game files.
- **USB disk:** the player shows its internal memory and its card to a computer, to copy music and games.

Known limits:

- Only the 3.5 mm output and Bluetooth have been listened to. The 4.4 mm output is untested.
- The player's eight keys share one electrical line, so **two keys held together read as one**. Games that need a direction together with A or B cannot be played properly. This is the hardware, not something software can fix.
- With something plugged into a jack, the board sends the sound there and not to Bluetooth.
- No playlists, no lyrics, no USB sound-card mode, no PNG covers.
- Pairing with a car has not been tried.

## Keys

| Where | Keys |
|---|---|
| Everywhere | **Wheel:** volume. **Wheel pushed briefly:** lock the screen, or unlock it. **Wheel held 1.5 s:** off ("Powering off" shows after 1 s; let go then and it stays on). **Start:** go to what is playing. A, B, Select and Start act once when pressed; holding them does nothing more |
| Screen locked | Nothing, or with **Settings → Keys when locked → Skip, pause**: Left / Right previous and next song, A pause, the screen staying dark |
| Home | D-pad moves between the tiles. The bar at the bottom says what A, B and Select do on the tile you are on |
| Lists | Up / Down move (past the end, round to the start; held, they stop at the end), Left / Right jump by letter, A opens, B goes back |
| Favourites | Select switches to the most played songs (by time played, longest first) and back |
| Now playing | Left / Right previous and next song (round the queue: after the last song, the first), Up / Down 10 s forwards and back, A pause, Select favourite, Start changes the play order |
| Games | The keys as on the console, one at a time. Wheel: volume. Wheel pushed: menu |

## Installing it for the first time

Read the warning at the top again. Everything in this section can end with a dead player.

You need a Linux PC, a USB-C data cable, and these tools: `cmake`, `ninja`, `arm-none-eabi-gcc` with `arm-none-eabi-newlib`, Python 3.11 or newer, and [`uv`](https://docs.astral.sh/uv/).

### 1. Build the firmware

```bash
cmake -S firmware --preset fw
cmake --build build/fw
```

The file to install is `build/fw/pack_player.img`.

### 2. Let your user talk to the player over USB

```bash
sudo cp tools/70-ap30-rockusb.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
```

### 3. Put the player in loader mode

The loader is a small program in the player that runs before the firmware. In its USB mode it lets a PC read and write the internal storage. The screen stays black the whole time.

1. **Unplug the USB cable.**
2. **Hold the wheel down for 15 seconds.** This is a true power-off. A normal "off" is not enough: the loader only looks at the keys after a true power-off.
3. **Hold D-pad Right, and keep holding it.**
4. **Plug in the USB cable** while still holding D-pad Right.
5. Wait three seconds, then **release the key**.

Check that it worked:

```bash
cd tools
uv run rockusb.py info
```

On the one player this was written for, the answer names the storage `EMMC`, with **983,040 sectors**, and the chip `262C`. **If your player answers anything else, stop: it is not the same hardware, and the addresses these tools write to may be wrong for it.** Leave with `uv run rockusb.py reset`.

### 4. Make a full backup

```bash
uv run rockusb.py backup
```

This reads everything the loader can reach (about 476 MiB, four to five minutes) into `work/backup/` and records its checksum beside it. It contains your stock firmware and your files.

- **Copy that file somewhere safe, off this PC.** It is the only way back to the stock firmware.
- The flashing tool refuses to write anything unless this backup is there and matches its checksum.
- The first 4 MiB of the storage (the loader itself) cannot be read this way and is not in the backup. The tools never write there.

### 5. Rehearse the write path (strongly advised)

Three steps that write data which is already there, to prove that writing works on your unit before anything real is written:

```bash
uv run rockusb.py rehearse 1     # 32 empty sectors over the same empty sectors
uv run rockusb.py rehearse 2     # the whole second firmware slot, from your backup
uv run rockusb.py rehearse 3     # a test pattern into unused space, then cleaned up again
```

Each must end without an error. If one refuses or fails, stop.

### 6. Install

The storage holds the firmware twice, in two slots. This installs into the first one and leaves the stock firmware in the second.

```bash
uv run rockusb.py flash fw1 ../build/fw/pack_player.img --dry-run    # says what it would do
uv run rockusb.py flash fw1 ../build/fw/pack_player.img              # does it, and reads it back
uv run rockusb.py reset                                              # start the player; no key held
```

The player should show its Home screen within about two seconds. The first thing to do is **Settings → Rebuild the library**.

Do not rely on the second slot to save you. The loader only falls back to it when the first slot does not look like a firmware image at all. A firmware that starts and then hangs is not a case it catches.

## Afterwards

**A newer build:** on the player, **Settings → Loader mode** (with the cable in). Then:

```bash
cd tools && uv run devloop.py run ../build/fw/pack_player.img --wait 8
```

It ends with "no log came back". That is normal for this build: the player stays on.

**Music and games:** **Settings → USB disk**. The player appears as two disks, its internal memory and its card. Copy your files, then push the wheel. If anything was copied, the library is rebuilt on the way back. Games go in a folder named `ROMS` on the card.

**Back to the stock firmware:** loader mode (step 3), then

```bash
cd tools && uv run rockusb.py restore fw1     # the first slot as it is in your backup
uv run rockusb.py reset
```

**If the player hangs or shows nothing:** unplug it, hold the wheel for 15 seconds, and go through step 3 again. From loader mode you can install another build or restore the stock firmware. If loader mode itself no longer appears, there is nothing in this project that can help.

**Diagnostics:** **Settings → Diagnostics** is a page of the player with four views, Left / Right to step through them (the music goes on meanwhile). *Time*: how long the firmware has run, played music (and to Bluetooth), had Bluetooth on and connected, run games, kept the screen lit, sat on the cable and charged. *Counts*: starts, charges, games, songs heard, key presses, wheel steps, and a few shares of those. *Battery*: its voltage since it was last charged, the drop per hour, the time left at that rate, and the charge before. *Hardware*: every key, the wheel, the card and a few internal values. The player has no clock, so every time is time the firmware ran: the hours it was off are not counted, and the battery curve is against running time. The counts start with the first firmware that keeps them (`AP30/STATS.BIN`; song times in `AP30/PLAYS.BIN`). B goes back; on the Hardware page, where B is one of the keys tested, hold it for a second.

## What the tools will not do

The flashing tool only writes inside the two firmware slots. It refuses to touch:

- the boot area with the loader,
- the stock firmware's settings block (the stock firmware erases your internal memory if that block is damaged),
- the internal memory where your files are,
- anything at all when the backup is missing or does not match its checksum.

These guards are code, written by the same person as the rest. They can be wrong.

## Trying it without a player

The simulator runs the interface on a PC, with made-up Bluetooth and no sound.

```bash
cmake --preset host && cmake --build build/host
./build/host/ap30-sim --window      # arrows, X = A, Z = B, Enter = Start, Backspace = Select, +/- the wheel
```

To hear the decoders and the equaliser on a PC: `build/host/ap30-play song.flac out.wav --eq "More bass"`.

`tools/check.sh` runs everything that can be checked without the player: the PC build with sanitizers, the tests, the firmware build, and a kernel test under QEMU.

## Layout

| Path | What |
|---|---|
| `firmware/` | The firmware: board code (`kern`), boot shim (`boot`), services (`svc`), decoders for the second core (`hifi`), interface (`ui`), emulator (`emu`), applications (`apps`), the PC builds (`platform/host`) |
| `firmware/third_party/` | Libraries it is built with, each under its own licence |
| `tools/` | Image builder, the loader-mode USB tools, font tools, tests |
| `docs/PROVENANCE.md` | Which files were ported from where |

## Licence and credits

**GPL-3.0-or-later** ([LICENSE](LICENSE)).

Much of the audio path, the storage code and the library index are ported from [echo-mini-newfw](https://github.com/berettavexee/echo-mini-newfw) (MIT), a firmware for another player with the same chip. Without it this project would not exist. `docs/PROVENANCE.md` lists every ported file.

Third-party libraries, with their licences, are listed in `firmware/third_party/vendor.toml`: LVGL, FatFs, FreeRTOS, Walnut-CGB, minigb_apu, dr_flac, Opus, Tremor, libmpcdec, WavPack, the PacketVideo MP3 and AAC decoders, Apple ALAC, and the Montserrat and Fusion Pixel fonts.

No vendor firmware, no vendor artwork and no code from Rockchip's SDK is in this repository. "HIDIZS", "AP30" and "Game Boy" belong to their owners and are used here only to say what this runs on and what it plays.
