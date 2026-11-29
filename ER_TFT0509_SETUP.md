# Waveshare 27686 + EastRising ER-TFT050-9

This JustType profile uses the existing jumper wiring verified by the standalone `lcd_leaf` diagnostic. Keep the jumper connections in `lcd_leaf/reference/installed_wiring.json`. No remapping is required. Select the dedicated profile; the existing Sunton board configurations are separate.

- Board: ESP32-S3 N8R8, 8 MB flash and 8 MB octal PSRAM.
- Editor: **854 x 480 landscape**, software-rotated 90 degrees into the panel's native **480 x 854 RGB565** stream.
- Panel: the exact ST7701S manufacturer sequence and installed GPIOs proven by the diagnostic. Requested PCLK 12 MHz; H pulse/BP/FP 1/16/16; V 1/17/2; about 26.7 Hz. These are bench-tested bring-up timings, not vendor-qualified production limits.
- Display memory: two native PSRAM scanout buffers, one logical landscape render buffer, and two seven-line DRAM bounce buffers. Full landscape frames are rotated before presentation; buffer reuse waits for RGB frame completion.
- Backlight: TCA9554 EXIO2/P1 enable and GPIO6 filtered feedback PWM at 20 kHz. UI 100% is capped at the tested 50% HIGH duty endpoint (~25 mA measured by the user); lower UI values increase HIGH duty to reduce current. This brightness percentage is not a calibrated current percentage. A separate NVS key prevents another board's setting from being misinterpreted. Default maximum is the tested endpoint; reset/startup and shutdown inhibit the converter.
- Storage: 4 MiB app at 0x10000; **0x3f0000 bytes (3.9375 MiB)** FAT/WL documents/content at 0x410000. NVS/PHY stay at 0x9000/0xf000. The layout ends at 0x800000, unlike the default 16 MB layout. No OTA slot.
- Console and document export: native USB Serial/JTAG on the board's USB-C port. BLE keyboard input uses the normal JustType pairing flow. A fresh filesystem boots into the normal first-run setup.

## Build

Activate ESP-IDF **5.5.6**, then from `JustTypeESP`:

```powershell
idf.py -B build-er-tft0509 -DLEAF_BOARD_PROFILE=er-tft0509 build
```

The profile stores its sdkconfig in `build-er-tft0509/sdkconfig` and reads `sdkconfig.defaults` plus `sdkconfig.defaults.ertft0509`. It does not use or overwrite the root sdkconfig. To adjust this profile use the same `-B` and `-D` arguments with `menuconfig`. The display selection is **Leaf display > Display board > Waveshare 27686 + EastRising ER-TFT050-9**.

For a fresh board, build an English-content filesystem sized for this profile:

```powershell
python tools/content/build_packages.py --output build-er-tft0509/content
python "$env:IDF_PATH/components/fatfs/wl_fatfsgen.py" build-er-tft0509/content/seed --output_file build-er-tft0509/content/documents.bin --partition_size 0x3f0000 --sector_size 4096 --long_name_support
```

## Flash

Keep the board identity and actual port in mind; COM9 is the bench board in this session. Close any serial monitor before flashing. Preserve wanted data before replacing firmware/layout. The original full 8 MB flash backup for MAC 28:84:85:a1:bd:24 is in `../device-backups/leaf-lcd-20261129/`.

```powershell
idf.py -B build-er-tft0509 -DLEAF_BOARD_PROFILE=er-tft0509 -p COM9 flash
```

**Only for first provisioning of a blank/backed-up documents area**, write the seed filesystem (this replaces that area's contents):

```powershell
python -m esptool --chip esp32s3 --port COM9 --baud 460800 write_flash 0x410000 build-er-tft0509/content/documents.bin
idf.py -B build-er-tft0509 -DLEAF_BOARD_PROFILE=er-tft0509 -p COM9 monitor
```

Future app updates do not require reprovisioning documents. Do not flash the 16 MB `partitions.csv` or its 0xbf0000-byte filesystem onto this board. Do not use the standalone diagnostic's 1 MiB app partition table for the full app.

## Validation

The diagnostic's native patterns, text, all RGB colors and the moderate backlight were visually confirmed by the user. The production profile preserves that initialization, GPIO list and timing data. Host checks cover GPIO uniqueness, bounce divisibility and the brightness cap; the existing backlight regression suite covers the default boards. Build/flash and application boot results are recorded after the bench run. Software logs cannot establish pixel appearance or keyboard behavior without observation.

### Bench result, 2026-11-29

Built with ESP-IDF 5.5.6 and flashed to COM9 / MAC 28:84:85:a1:bd:24. Bootloader, partition table, application and English-seeded FAT image hashes were verified by esptool. The app is 0x23c540 bytes and fits the 4 MiB slot. Logs confirm 8 MB flash/PSRAM, native panel initialization, backlight enable, `Editor initialized: 854x480`, and `First landscape UI frame presented`. About 3.6 MB PSRAM remained after allocating display buffers. USB export returned `Shortcuts.txt` (895 bytes) and `file 1.txt` (empty), with both file sizes and CRC32 values independently verified from captured frames. No crash or frame-completion timeout was seen in this capture. BLE is scanning; keyboard interaction and visual orientation await user confirmation.

The existing backlight regression suite and the ER GPIO/geometry/current-cap host tests passed. Register data and wiring constants match the visually verified diagnostic. Full boot/export logs, image hashes, the original complete flash backup, and the working diagnostic images are saved in `../device-backups/leaf-lcd-20261129/`.
