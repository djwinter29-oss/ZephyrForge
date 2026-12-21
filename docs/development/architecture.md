# Firmware architecture

[Documentation](../README.md) / Development / Architecture

All boards use USB HID for management. Python and .NET serve the same dashboard and own their USB connections.
Direct uses WebHID in the browser. Bluetooth LE, when included, exposes public device information only.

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

[Build options](firmware-build.md#optional-modules) determine which services can start. Hosts must use reported
capabilities because availability can also change at runtime, notably for USB mass storage. Application filesystem
users must respect [exclusive card ownership](../reference/sd-storage.md#safety-and-ownership).

## Platform integration

Board overlays select peripherals and wiring. Each board reports its pin assignments using the SoC family's
pinctrl decoder. Reuse the family implementation for identity, memory and clock information when adding a board
with the same hardware conventions. Common code handles startup, reset, serial formatting and snapshots.

See [supported boards](../hardware/README.md),
[storage controllers](../reference/sd-storage.md#driver-and-filesystem-configuration) and
[firmware development](firmware-development.md) for target details and tests.

## Lifecycle and failure handling

### Boot

Load [boot settings](../reference/boot-settings.md#boot-sequence) before consumers start, then apply the clock policy
and initialize the services included in the image. When storage is built, its worker starts after the management
transports and handles card detection and mounting. A mount failure is logged without stopping management or radios.
Settings-load failure is recoverable with defaults. Storage, Wi-Fi and Bluetooth retain their own service error/retry
state without blocking the remaining image. USB initialization failure is logged and the service loop continues with
other available services; it is not treated as a successful management connection.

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

Do not reduce thread stacks without workload-specific high-water measurements on the target.

### Command completion and recovery

Reboot and settings-save admission are serialized with storage ownership when storage is present. A queued handoff or
command result is not proof that the resulting operation finished. Hosts must never replay uncertain state-changing
commands. The [USB control contract](../reference/usb-hid.md#report-id-20-control-command--result) defines result
semantics, and the [dashboard guide](../../host/README.md#recover-after-a-timeout) explains operator recovery.
