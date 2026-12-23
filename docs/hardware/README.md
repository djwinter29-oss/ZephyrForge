# Boards and connections

[Documentation](../README.md) / Hardware

Use the image built for your exact board and memory variant. This is the supported board list, not a claim that
every combination has passed physical tests; see [recorded coverage](../validation/README.md#board-coverage).

All boards use native USB HID for dashboard management. Match the
[storage profile](../development/firmware-build.md#configuration-and-storage-profiles) to your wiring.

| Board | Flashing connection | Optional radios |
| --- | --- | --- |
| [ESP32-S3-DevKitC-1 N16R8](#esp32-s3-devkitc-1-n16r8) | USB-UART bridge | Wi-Fi and public BLE device information |
| [Pico, Pico 2](#raspberry-pi-pico-targets) | USB BOOTSEL | None |
| [Pico W, Pico 2 W](#raspberry-pi-pico-targets) | USB BOOTSEL | Wi-Fi |
| [Blackpill F411CE, NUCLEO-H753ZI](#stm32-targets) | SWD | None |

For storage, follow [SD-card wiring](sd-card-wiring.md), then [prepare and use the card](../guides/sd-card.md).

## ESP32-S3-DevKitC-1 N16R8

Check for the **ESP32-S3-WROOM-1-N16R8** module: 16 MB quad flash and 8 MB octal PSRAM.
The Zephyr target is `esp32s3_devkitc/esp32s3/procpu`; only PROCPU runs an application.
N4/N8 modules and octal-flash N32R16V/N16R16VA modules need different configuration. Do not infer compatibility
from the ESP32-S3 name alone.

### Connectors

| Connector | Pins/interface | Use |
| --- | --- | --- |
| **USB** | Native USB OTG, GPIO19 D- / GPIO20 D+ | USB HID management; MSC when built with storage and USB export |
| **UART** | USB-UART bridge, UART0 GPIO43 TX / GPIO44 RX | ROM flashing and console at 115200 baud, 8N1 |

Connect both when flashing and managing from one computer. There is no native USB CDC console.
BLE exposes public device information, not management;
see [wireless setup](../guides/wireless.md).

### Memory and reserved pins

The SoC has 512 KiB internal SRAM and no on-chip flash. The module's flash and PSRAM are external; PSRAM is volatile
RAM, not extra flash. Flash runs in DIO at 80 MHz. Octal PSRAM runs at 40 MHz with a boot-time memory test and a
separate 1 MB shared multi-heap. The kernel heap stays in internal RAM.
[SSH images](../guides/diagnostic-shells.md#ssh) use PSRAM for Wi-Fi network buffers.
The [settings reference](../reference/boot-settings.md#flash-reservation) defines the reserved flash region.

GPIO33-37 serve octal PSRAM and are unavailable on N16R8. Leave flash/PSRAM and boot-strapping pins alone; check
the schematic for the exact board revision.

### Onboard RGB LED

The default LED pin is GPIO48. Official DevKitC-1 revisions use GPIO48 (v1.0) or GPIO38 (v1.1); the default is
unverified for the diymore dual-USB-C N16R8 clone. For GPIO38, select `SPIM2_MOSI_GPIO38` instead of
`SPIM2_MOSI_GPIO48` in the hardware overlay and rebuild. Reported board facts follow that selection.

Some YD-ESP32-S3-style clones have a solder link marked **RGB** beside the white LED. An open link disconnects
GPIO48 from the LED input. Check the [board-family pinout](https://github.com/vcc-gnd/YD-ESP32-S3) and
[reference photo](https://github.com/HiraAbbas/Esp32-s3-Onboard-Leds-Rgb-Blinking/blob/main/rgb_solder_jumper.jpeg),
but verify the actual board before changing anything. Disconnect both USB cables and all external power first.
Do not confuse **RGB** with **IN-OUT** or **USB-OTG**, which alter power connections.

## Raspberry Pi Pico targets

| Board | Zephyr target | MCU | SRAM | Flash |
| --- | --- | --- | --- | --- |
| Pico | `rpi_pico/rp2040` | RP2040 | 264 KiB | 2 MB |
| Pico W | `rpi_pico/rp2040/w` | RP2040 | 264 KiB | 2 MB |
| Pico 2 | `rpi_pico2/rp2350a/m33` | RP2350A, Arm cores | 520 KiB | 4 MB |
| Pico 2 W | `rpi_pico2/rp2350a/m33/w` | RP2350A, Arm cores | 520 KiB | 4 MB |

RP2040 and RP2350 images are not interchangeable. The reported board model comes from the build, not detection.
Flash is the external QSPI chip; there is no PSRAM. Images use a 1 MiB code partition and reserve separate regions
for [settings and SSH keys](../reference/boot-settings.md#flash-reservation).

| Connection | Use |
| --- | --- |
| Micro-USB | HID management, MSC when built in, and UF2 flashing in BOOTSEL mode |
| GP0 TX (pin 1), GP1 RX (pin 2), GND (pin 3) | UART0 console at 115200 baud, 8N1 |
| [SD connector pins](sd-card-wiring.md#raspberry-pi-pico-family) | Storage-enabled images only |

There is no USB-UART bridge. Connect a 3.3 V adapter's RX to GP0, TX to GP1, and ground to GND; leave its supply
output disconnected. Install firmware with the
[BOOTSEL procedure](../guides/flashing.md#raspberry-pi-pico-release-image).

Pico and Pico 2 use GP25 for the onboard GPIO LED. Pico W's onboard LED uses CYW43439 radio GPIO 0, not an
RP2040 GPIO; on/off control is available when Wi-Fi is built in. The radio uses PIO0 with GP23 enable,
GP24 shared data/host wake, GP25 chip select and GP29 clock on W variants.
The build clock is 200 MHz on both RP2040 and RP2350. Both settings are overclocks outside the
manufacturer's rated frequency; stability depends on the individual board, power supply and temperature. Back up
data and validate the actual hardware before relying on it.

## STM32 targets

| Board | Zephyr target | CPU build clock | Main SRAM bank reported | Internal flash |
| --- | --- | --- | --- | --- |
| WeAct Blackpill F411CE | `blackpill_f411ce/stm32f411xe` | 96 MHz | 128 KiB | 512 KiB |
| NUCLEO-H753ZI | `nucleo_h753zi/stm32h753xx` | 480 MHz | 512 KiB AXI SRAM | 2 MiB |

Use the exact MCU variant: F401 Blackpill images are not compatible. Blackpill uses PC13 for its GPIO LED;
NUCLEO uses PB0. The CPU clock is fixed by the build.
The H753's other SRAM, DTCM and ITCM banks are not included in the dashboard's reservation accounting.

Blackpill uses its USB connector for management and USART2 PA2 TX / PA3 RX for a 115200 baud, 8N1 console.
USART1 is disabled because PA9 is used by native SDIO. NUCLEO uses the MCU's native USB connector, not the ST-LINK
connector, for management; USART3 PD8 TX / PD9 RX provides the 115200 baud, 8N1 ST-LINK console.
Both retain PA11 D- / PA12 D+ and SWD PA13 / PA14. Disconnect adapter supply outputs when using an external UART
adapter; connect only 3.3 V signals and ground.

SD wiring is defined in the [wiring guide](sd-card-wiring.md#stm32-targets). Source builds use
[SWD flashing](../guides/flashing.md#stm32-images); the final 128 KiB flash sector is reserved for
[boot settings](../reference/boot-settings.md#flash-reservation).
