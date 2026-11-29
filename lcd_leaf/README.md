# JustType Leaf LCD diagnostic

Standalone ESP-IDF **5.5.6**, ESP32-S3 project for Waveshare **SKU 27686 / N8R8** and EastRising **ER-TFT050-9**, 480 x 854 portrait, native RGB565. No JustType application sources, LVGL, network, filesystem, or managed components are used. Requires only the ESP-IDF toolchain. The existing `lcd_stress` is for a different 800 x 480 board and is not a wiring or timing reference for this test.

**This build matches the user-provided installed breakout wiring below. No jumper remapping is required.** The original pasted GPIO array matches these connections. Earlier diagnostic builds used an alternative direct-board RGB mapping; that mapping is not the installed wiring. Software cannot validate physical continuity, connector orientation, rail tolerance, panel-to-die wiring, or converter compatibility.

## Installed breakout wiring

Numbers in the first two columns are **40-pin connector pin numbers**, not ESP32 GPIO numbers. The LCD signal determines the firmware function; the Waveshare net name does not restrict how its GPIO can be routed through the ESP32-S3 GPIO matrix. `reference/installed_wiring.json` preserves the supplied connections and their schematic-derived GPIOs.

| Waveshare J2 pin | LCD pin | LCD signal | ESP32 GPIO |
| --- | --- | --- | --- |
| 19 | 5 | R0 | 48 |
| 20 | 6 | R1 | 47 |
| 26 | 7 | R2 | 10 |
| 27 | 8 | R3 | 9 |
| 9 | 9 | R4 | 1 |
| 31 | 13 | G0 | 8 |
| 14 | 14 | G1 | 39 |
| 15 | 15 | G2 | 38 |
| 35 | 16 | G3 | 16 |
| 17 | 17 | G4 | 5 |
| 18 | 18 | G5 | 45 |
| 21 | 21 | B0 | 21 |
| 22 | 22 | B1 | 14 |
| 23 | 23 | B2 | 13 |
| 24 | 24 | B3 | 12 |
| 25 | 25 | B4 | 11 |
| 30 | 30 | PCLK | 3 |
| 32 | 32 | HSYNC | 18 |
| 33 | 33 | VSYNC | 17 |
| 13 | 34 | DE | 40 |
| 10 | 38 | SPI SDA | 2 |
| 11 | 39 | SPI SCL | 42 |
| 12 | 40 | SPI CS | 41 |
| 6 | 37 | RESET | TCA9554 P2 / EXIO3 |
| 5 | 4 | VDD 3.3 V | Supply |
| 4 | 3 | GND | Ground |
| 34 | 29 | GND | Ground |
| 40 | 36 | GND | Ground |
| 1 | 2 | Backlight LEDA (+) | AP3032 output |
| 2 | 1 | Backlight LEDK (-) | Current-sense return |

```c
// B0-B4, G0-G5, R0-R4; least significant bit first.
int data_gpio_nums[16] = {
    21, 14, 13, 12, 11,
    8, 39, 38, 16, 5, 45,
    48, 47, 10, 9, 1
};
```

In particular, J2 pin 35 (board TP_INT net) is GPIO16 and is intentionally repurposed as LCD G3. It does not conflict with the I2C bus on GPIO15/7. Touch is not initialized or connected in this diagnostic. Board PCLK/SPI/RGB net labels are likewise repurposed by the jumpers. All configured RGB, sync, SPI, I2C and backlight GPIOs are distinct.

LCD pins **10,11,12,19,20,26,27,28** go to GND; pins **31,35** remain disconnected. This matches ST7701S section 6.2 note 2 requiring unused parallel data inputs at a defined level. Native RGB565 uses ST7701S DB[20:16], DB[13:8], DB[4:0] (section 8.6.1 table 12 p73), corresponding to the panel's R0-R4/G0-G5/B0-B4 names. GPIO3/45 are strapping pins; avoid added pulls that change boot behavior. USB remains on GPIO19/20. The agent has checked the documents, not physical continuity.

## Expander and backlight inhibit

The schematic identifies **U5 TCA9554PWR**, A2:A0 grounded: **7-bit I2C address 0x20**. Board I2C is **SDA GPIO15 / SCL GPIO7**; GPIO16 is independently used for LCD G3 through J2 pin 35. EXIO numbering is one-based: EXIO1=P0 touch reset, **EXIO2=P1 backlight enable**, **EXIO3=P2 LCD reset**.

At startup the program:

1. Drives **GPIO6 high** for the lower-current feedback-bias endpoint; EXIO2 is the actual converter enable.
2. Creates a 100 kHz I2C bus and probes only 0x20. A missing device stops initialization; it does not silently select CH422G or another address.
3. Reads input, output, polarity and configuration registers. Clears P1/P2 in output register **0x01 before changing direction**; makes only P1/P2 outputs via configuration register **0x03**. Preserves other bits and reads back each write.
4. Keeps BL_EN low and reset asserted until serial `start`. Uses P2 high 10 ms, low 100 ms, high at least 120 ms before commands. The manufacturer uses 10/100/10 ms; the final delay is extended to satisfy the controller reset/Sleep Out restrictions in section 7.5.5.

Backlight defaults OFF at boot and is disabled during reset/error handling. Following the user's report that compatibility was confirmed and the backlight is connected to the Waveshare LED output, explicit `backlight on` / `backlight off` commands were added. `backlight on` requires successful LCD initialization. It configures GPIO6 for 20 kHz PWM, 8-bit duty 128/256 (50% HIGH), waits for the feedback bias to settle, then sets TCA9554 P1/EXIO2 HIGH with latch readback; unrelated output bits are preserved. The board RC network averages this to a moderate feedback bias. Turning off clears EXIO2 before stopping PWM at HIGH; boot holds HIGH with EXIO2 off. No brightness sweep is performed. Status reports the commanded state, not measured light/current/voltage.

The published AP3032 feedback network (R9/R10/R11/R13) and its 200 mV feedback reference imply that raising GPIO6 reduces LED current. The initial HIGH-only endpoint was dark according to the user, with 16.14 V measured across LCD LEDA/LEDK and 0.039 V from LEDK to board ground. With the schematic 5.1 ohm sense resistor, the latter is approximately 7.6 mA. The present 50% PWM profile targets roughly 24 mA by calculation; actual current must be checked with the sense voltage (approximately 0.12 V expected), not assumed from PWM duty. This is a schematic-based inference, not a current calibration. See [AP3032 manufacturer datasheet](https://www.diodes.com/datasheet/download/AP3032.pdf). The agent has not independently measured converter compatibility, LED current, output voltage or component population. If I2C fails, software cannot guarantee the physical BL_EN state. Power-on/bootloader states precede application control.

ER datasheet p9 lists VDD 2.5-3.3 V (2.8 V typical); 3.3 V is the maximum operating supply, not a tolerance margin. Check the actual rail before use. Backlight values are 18 V typical / 19.2 V maximum at the table's stated test condition, 30 mA typical / 40 mA maximum; these are not permission to apply an unregulated fixed-voltage supply.

## Initialization provenance and exact adaptations

The manufacturer product page's **Initialization Program** link was retrieved directly through a browser (HTTP clients returned 403):

- [EastRising product and tutorial](https://www.buydisplay.com/5-inch-480x854-ips-tft-lcd-display-rgb-interface-st7701-controller)
- [Exact initialization ZIP](https://www.buydisplay.com/download/initial/ER-TFT050-9_Tutorial_Initial.zip), listed Dec 28, 2023.

`reference/st7701s_Initial.h` contains the **unaltered** file from that ZIP. SHA256: `642bb89342b2a1dde4ab61ca4a34f56a79c787cb3894db3d9ffba3469c7aaf02`. It is reference data and is not compiled as an 8051 header. `main/panel_init.inc` ports its command stream. All manufacturer BK0/BK1 power, gamma and gate-drive parameters retain their exact values. Changes are limited to:

- Hardware reset via TCA9554, with the longer release delay described above.
- Insert BK0 **C3=00,10,11**: explicit DE mode, active-low HS/VS, rising-edge panel sampling, active-high DE. HBP/VBP fields are unused in DE mode; values match the documented starting timing choices. ST7701S section 12.3.2.10 p272 defines these bits.
- Change command **3A from 77 to 50**: native RGB565 VIPF[2:0]=101 at bits 6:4, reserved low bits zero, per section 12.2.30 p218. This has the same RGB field as commonly used 0x55; do not retain the vendor's 0x77 RGB888 setting with this wiring.
- Omit the vendor's dummy 00 parameter after DCS **11 Sleep Out / 29 Display On**, which have no parameters in the controller command table. Preserve its 120 ms and 10 ms delays.
- Use checked ESP-IDF GPIO calls for the vendor's 9-bit rising-edge SPI framing: D/C bit first, then 8 data bits MSB-first; CS pulses per byte, ~5 us minimum half-period (~100 kHz maximum). No bidirectional SPI reads are attempted.

BK0 **C0=E9,03** sets `(0x69+1)*8+3*2=854` lines, matching the panel. **C1=11,02** sets controller VBP=17 and VFP=2. These values come from the exact panel's initialization, not a generic ST7701 driver default. Panel write acceptance cannot be established with this transmit-only implementation.

## Timing choices and configuration

All pins, geometry, clocks, porches, bounce rows and cycle interval are in `main/leaf_config.h`. There is one installed breakout wiring configuration, matching the user-provided connector list.

The ER datasheet and initialization do **not** supply a complete external RGB timing table. Therefore these defaults are an **experimental bring-up profile**, not a claim of panel-compatible production timings:

| Setting | Default | Basis / limitation |
| --- | --- | --- |
| Active width/height | 480 / 854 | ER datasheet p5; vendor C0=E9,03 |
| Pixel clock | 12 MHz requested | Conservative engineering choice for jumper wires; ST7701S p49 minimum period 33 ns and high/low 15 ns permit this slower clock at IC level. No panel minimum or refresh range is supplied. |
| H pulse / BP / FP | 1 / 16 / 16 pixel clocks | Pulse/FP are explicit experimental choices; BP=16 matches C3 reset HBP value. These are not manufacturer panel timings. |
| V pulse / BP / FP | 1 / 17 / 2 lines | Pulse is experimental; BP/FP follow the exact vendor C1 register values. DE mode avoids relying on HV-mode back-porch counting. |
| Polarity | HS/VS low, DE high | Explicit C3=00; IDF sync idle high, DE idle low |
| Pixel edge | ESP launches falling, LCD samples rising | C3 DP=0, IDF `pclk_active_neg=1` |
| Framebuffer | 819,840 bytes, RGB565 in PSRAM | One full frame; allocation and actual external-RAM placement checked |
| Bounce buffers | Two x 6,720 bytes in DRAM | Seven lines; 854 is divisible by 7 as required by IDF's driver |

Totals are **513 x 874**, nominal refresh **26.764 Hz** at 12 MHz. This deliberately low refresh may flicker or be rejected by the panel. Serial logs distinguish requested PCLK and nominal refresh from ESP VSYNC-measured refresh and inferred PCLK (clock-divider quantization is possible). Neither VSYNC interrupts nor an inferred clock verify the panel signal waveform, reception, underruns, or pixels. Use a scope/logic analyzer at the LCD pins to verify setup/hold, edge, line length, DE width and timing; obtain vendor limits before qualifying any timing. Do not substitute timings from another ST7701S panel without labelling and testing them.

One framebuffer keeps the test simple. Pattern transitions can tear while the settled pattern should remain static; this is not an animation performance test. No flash writes occur while the RGB diagnostic is running.

## Build, flash, and monitor

From PowerShell with ESP-IDF 5.5.6 installed (adjust the toolchain path on another machine):

```powershell
Set-Location C:\Users\karpy\OneDrive\Documents\dev\JustType\JustTypeESP\lcd_leaf
. C:\Users\karpy\esp\esp-idf-v5.5.6\export.ps1
idf.py build
```

Defaults select ESP32-S3, 8 MB flash, 8 MB octal PSRAM at 80 MHz, 240 MHz CPU and **USB Serial/JTAG console at 115200 baud**. Use the board's USB-C data port. No additional component installation is required. Do not reuse the main project's sdkconfig or its partition table.

**Before flashing:** power down, verify each jumper against the installed table and verify unused-input termination, verify rail voltage and leave both backlight leads disconnected. Back up any firmware/data you need to restore. This standalone project uses ESP-IDF's default single-factory-app partition layout and does not mount or preserve a JustType documents partition by design. A full flash replaces the bootloader/partition table/app in its written ranges; it does not erase every other flash sector.

Only after these checks, select the actual diagnostic board port:

```powershell
idf.py -p COM3 flash monitor
```

`COM3` is an example, not a detected port. Do not use `app-flash` against an unknown existing partition layout. If USB download needs recovery, hold BOOT, press/release RESET, then release BOOT. Exit monitor with Ctrl+]. Restore the backed-up firmware/partition layout before returning the board to JustType use.

At boot, inspect chip/flash/PSRAM logs and the TCA9554 latch/config readbacks. Expected safe state is P1=0, P2=0 with both configured as outputs. On a fresh expander power-on, other directions remain inputs (configuration F9); unrelated latch bits are preserved, not forced.

## Serial test sequence

Commands are lowercase and terminated by Enter. Use `help` or `status` at any time. The installed wiring must be physically validated before `start`.

1. `start`: release/reset LCD, send the full panel sequence, allocate the framebuffer and start black RGB output. Look for **INITIALIZATION_COMPLETE** after at least one second of ESP VSYNC activity. This reports software/peripheral progress independent of image visibility. A GPIO, expander, allocation, or driver failure reports **FAILED**, inhibits further start attempts until reboot, deletes the RGB driver if allocated, and attempts to hold reset/backlight low.
2. With the backlight disconnected, use scope/logic-analyzer measurements to check SPI, reset, PCLK, DE and sync at the panel. A black-looking panel is expected and is not evidence of initialization failure.
3. Independently validate backlight power electrically before any visible-image test. For the board LED output, use `backlight on` after `start`; use `backlight off` to disable it. Boot/reset/error paths keep it off. An independently powered backlight does not need the board driver enabled.
4. `cycle`: red, green, blue, white, black, RGB color bars, 16-pixel checkerboard, then text, every four seconds. `pause` holds the current pattern. `next` advances once. `1` through `8` select the corresponding pattern and pause cycling.

The text screen shows native resolution, requested pixel clock, nominal refresh, porch values and a left-to-right D0-D15 single-bit stripe test. Solid colors reveal channel swaps; bars/bit stripes reveal missing lanes; checkerboard helps reveal clock/phase or alignment errors. Judge settled patterns after a transition. Every five seconds the firmware reports ESP VSYNC rate, inferred pixel clock and free PSRAM; these are not automated image-quality tests.

## Validation and remaining assumptions

**Working installed-wiring result, 2026-11-29:** The user supplied the actual J2-to-LCD breakout connection list. Tracing that list through the schematic confirms the original pasted GPIO array, including GPIO16 via J2 pin 35. Firmware was changed to match those installed connections, rebuilt with IDF 5.5.6, and flashed with esptool image-hash verification. `start` completed, status was READY, and the backlight was enabled at 20 kHz / 50% HIGH feedback bias. The user explicitly confirmed **a white screen is visible**. No physical remapping was needed. This supersedes the earlier recommendation to rewire to the board's standard signal naming. The full pattern cycle was then selected; color ordering and other pattern quality still require visual observation. COM9 is held open by the bench serial helper to keep the live test accessible.

- `idf.py build` passed locally with ESP-IDF **5.5.6** for ESP32-S3. The app fits the default 1 MiB factory partition. Source checks passed for the unaltered vendor-file hash, preservation of every original command except the documented adaptations, unique GPIO assignments, and bounce-buffer divisibility. See the hardware validation record below for flashing and boot checks; LCD waveform and visible pattern tests remain unperformed.
- On 2026-11-29, at the user's request, the board on **COM9** (MAC **28:84:85:a1:bd:24**, ESP32-S3 rev 0.2, 8 MB flash / 8 MB PSRAM) was flashed; esptool verified all written image hashes. The full original 8 MB flash backup, its SHA256 and final boot log are in `../../device-backups/leaf-lcd-20261129/`. Boot, PSRAM memory test, TCA9554 at 0x20, backlight-low/reset-low setup and serial `status` response passed. The USB Serial/JTAG driver is explicitly installed because IDF 5.5.6's default VFS nonblocking input path does not receive commands without its RX ring buffer. Subsequently, `start` reported INITIALIZATION_COMPLETE / READY, with a PSRAM framebuffer and ESP RGB VSYNC around 26.7 Hz. A checkerboard was selected. These checks do not establish panel reception or visible image correctness; waveform measurements remain unperformed.
- After the user connected the backlight to the Waveshare LED output and requested a rerun, the manual-backlight build was flashed and its image hash verified. `start`, `backlight on`, `cycle`, and `status` passed: READY, backlight enable latch ON, red/green pattern transitions, and ESP VSYNC about 26.7 Hz. Serial output is saved in `../../device-backups/leaf-lcd-20261129/diagnostic-backlight-cycle.log`. The device was left cycling; actual emitted light and image appearance await user observation.
- Schematic/model/revision, breakout numbering, and panel RGB888-pad-to-FPC correspondence require continuity checks/vendor confirmation. There is no authenticated module-ID or register readback in this implementation.
- External panel timing limits, physical reset waveform, power sequencing, 3.3 V tolerance, and backlight electrical compatibility remain unmeasured.
- A prior flex-adapter design in this workspace used **upper lanes with RGB888 COLMOD**. Its wiring is a different configuration; do not combine that adapter's lane placement with this native-RGB565 test.

## Primary references

- [Waveshare schematic, single sheet: GPIO table, J2, U5 and backlight circuit](https://files.waveshare.com/wiki/ESP32-S3-LCD-Driver-Board/ESP32-S3-LCD-Driver-Board-Sch.pdf)
- [Waveshare SKU 27686 documentation](https://docs.waveshare.com/ESP32-S3-LCD-Driver-Board)
- [EastRising ER-TFT050-9 datasheet, pp5,8,9](https://www.buydisplay.com/download/manual/ER-TFT050-9_Datasheet.pdf)
- [ST7701S v1.4 controller datasheet from Newhaven Display](https://support.newhavendisplay.com/hc/en-us/article_attachments/14549585937815): sections 6.2, 7.5.3, 7.5.5, 8.2.1, 8.6.1, 12.2.30, 12.3.2.7-10.
- [TI TCA9554 datasheet, address and register definitions](https://www.ti.com/lit/ds/symlink/tca9554.pdf)
- [Espressif RGB interface and 3-wire SPI guidance](https://docs.espressif.com/projects/esp-iot-solution/en/latest/display/lcd/rgb_lcd.html)
- Installed ESP-IDF 5.5.6 `esp_lcd_panel_rgb.h` / `esp_lcd_panel_rgb.c`: GPIO ordering, launch-edge semantics, PSRAM framebuffer and bounce-buffer divisibility checks.
