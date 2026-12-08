# Use Direct

[Documentation](../../README.md) / [Dashboards](README.md) / Direct

Direct connects to a ZephyrForge board from desktop Chrome or Edge using USB (WebHID) or Bluetooth LE
(Web Bluetooth). It does not need the Python or .NET host application.

## Choose how to run it

| Option | Start |
| --- | --- |
| Hosted page | [Open Direct](https://djwinter29-oss.github.io/ZephyrForge/) |
| Repository checkout | Run `bash tools/host/run-direct.sh --port 8000` from the repository root |
| Release ZIP | Extract `zephyrforge-direct-vX.Y.Z.zip`, then run `python3 server.py --port 8000` |

The hosted page follows a published release. For firmware built from a checkout, or a board/image variant the hosted
page does not support, run Direct from the firmware's matching checkout.

For either local option, open **http://127.0.0.1:8000/**. The local server uses Python's standard library, not the
ZephyrForge Python host package. The browser talks directly to HID/BLE; the server does not bridge those connections.

WebHID and Web Bluetooth need a supported browser/OS and a secure context: HTTPS or localhost, not a `file://`
page. Bluetooth support on Linux varies by browser and adapter. The dashboard has no JavaScript bundle or runtime
package installation step.

Local checkout launches serve a temporary versioned snapshot; restart the server after editing or committing.
The version tooltip shows the source commit. For version rules and development checks, see
[host development](../../development/host-tools.md#direct-integration).

## Connect a board

Follow [USB connection](../dashboard-use.md#connect-over-usb) or [Bluetooth connection](../wireless.md#bluetooth-le).
The shared [dashboard guide](../dashboard-use.md) covers status, settings, and recovery.
Optional [SSH diagnostics](../console.md#ssh) use an external SSH client, not the dashboard.

If Bluetooth setup fails, the dialog identifies the failed setup step and retains the browser's error.
While connecting, the dialog names the current setup step. GATT connection, discovery operations and session
unlock each have a 30-second operation deadline; a timed-out setup is disconnected rather than retried with
unresolved native operations. The nearby-device chooser remains user-controlled.
During pairing, Direct keeps the GATT connection open and retries only the encrypted identity read for up to
30 seconds, including a browser read that does not resolve. Cancellation ends the wait;
Control-key proofs and commands are not retried by this pairing wait.
An encrypted identity failure ends setup without automatically reconnecting: disconnecting does not prove that
Windows cancelled its pairing operation. `Connection already in progress` can report a pending native pairing
operation, even though GATT connection and service discovery succeeded.
Each selection makes only one GATT connection attempt, including failures during discovery: connecting may
already have started pairing. Link loss aborts setup immediately. Disconnect fences queued reads, proofs and
commands even if the browser reuses the same device object; late setup cannot resume on a replacement connection.
If identity reads were rejected before the deadline, the timeout retains the last browser error instead of
replacing it with a generic pairing failure.
Challenge-read and proof-write failures retain the browser error; a failed challenge read is not diagnosed as
a rejected Control key. Command authorization failures are reported separately from an uncertain command write.
The browser console records each setup attempt, including its step and connection state. Compare these with
the board's UART connection, link-security, and disconnect messages; a browser authorization error alone does
not identify whether link encryption or session authorization failed. Keep the Control key out of diagnostics.
Firmware logs its connection-time encryption request and any immediate request error. It also logs pairing
completion with the bond flag, or pairing failure with Zephyr's security error code.
These are pairing outcomes, not Control-key authorization results.

For browser-owned confirm-only pairing on Windows, enable **Web Bluetooth confirm pairing support** at
`chrome://flags/#enable-web-bluetooth-confirm-pairing-support` and relaunch Chrome. This enables the browser's
pairing handler; it does not suppress Windows system consent or prove compatibility with the board.
Direct's read retry does not give webpage JavaScript an explicit native pairing API.
Some Windows setups leave a pairing window with **Allow** disabled even after the encrypted management connection
starts. Dismissing it is not a verified recovery procedure and may interrupt the connection.
Direct cannot suppress this host-owned security dialog; this Windows pairing compatibility issue remains unresolved.

If `chrome://device-log/?types=Bluetooth` repeatedly shows `BluetoothDeviceWinrt::IsPaired(): True` alongside
protocol errors while encrypted identity reads fail with `SecurityError`, Windows' saved pairing state has not
provided the required encrypted access. Chromium initiates pairing after an authorization failure only when the
device is reported as unpaired, so repeating the read does not request fresh pairing in this state.
The paired flag alone does not prove that a persistent bond or removable Windows device entry exists.

Close Direct, pairing helpers, and pending pairing dialogs, then remove only the selected board's entry in
Windows **Settings > Bluetooth & devices > Devices**. Match the board's advertised name and Bluetooth address;
do not remove unrelated devices. Do not pair it again through Settings before trying the browser connection,
because that can recreate the saved state. Web Bluetooth cannot remove Windows' pairing entry itself.
If no entry is visible, or native unpairing returns `AccessDenied` even when elevated, stop removal attempts rather
than deleting drivers, the adapter, or registry entries. These recovery steps are not a verified fix for subsequent
non-bondable reconnections; confirm an encrypted identity read rather than relying on Windows' paired label.

### Isolate Windows encryption from Chrome

From a checkout on Windows with the .NET 10 SDK, close Direct's Bluetooth connection and any old Windows pairing
window. Find the board's Bluetooth address in `chrome://bluetooth-internals`, then remove its separators:

```powershell
dotnet run --project tools/host/ble-pairing-windows -- BLUETOOTH_ADDRESS
```

The utility asks you once to authorize encrypted access to that address, initiates native confirm-only pairing,
and retains Windows' system consent. It accepts only the selected device's confirm-only request and completes the
pairing deferral on an MTA worker without blocking the event callback. It then requests an uncached identity read
with Windows' `EncryptionRequired` GATT protection level. It needs no Control key and writes no firmware settings
or management commands. An unsuccessful native pairing result stops the utility without GATT discovery or reads.
A pairing result alone is not success: the encrypted 26-byte identity read must succeed.
It then asks Windows to maintain the GATT connection and verifies another encrypted identity read on an active
session before inviting Direct to connect. It reports session changes, stops maintaining an interrupted link
rather than deliberately re-pairing, and rejects an unsupported, inactive or interrupted maintained session.
Non-bondable pairing does not persist across connections.
Compare whether Windows shows the stuck popup during this native connection with the behavior in Direct.
Share only the reported stage, pairing result, OS-reported pairing state, GATT status, and ATT error; never the Control key.

If Windows reports paired but the identity read fails with ATT error `5` (Insufficient Authentication), the
reported pairing state has not established the required encrypted link. A stale entry is one possible cause,
not a diagnosis: the board does not retain bonds. To explicitly remove only this board's entry and retry native
pairing, close other connections to this board and use repair:

```powershell
dotnet run --project tools/host/ble-pairing-windows -- BLUETOOTH_ADDRESS --repair
```

Every mode requires just one `yes` confirmation before any device operation. In repair mode, the prompt explicitly
authorizes removal of only the selected device's Windows pairing entry and encrypted access. Repair releases the
old device reference before requesting access again; removal failure stops the utility. Firmware settings and
security policy are unchanged.

If the board is absent from Windows Settings, or pairing should remain browser-owned after entry removal, use
unpair-only mode instead of repair:

```powershell
dotnet run --project tools/host/ble-pairing-windows -- BLUETOOTH_ADDRESS --unpair-only
```

Its confirmation authorizes removal only for the selected address. It reports Windows' pairing state and
native unpairing result, then exits without requesting pairing or GATT reads. Only `Unpaired` and `AlreadyUnpaired`
count as completed entry removal; a failure or deadline does not verify removal. Close the utility before trying
the browser connection, and do not pair through Settings first.

If maintained native encrypted access succeeds after Windows consent, keep the utility open while connecting and
using Direct with the same board. Disconnect Direct before pressing Enter to release the utility's connection.
This checks whether Windows lets Chrome reuse the existing encrypted link without a new pairing exchange.
The utility does not replace Direct's Control-key unlock or command proofs; firmware still enforces Secure
Connections encryption, encrypted management attributes and non-bondable pairing. This hand-off remains a
Windows-specific diagnostic, not the intended standalone Direct workflow; confirm fresh live diagnostics.
Web Bluetooth alone cannot explicitly own native pairing or keep a native GATT session alive.

Windows' [custom pairing documentation](https://learn.microsoft.com/en-us/windows/apps/develop/devices-sensors/pair-devices)
states that desktop custom pairing always shows a system consent dialog. Consent is retained, and non-bondable
pairing may require it again on each connection; a permanently stuck consent window is not expected normal UX.
Windows association API completion with this board remains unverified. The utility's managed 60-second deadline does not call WinRT's
native cancellation handler; timing out does not prove that an outstanding OS operation has been cancelled.
It reports the deadline independently of native cleanup, which can itself remain blocked. The setup deadline is
disabled after verified encrypted access so it does not interrupt the maintained session.
If acceptance and deferral completion are logged but no pairing result arrives, stop the helper and close Direct
before another attempt. Turn Windows Bluetooth off and back on to clear a pending host association; if the host
remains stuck, restart Windows. Do not run overlapping pairing attempts or treat discovery as encrypted access.
`OperationAlreadyInProgress` means Windows refused the new pairing attempt because an association operation is
already pending. The utility stops without starting GATT reads in that case; removing a saved pairing entry does
not demonstrate that the pending operation was cancelled.
