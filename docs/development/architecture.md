# Firmware architecture

[Documentation](../README.md) / Development / Architecture

ZephyrForge is a Zephyr foundation for applications across ESP32-S3, Raspberry Pi Pico and STM32 boards.
All supported targets use USB HID for management. Other services depend on the board and image; Bluetooth LE,
when included, exposes public device information rather than management. This page owns service boundaries and
concurrency rules. For board connections see [hardware](../hardware/README.md); for extension and test commands
see [firmware development](firmware.md).

```mermaid
flowchart LR
    subgraph Device["Board / Zephyr"]
        USB["Native USB HID"] --> Control["Control and report services"]
        Control --> Settings["Boot settings"]
        Control --> Telemetry["Telemetry"]
        Control --> Board["Board integration"]
        Control -.-> WiFi["Wi-Fi station (optional)"]
        Control -.-> Storage["SD storage and benchmark (optional)"]
        MSC["Native USB MSC (optional)"] -.- Storage
        BLE["Public BLE information (optional)"]
        BLE -.-> Board
        UART["UART logs / optional diagnostic shell"]
        Shell["SSH diagnostic shell (optional)"] -.- WiFi
    end
    Direct["Direct browser"] -->|WebHID| USB
    Browser["Browser"] --> Bridge["Python or .NET loopback host"] --> USB
    Drive["Computer drive access"] -.-> MSC
    Central["BLE central"] -->|Public read| BLE
    Serial["Serial terminal"] --> UART
    SSH["SSH client"] --> Shell
```

Python and .NET serve the same dashboard and own their USB connections. Direct is an independent browser frontend.
Dashed connections and services marked optional are present only when supported and selected.
The [USB HID](../reference/usb-hid.md), [Bluetooth LE](../reference/bluetooth-le.md), and
[HTTP API](../reference/http-api.md) references define their interfaces.

## Service responsibilities

| Service | Responsibility |
| --- | --- |
| Application lifecycle | Boot order, synchronization, wakeups and bounded service polling |
| Board integration | Hardware identity and snapshots, clock, and delayed reboot |
| Control and reports | Validate USB commands and compose service snapshots |
| Protocol encoding | Define payload types and encode wire data without live service reads |
| Boot settings | Own the settings cache, record validation, synchronization and flash persistence |
| USB and Bluetooth | USB management reports; optional public BLE information and connection lifecycle |
| Wi-Fi, when built | Saved-network joins, candidate tests and scans |
| Telemetry | CPU load, temperature and clock sampling |
| Storage and benchmark, when built | Card detection, disk/FAT lifecycle, exclusive ownership and media jobs |
| Diagnostic shells, when built | UART and authenticated SSH inspection without application mutations |

Board configuration defines hardware identity and wiring; build-time module selection determines available services.
Settings are loaded at boot, and every image includes the settings writer. An omitted radio is not advertised
and cannot be restored by a runtime switch. Hosts use reported capabilities, including runtime MSC availability,
rather than assuming every board has the same services. Storage mounts existing FAT volumes without automatic
formatting and grants exclusive card ownership to firmware or USB. See [build options](firmware-build.md#optional-modules)
for dependencies and [storage ownership](../reference/sd-storage.md#safety-and-ownership) for application filesystem
users.

## Platform integration

Board overlays own wiring and peripheral selection. The build selects one SoC family for identity, memory and clock
information, plus one board implementation for board facts. The board implementation uses the selected SoC family's
decoders to interpret pinctrl. Common board code owns startup, reset handling, serial formatting and snapshots.
Reuse the family implementation for new boards with the same hardware conventions, but add a board implementation
that selects the required decoder.

Board integration connects services to Zephyr drivers and board-specific hardware. The
[board guide](../hardware/README.md) defines supported hardware and the
[SD storage reference](../reference/sd-storage.md#driver-and-filesystem-configuration) describes controller choices.

- **ESP32-S3-DevKitC-1 N16R8:** Runs the application on PROCPU; Wi-Fi, public BLE and the onboard RGB LED can
  be included. Storage uses native SDMMC or SPI.
- **Pico and Pico 2 families:** Share the USB and service interfaces. W variants can include Wi-Fi; the non-W
  variants have no radio. Native SD uses the Pico PIO host; SPI storage is also supported.
- **Blackpill F411CE and NUCLEO-H753ZI:** Use the same USB and service interfaces with no Wi-Fi or BLE.
  Storage uses the STM32 native SD memory-card driver or SPI.

The storage-free profile omits the SD stack on every target. Settings-save support, telemetry features, USB mass
storage, benchmarks and diagnostic shells are independently subject to their build and hardware dependencies;
consult the [module table](firmware-build.md#optional-modules) rather than assuming a board's default image.

## Lifecycle and failure handling

### Boot

Load [boot settings](../reference/boot-settings.md#boot-sequence) before consumers start, then apply the clock policy
and initialize the services included in the image. When storage is built, its worker starts after the management
transports and handles card detection and mounting. A mount failure is logged without stopping management or radios.
Settings-load failure is recoverable with defaults. Storage, Wi-Fi and Bluetooth retain their own service error/retry
state without blocking the remaining image. USB initialization failure is logged and the service loop continues with
other available paths; it is not treated as a successful management transport. SSH failure leaves SSH unavailable
without disabling USB management.

### Threads and locking

USB and, when present, BLE callbacks run in their respective stack threads. After boot, shared control,
staging and BLE connection state use the recursive application mutex. Wi-Fi, when built, owns a separate mutex;
callers do not access its state directly. Settings owns an independent mutex covering its cache and flash I/O;
its [API contract](../reference/boot-settings.md#using-the-api) defines copied reads, contention and module ownership.

When locks must be nested, acquire the application mutex before a service-state mutex. The storage worker may
acquire the media mutex before the storage-snapshot mutex; the snapshot mutex is never held while waiting for media
ownership. Service callbacks do not acquire the application mutex while holding a service-state mutex.

After boot, blocking flash saves, Wi-Fi driver requests and filesystem operations run on dedicated workers outside
the application lock and management loop. The main loop wakes on module events and the earliest armed deadline,
and waits indefinitely when none is armed. This is not a response-time guarantee. When SSH is built, it initializes
its host identity on a separate startup thread; failure leaves SSH unavailable without disabling USB management.

When Wi-Fi is built, its events wake the main loop, which applies request results and driver events to the lifecycle.
The saved network and a candidate test do not own the station simultaneously: cancellation or failure releases the
candidate before a saved-network retry. An admitted scan takes priority over background link checks, but not
disconnect cleanup. Only scans dispatched to the driver remain exclusive after timeout, until the driver finishes.

Do not reduce thread stacks without workload-specific high-water measurements on the target. The
[qualification procedure](../validation/firmware-qualification.md#resource-and-responsiveness-budgets) defines
resource and responsiveness checks.

### Command completion and recovery

Reboot and settings-save admission are serialized with storage ownership when storage is present. A queued handoff or
command result is not proof that the resulting operation finished. Hosts must never replay uncertain state-changing
commands. The [USB control contract](../reference/usb-hid.md#report-id-20-control-command--result) defines result
semantics, and the [dashboard guide](../guides/dashboard-use.md#recover-after-a-timeout) explains operator recovery.
