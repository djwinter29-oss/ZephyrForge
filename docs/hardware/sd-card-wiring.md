# Wire an SD card

[Documentation](../README.md) / [Hardware](README.md) / SD-card wiring

Choose the pinout for both the board and storage image. GPIO/GP numbers are MCU signals, not header positions.
Verify the board and breakout labels before wiring.

Disconnect all power while wiring. Use a 3.3 V-compatible socket, short wires and adequate regulated 3.3 V power.
Never apply 5 V to MCU GPIOs or a bare SD card. CMD and DAT0-DAT3 require external pull-ups to 3.3 V for SDMMC,
typically 10 kOhm; SPI modules require suitable SD pull-ups, including CS. Resistors already fitted to the socket
module may be used if they meet the bus requirements; MCU internal pull-ups are not a substitute. Do not pull up CLK.

Jump to [ESP32-S3](#esp32-s3-devkitc-1-n16r8), [Pico](#raspberry-pi-pico-family), or
[STM32](#stm32-targets), then
[prepare and use the card](../guides/sd-card.md).

For controller limits and clock negotiation, see the
[SD storage reference](../reference/sd-storage.md#driver-and-filesystem-configuration).

## ESP32-S3-DevKitC-1 N16R8

Use the configured N16R8 board with either SDMMC or SPI storage.

| SD signal / function | Native four-bit SDMMC | SD-over-SPI |
| --- | --- | --- |
| CLK / SCK | GPIO12 | GPIO12 |
| CMD / MOSI | GPIO11 | GPIO11 |
| DAT0 / MISO | GPIO13 | GPIO13 |
| DAT1 | GPIO14 | Unused |
| DAT2 | GPIO15 | Unused |
| DAT3 / CS | GPIO10 (data, not CS) | GPIO10 (active-low CS) |
| Card detect | GPIO8, active-low, internal pull-up | GPIO8, active-low, internal pull-up |
| Supply / ground | 3V3 / GND | 3V3 / GND |

For SDMMC, use a socket with bidirectional access to all four data lines; an SPI-only breakout or directional SPI
level shifter is unsuitable. Connect the insertion switch from GPIO8 to GND, closing when inserted. A switch that
drives 3.3 V on insertion needs polarity adaptation. There is no card power-control GPIO.

SDMMC uses about 10 mA pad drive on CLK, CMD and DAT0-DAT3. SPI storage uses SPI3; SPI2 remains reserved for the
onboard RGB LED. Leave [flash, PSRAM and boot-strapping pins](README.md#memory-and-reserved-pins) unchanged.

## Raspberry Pi Pico family

The following pinouts apply to Pico, Pico W, Pico 2 and Pico 2 W. For header positions, GP numbers refer to the
shared 40-pin Pico header. Native SDMMC uses PIO1; PIO0 remains available for W-board radio.

| SD signal / function | Native four-bit SDMMC | SD-over-SPI |
| --- | --- | --- |
| CLK / SCK | GP2 (pin 4) | GP2 (pin 4) |
| CMD / MOSI | GP3 (pin 5) | GP3 (pin 5) |
| DAT0 / MISO | GP4 (pin 6) | GP4 (pin 6) |
| DAT1 | GP5 (pin 7) | Unused |
| DAT2 | GP6 (pin 9) | Unused |
| DAT3 / CS | GP7 (pin 10), data not CS | GP7 (pin 10), active-low CS |
| Card detect | GP8 (pin 11), active-high, no MCU pull | GP8 (pin 11), active-high, no MCU pull |
| Supply / ground | 3V3(OUT) pin 36 / GND pin 38 | 3V3(OUT) pin 36 / GND pin 38 |

The native bus needs a 3.3 V socket with bidirectional access to all four data lines. GP5 and GP6 do not carry SPI
data and may remain connected to DAT1 and DAT2. Card detect must be driven or biased: 3.3 V means inserted and low
means absent. The Adafruit microSD SPI/SDIO breakout (P4682) grounds DET without a card and pulls it high when
inserted. An unconnected GP8 can float and read as inserted.

Storage disables the default I2C0 (GP4/GP5) and I2C1 (GP6/GP7) assignments because they overlap the SD pins.
For custom native wiring, DAT0-DAT3 must be four ascending consecutive GPIOs below GPIO32, CLK must be two GPIOs
below DAT0 (modulo 32), and CMD must be another GPIO below GPIO32. Custom SPI wiring must use the selected
controller's SCK, MOSI and MISO functions; CS is an ordinary GPIO.

### Pico card-detect polarity

Adapters can use opposite detect polarities. Check the adapter's documentation or measure GP8 against GND in both
card states; disconnect power before inserting or removing the card. Do not infer detection from the power LED.
The default above expects high when inserted and low when absent. A switch that closes to GND on insertion instead
needs active-low detection and a pull-up to hold GP8 high when absent. An adapter with its own pull-up may not need
the MCU pull-up; do not connect conflicting driven outputs.

Polarity is a build-time hardware setting, not a dashboard setting. For a switch to GND without an external pull-up,
save this example as an overlay, such as `/absolute/path/to/pico-card-detect.overlay`:

```dts
#include <zephyr/dt-bindings/gpio/gpio.h>

&{/zephyr,user} {
	sd-detect-gpios = <&gpio0 8 (GPIO_ACTIVE_LOW | GPIO_PULL_UP)>;
};
```

In the [manual Pico build](../development/manual-firmware-builds.md#raspberry-pi-pico-family), append that absolute
overlay path after the selected SDMMC or SPI storage overlay in `DTC_OVERLAY_FILE`, separated by a semicolon. For
example, the Pico W SDMMC command's overlay argument becomes:

```sh
-DDTC_OVERLAY_FILE="boards/rpi_pico/board.overlay;boards/rpi_pico/soc/rp2040.overlay;boards/rpi_pico/storage/sdmmc.overlay;/absolute/path/to/pico-card-detect.overlay"
```

For SPI, replace the `sdmmc.overlay` entry with `sd_spi.overlay`. Use the matching SoC overlay and Wi-Fi country for
the board. Rebuild and flash the custom image, then verify both absent and inserted states before using the card.
If the adapter supplies the pull-up, omit `GPIO_PULL_UP`; choose the polarity and bias to match the actual circuit.
Rebuild without the custom overlay to restore the default. Correct detection alone does not establish that the SD bus
or filesystem works.

For an active-low switch to GND and a conservative native SDMMC clock, append the supplied
`boards/rpi_pico/storage/sdmmc-active-low-legacy.overlay` after `sdmmc.overlay` instead of the example above. It
selects the MCU pull-up and a 25 MHz requested ceiling; compatible cards still use four-bit transfers. For Pico W,
the manual build's overlay argument is:

```sh
-DDTC_OVERLAY_FILE="boards/rpi_pico/board.overlay;boards/rpi_pico/soc/rp2040.overlay;boards/rpi_pico/storage/sdmmc.overlay;boards/rpi_pico/storage/sdmmc-active-low-legacy.overlay"
```

Apply the project's Zephyr patches before building. Standard builds and GitHub Actions release images retain
active-high detection and the default clock; the custom overlay is configured by CI but is not in those images.

## STM32 targets

Both boards support separate native four-bit, SPI1 and no-storage images. Native STM32 SDIO/SDMMC controllers
operate SD memory cards; no SDIO peripheral/function interface is exposed.

| SD signal / function | Blackpill native SDIO | Blackpill SPI1 | NUCLEO native SDMMC1 | NUCLEO SPI1 |
| --- | --- | --- | --- | --- |
| CLK / SCK | PB15 | PA5 | PC12 | PA5 |
| CMD / MOSI | PA6 | PA7 | PD2 | PB5 |
| DAT0 / MISO | PB4 | PA6 | PC8 | PA6 |
| DAT1 | PA8 | Unused | PC9 | Unused |
| DAT2 | PA9 | Unused | PC10 | Unused |
| DAT3 / CS | PB5, data not CS | PB0, active-low CS | PC11, data not CS | PD14, active-low CS |
| Card detect | PB1 | PB1 | PG2 | PG2 |
| Supply / ground | 3V3 / GND | 3V3 / GND | 3V3 / GND | 3V3 / GND |

Card detect is active-low with an internal pull-up: wire the insertion switch to ground, closing when inserted.
An unwired detect input prevents mounting. There is no card power-control GPIO. Native data/CMD lines require
the external pull-ups described above and a socket with bidirectional access to all four data lines.
The F411 uses exposed alternate SDIO pins, not the PC8-PC12 allocation unavailable on this package.

The NUCLEO Ethernet peripherals are disabled.
On Blackpill, PA4 is held high to deselect an optional SPI flash sharing SPI1; confirm the footprint's chip select
against the exact board revision before populating or using it. Keep USB, console, SWD and oscillator pins unchanged.
