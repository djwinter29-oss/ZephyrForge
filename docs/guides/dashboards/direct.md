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
During pairing, Direct keeps the GATT connection open and retries only the encrypted identity read for up to
30 seconds, including a browser read that does not resolve. Cancellation ends the wait;
Control-key proofs and commands are not retried by this pairing wait.
The browser console records each setup attempt, including its step and connection state. Compare these with
the board's UART connection, link-security, and disconnect messages; a browser authorization error alone does
not identify whether link encryption or session authorization failed. Keep the Control key out of diagnostics.

On Windows, leave **Web Bluetooth confirm pairing support** at
`chrome://flags/#enable-web-bluetooth-confirm-pairing-support` on **Default**. If you enabled it while troubleshooting,
restore Default and relaunch Chrome before retrying with the board's connection-time encryption request.
Some Windows setups leave a pairing window with **Allow** disabled even after the encrypted management connection
starts. Dismissing it is not a verified recovery procedure and may interrupt the connection.
Direct cannot suppress this host-owned security dialog; this Windows pairing compatibility issue remains unresolved.

### Isolate Windows pairing from Chrome

From a checkout on Windows with the .NET 10 SDK, close Direct's Bluetooth connection and any old Windows pairing
window. Find the board's Bluetooth address in `chrome://bluetooth-internals`, then remove its separators:

```powershell
dotnet run --project tools/host/ble-pairing-windows -- BLUETOOTH_ADDRESS
```

The utility asks you to authorize confirm-only pairing for that address, requests encryption through Windows'
native pairing API, and reads the encrypted 26-byte identity without a Control key. It writes no firmware settings
or management commands. A pairing result alone is not success: the encrypted identity read must succeed.
It retains a successful connection until you press Enter; non-bondable pairing does not persist across connections.
Compare whether Windows shows the stuck popup during this native connection with the behavior in Direct.
Share only the reported stage, pairing result, GATT status, and ATT error; never the Control key.

If native encrypted access succeeds without the popup, keep the utility open and try connecting Direct to the same
board. This checks whether Windows lets Chrome reuse the existing encrypted link. This hand-off is a diagnostic,
not a verified replacement for Direct's pairing flow; confirm fresh live diagnostics and absence of a new popup.
