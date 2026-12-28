# Formulaire Store CardputerZero (`dev.cardputer.cc`)

Copie-colle les champs ci-dessous sur **https://dev.cardputer.cc/**.

## Source repository
```text
https://github.com/matcha-0x2A/tagtinker-cardputer-zero
```

## App name
```text
TagTinker
```

## One-line summary (<= 80 caractères - ici 67 caractères)
```text
Native 1.25 MHz PP4 infrared ESL toolkit for Cardputer Zero (C11)
```

## Full description
```text
Native Linux C11 port of TagTinker / TagTinker-Enhanced (EE 0.3) for M5Stack Cardputer Zero (BCM2837 / CM0).

Features:
- Jitter-free 1.25 MHz PP4 infrared carrier on GPIO12 using hardware PWM0 + DMA (no LIRC, no external MCU).
- Native 320x170 LCD + keyboard UI (F/X: navigate, Z/C: adjust, Enter/Space: send, Esc: back/quit).
- Persistent known barcodes (~/.config/tagtinker/barcodes.txt) and automatic BMP scan with live 152x152 preview.
- Full CLI (info, ping, wakeup, debug, led, page, image, multi-target, --dry-run).

Permissions note:
- Driving GPIO12 PWM0+DMA via /dev/mem requires root privileges.
- Without root, the UI launches normally from APPLaunch (navigation, barcode list, BMP preview) and warns if IR root rights are missing.
- To enable hardware IR: run `sudo tagtinker ui` from terminal, or add `/etc/sudoers.d/tagtinker` for passwordless IR subcommands (see README).
```

## Categories (1-2)
- `System & Tools` et `Other` 

## Author display name
```text
matcha-0x2A
```

## License
```text
GPL-3.0-only
```

## Share code (4 caractères alphanumériques)
```text
TTNK
```

## Permissions & runtime requirements
Rien

## Icon & Screenshots (fichiers prêts dans ce dossier)
- **Icon (256x256 PNG)** : `icon_256x256.png`
- **Screenshots (320x170 PNG)** : `screenshot_1.png`, `screenshot_2.png`, `screenshot_3.png`
- **Vidéo pour le commentaire de la PR** : `20262812-tagtinker-v0.3.3.mp4`
