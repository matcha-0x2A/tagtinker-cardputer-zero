# TagTinker for M5Stack Cardputer Zero

100 % native Linux C11 port of [TagTinker](https://github.com/i12bp8/TagTinker) / [TagTinker-Enhanced](https://github.com/GlitchDaBest/TagTinker-Enhanced) for the **[M5Stack Cardputer Zero](https://github.com/m5stack/CardputerZeroRepository)** (Raspberry Pi Compute Module 0 / BCM2837).

No external microcontroller, no LIRC jitter, no external dependencies beyond `libc` and `libm`.

## Features

- **Native 1.25 MHz IR TX (`GPIO12 / PWM0 + DMA`)**: jitter-free PP4 ESL frames without LIRC.
- **Native 320x170 LCD + Keyboard UI (`tagtinker ui`)**: direct `/dev/fb_lcd` framebuffer + `tca8418c` evdev keyboard interface with live BMP preview.
- **Cardputer Zero Launcher integration**: 100x100 RGBA icon (`assets/tagtinker.png`) and `.desktop` entry (`assets/tagtinker.desktop`) for `M5CardputerZero-APPLaunch`.
- **Full CLI & Multi-target**: `info`, `ping`, `wakeup`, `debug`, `led`, `page`, `image` (single or comma-separated barcodes), plus `--dry-run`.
- **EE 0.3 protocol parity**: 17-char barcode decoding (letters allowed at positions 0, 1, 16), CRC16, RLE/raw compression, and per-tag timing rules (including Color M 2.2" `1503`/`1605` and HD200 `1358`).

## Architecture (Native BCM2837 IR TX)

Pricer ESL tags use a **~1.25 MHz IR carrier** with microsecond-level PP4 symbol timing (~40 us bursts and 60 / 121 / 181 / 242 us gaps). Standard Linux LIRC (`gpio-ir-tx` / `pwm-ir-tx`) is designed for 36-40 kHz consumer remotes and cannot reliably hold 1.25 MHz or avoid kernel scheduling jitter.

On the Cardputer Zero, the built-in IR TX LED is wired to **GPIO12**, which maps to **`PWM0` (`ALT0`)** on the BCM2837 SoC:
- `CM_PWM` is clocked from `PLLD` (500 MHz / 200 = **2.500 MHz** bit clock, 400 ns/bit).
- `PWM0` runs in **32-bit Serializer mode**, where `0b10` produces an exact **1.25 MHz** square wave and `0b00` keeps the LED off.
- **DMA (DREQ 5)** streams the encoded PP4 bitstream from uncached VideoCore mailbox memory (`/dev/vcio`) into `PWM_FIF1`, giving zero-jitter hardware timing without disabling Linux interrupts.

## Install

### Option 1 - Official Cardputer Zero Repository / Prebuilt `.deb`

Published in the official **[M5Stack CardputerZeroRepository](https://github.com/m5stack/CardputerZeroRepository)**, or download `tagtinker_<version>_arm64.deb` from [Releases](https://github.com/matcha-0x2A/tagtinker-cardputer-zero/releases) and install on the Cardputer Zero:

```bash
sudo dpkg -i tagtinker_*_arm64.deb
```

This installs `/usr/bin/tagtinker`, the launcher entry `/usr/share/APPLaunch/applications/tagtinker.desktop`, and the icon `/usr/share/APPLaunch/share/images/tagtinker.png`.

> **Important (Hardware IR Permissions):**  
> Driving `GPIO12 / PWM0 + DMA` via `/dev/mem` requires `root` privileges. Per CardputerZero Store policy, the `.deb` package does **not** install `/etc/sudoers.d/` or `setuid` files.  
> - **Without `root`**: the **TagTinker** UI launches normally from `APPLaunch` (menu, barcode memorization, BMP preview) and displays `No IR root (UI only; use sudo)` when IR transmission is attempted.  
> - **To enable hardware IR**: either run `sudo tagtinker ui` from a terminal, or grant passwordless `sudo` for the IR subcommands so the `APPLaunch` icon can transmit directly:
>   ```bash
>   sudo install -m 440 /dev/stdin /etc/sudoers.d/tagtinker <<'EOF'
>   %gpio ALL=(root) NOPASSWD: /usr/bin/tagtinker debug
>   %gpio ALL=(root) NOPASSWD: /usr/bin/tagtinker led *
>   %gpio ALL=(root) NOPASSWD: /usr/bin/tagtinker page *
>   %gpio ALL=(root) NOPASSWD: /usr/bin/tagtinker ping *
>   %gpio ALL=(root) NOPASSWD: /usr/bin/tagtinker wakeup *
>   %gpio ALL=(root) NOPASSWD: /usr/bin/tagtinker image *
>   EOF
>   ```

### Option 2 - Build from source (on Cardputer Zero)

```bash
make
sudo make install-applaunch
# Optional: allow passwordless hardware IR commands when launched from APPLaunch
sudo make install-sudoers
```

Without root or `install-sudoers`, the 320x170 UI still opens normally (navigation, barcode decode, BMP preview) and displays a status message if hardware IR lacks root permissions.

To build a `.deb` package locally:

```bash
./scripts/build-deb.sh 0.3.0
```

## 320x170 LCD UI (`tagtinker ui`)

Launch from the **TagTinker** icon in the Cardputer Zero launcher, or from a shell:

```bash
sudo tagtinker ui
```

Controls on the Cardputer Zero keyboard (per `CP0_keys.md`):
- **Up / Down**: `f` / `x` (or `Fn+f` / `Fn+x` = `Up` / `Down`)
- **Left / Right** (LED color, page number): `z` / `c` (or `Fn+z` / `Fn+c` = `Left` / `Right`)
- **Select / Transmit**: `Enter` or `Space`
- **Back / Quit**: `Esc`

The BMP selector scans `.` and `../etiquette` for `.bmp` files and renders a live preview on the 320x170 screen before transmitting.

## CLI Usage

Direct `/dev/mem` + `/dev/vcio` access requires root (`sudo`) or `CAP_SYS_RAWIO`:

```bash
# Decode a 17-char ESL barcode (letters allowed at positions 0, 1, 16)
tagtinker info N401234567891317H

# Broadcast debug screen
sudo tagtinker debug

# Blink LED (red, green, blue, yellow, cyan, magenta, white)
sudo tagtinker led broadcast green 5
sudo tagtinker led N401234567891317H red 10

# Switch page (0..7)
sudo tagtinker page broadcast 0 10
sudo tagtinker page N401234567891317H 1 --forever

# Enhanced wakeup burst (default: 400 repeats)
sudo tagtinker wakeup N401605123451605H 400

# Send a prepared BMP image (1/4/8/24/32-bit) to one or multiple tags
sudo tagtinker image N401234567891317H image.bmp --page 0
sudo tagtinker image N401234567891317H,N401234567891339H image.bmp --page 0

# Dry-run without touching hardware (works on any Linux host)
tagtinker --dry-run image N401234567891317H image.bmp
```

### Options
- `--dry-run` : simulate IR transmission and print frame/DMA word summary.
- `--dma-chan <0..14>` : select BCM2837 DMA channel (default: `5`).
- `--page <0..7>`, `--x <px>`, `--y <px>`, `--fast`, `--raw`, `--rle` for `image`.

## Credits & License

- **furrtek** - Pricer ESL protocol reverse engineering and [PrecIR](https://github.com/furrtek/PrecIR)
- **i12bp8** - Original [TagTinker](https://github.com/i12bp8/TagTinker)
- **GlitchDaBest** - [TagTinker-Enhanced](https://github.com/GlitchDaBest/TagTinker-Enhanced) (EE 0.2 / 0.3 profiles & multi-target logic)
- **7h30th3r0n3** - NFC tag decoding contributions

Licensed under **GPL-3.0-only**. Intended for educational research and hardware you own.
