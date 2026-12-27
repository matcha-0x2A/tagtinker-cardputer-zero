# TagTinker for M5Stack Cardputer Zero

100 % native Linux C11 port of [TagTinker](https://github.com/i12bp8/TagTinker) / [TagTinker-Enhanced](https://github.com/GlitchDaBest/TagTinker-Enhanced) for the **M5Stack Cardputer Zero** (Raspberry Pi Compute Module 0 / BCM2837).

No external microcontroller, no LIRC jitter, no external dependencies beyond `libc` and `libm`.

## Architecture (Native BCM2837 IR TX)

Pricer ESL tags use a **~1.25 MHz IR carrier** with microsecond-level PP4 symbol timing (~40 us bursts and 60 / 121 / 181 / 242 us gaps). Standard Linux LIRC (`gpio-ir-tx` / `pwm-ir-tx`) is designed for 36-40 kHz consumer remotes and cannot reliably hold 1.25 MHz or avoid kernel scheduling jitter.

On the Cardputer Zero, the built-in IR TX LED is wired to **GPIO12**, which maps to **`PWM0` (`ALT0`)** on the BCM2837 SoC:
- `CM_PWM` is clocked from `PLLD` (500 MHz / 200 = **2.500 MHz** bit clock, 400 ns/bit).
- `PWM0` runs in **32-bit Serializer mode**, where `0b10` produces an exact **1.25 MHz** square wave and `0b00` keeps the LED off.
- **DMA (DREQ 5)** streams the encoded PP4 bitstream from uncached VideoCore mailbox memory (`/dev/vcio`) into `PWM_FIF1`, giving zero-jitter hardware timing without disabling Linux interrupts.

## Build & Install (on Cardputer Zero)

```bash
make
sudo make install
# Optional: install camera barcode scanning (zbarimg) and launcher icon
sudo make install-deps install-applaunch
```

## Usage

Direct `/dev/mem` + `/dev/vcio` access requires root (`sudo`) or `CAP_SYS_RAWIO`:

```bash
# Launch the native 320x170 LCD + keyboard GUI
sudo tagtinker ui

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
