# M-VAVE SMK-37 rescue (ESP32-S3 Heltec Tracker)

A standalone USB-host rescue tool for the M-VAVE SMK-37 (Pro/Elite, JieLi AC791N / WL82) that
brings the keyboard back from a black-screen / no-bootloader state by dumping its full 1 MiB
flash and re-installing a bootloader, using an ESP32-S3 (Heltec Wireless Tracker) as the host.

## How this came to be

While porting Bluetooth (A2DP sink + BLE MIDI) into SLOOP Pro for the SMK-37, the new
`--bt both` image was flashed and the unit went to a black screen: the ROM loader stayed alive
(chip key 0x980F, flash ID 0x856014) but the ROM→app handoff never ran, and the stock firmware
has no key-combo into download mode. Recovery needed a host that pulses the JieLi USB_KEY
(0x16EF) at power-up to force UBOOT, then talks M-Flasher's vendor-SCSI loader over USB. That
host is this firmware, running on a Heltec Wireless Tracker (ESP32-S3).

## Ported from

- `jvitkauskas/cardputer-synth-rescue` — the USB-host / JieLi-loader / dump / writer flow
  (`uboot_host`, `usbkey`, `jl`, `writer`, `mflr_loader`, `rescue_blob`).
- The aziz `esp32-bridge` board notes for the Heltec Wireless Tracker V1.1 panel: ST7735S
  80×160, CS38 DC40 RST39 SCK41 MOSI42, backlight GPIO21, Vext GPIO3, `INITR_MINI160x80_PLUGIN`.
- Heltec's own ST7735 examples for the init stream; the LCD driver here uses the Adafruit
  ST7735 path (`initR(INITR_MINI160x80_PLUGIN)`, rotation 1) because the raw verbatim stream
  showed garbage on this board.

## Layout

- `src/heltec/` — firmware: `main.cpp` (session: key → host → loader → 16×64 KiB dump → CRC →
  install → stream), `uboot_host.*` (MSC/vendor-SCSI), `usbkey.*` (0x16EF pulse), `jl.*`,
  `writer.*`, `mflr_loader.h`, `rescue_blob.S` (the m-bootloader image), `heltec_lcd.*` (panel).
- `tools/heltec_capture.py` — COM3 watcher: waits for the `JLDUMP` header, writes
  `smk37_dump.bin`, prints sha256.
- `tools/udplisten.py` — optional UDP step-log listener (port 41234) for cable-free watching.
- `platformio.ini`, `partitions-heltec.csv` — build.

## Build

```sh
pio run -e heltec-tracker            # build
pio run -e heltec-tracker -t upload --upload-port COM3   # flash (board in download mode)
```

The board enters download mode with **hold BOOT, tap RST, release BOOT**. A stray COM3 holder
(e.g. a running capture watcher) must be killed before flashing.

## Use — hardware sequence

1. **Programming / verification:** plug the ESP32's USB into the computer. Flash as above; the
   console (USB-Serial-JTAG) and the LCD confirm the build.
2. **Rescue run:** unplug the ESP32 from the computer, plug its USB into the M-VAVE's USB port,
   and apply **+5 V / GND from an external source** (the keyboard does not feed VBUS). Power the
   M-VAVE on, then **reset the ESP32 once manually** if it does not start the session. The board
   pulses USB_KEY, hosts the synth, dumps 1 MiB in 16 chunks (LCD `DUMP k/16`), verifies CRC,
   installs the m-bootloader image (`WRITE n/m` → `WRITE OK`), reboots and streams the dump over
   COM3 (`tools/heltec_capture.py` writes `smk37_dump.bin` + sha256).
3. **After the bootloader is fully uploaded:** turn the M-VAVE **off**, disconnect it from the
   ESP32, and turn it **on** again. You should see the **m-bootloader screen**; from there use
   M-Flasher (or any other update method) to flash the firmware you want.

## Notes / gotchas

- The WL82 UBOOT1.00 LUN is a dummy (0-byte); only vendor-SCSI tools write it, never a raw
  `\\.\PhysicalDriveN` write.
- Never `restore` a dump from another unit (it carries that unit's BTIF/USRTRIM/TRIMCOPY).
- A PC port that cuts VBUS on detach power-cycles the ESP32 mid-session; power it externally.
- COM3 exists only in the device (stream) phase, not while hosting the synth.