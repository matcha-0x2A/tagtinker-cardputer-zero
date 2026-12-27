# TagTinker for M5Stack Cardputer Zero

100 % native Linux C11 port of [TagTinker](https://github.com/i12bp8/TagTinker) / TagTinker-Enhanced for the **M5Stack Cardputer Zero** (Raspberry Pi Compute Module 0 / BCM2837).

## How the native IR driver works

Pricer ESL tags use a **~1.25 MHz IR carrier** with microsecond-level PP4 symbol timing (~40 us bursts and 60/121/181/242 us gaps). Standard Linux LIRC (`gpio-ir-tx` / `pwm-ir-tx`) cannot reliably generate 1.25 MHz or avoid kernel scheduling jitter.

On the Cardputer Zero, the built-in IR TX LED is wired to **GPIO12**, which is **PWM0 (`ALT0`)** on the BCM2837 SoC:
- `CM_PWM` is clocked from `PLLD` (500 MHz / 200 = **2.5 MHz** bit clock, 400 ns/bit).
- `PWM0` runs in **32-bit Serializer mode**, where `0b10` produces an exact **1.25 MHz** carrier and `0b00` turns the LED off.
- **DMA (DREQ 5)** feeds the `PWM_FIF1` FIFO from uncached VideoCore mailbox memory (`/dev/vcio`), giving zero-jitter hardware timing without disabling Linux interrupts.

## Build (on Cardputer Zero)

```bash
make
```

## Usage

Direct `/dev/mem` + `/dev/vcio` access requires root (`sudo`) or `CAP_SYS_RAWIO`:

```bash
# Decode a 17-digit ESL barcode
./tagtinker info 22013391234567890

# Broadcast debug screen
sudo ./tagtinker debug

# Blink LED (broadcast or targeted)
sudo ./tagtinker led broadcast green 5
sudo ./tagtinker led 22013391234567890 red 10

# Switch page
sudo ./tagtinker page broadcast 0 10

# Send a prepared BMP image to one or multiple tags
sudo ./tagtinker image 22013391234567890 ../etiquette/152x152_review-chill.bmp --page 0
sudo ./tagtinker image 22013171234567890,22013391234567890 ../etiquette/152x152_review-chill.bmp

# Enhanced wakeup burst (default 400 repeats)
sudo ./tagtinker wakeup 22016051234567890 400

# Dry-run without touching hardware (works on any Linux host)
./tagtinker --dry-run image 22013391234567890 ../etiquette/152x152_review-chill.bmp
```

### Notes for Cardputer Zero
- If `lirc` / `pwm-ir-tx` kernel modules are loaded and claim GPIO12, unload or disable the IR TX overlay before running, or let `bcm2837_ir.c` switch `GPIO12` to `ALT0` (it restores `GPFSEL1` on exit).
- If DMA channel 5 is in use by your kernel/display, pass `--dma-chan <N>` (e.g., `--dma-chan 14`).

## License

GPL-3.0-only (matching upstream TagTinker).
