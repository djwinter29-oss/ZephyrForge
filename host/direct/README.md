# Direct dashboard

[Documentation](../../docs/README.md) / [Dashboards](../README.md) / Direct

Direct connects to a ZephyrForge board from desktop Chrome or Edge using USB (WebHID). It does not need the
Python or .NET host application.

## Choose how to run it

| Option | Start |
| --- | --- |
| Hosted page | [Open Direct](https://djwinter29-oss.github.io/ZephyrForge/) |
| Repository checkout | Run `bash tools/host/run-direct.sh --port 8000` from the repository root |
| Release ZIP | Extract `zephyrforge-direct-vX.Y.Z.zip`, then run `python3 server.py --port 8000` |

The hosted page follows a published release. For firmware built from a checkout, or a board/image variant the hosted
page does not support, run Direct from the firmware's matching checkout.

For either local option, open **http://127.0.0.1:8000/**. The local server uses Python's standard library, not the
ZephyrForge Python host package. The browser talks directly to HID; the server does not bridge the connection.

WebHID needs a supported browser/OS and a secure context: HTTPS or localhost, not a `file://` page. The dashboard
has no JavaScript bundle or runtime package installation step.

Local checkout launches serve a temporary versioned snapshot; restart the server after editing or committing.
The version tooltip shows the source commit. For version rules and development checks, see
[host development](../../docs/development/host-development.md#direct-integration).

## Connect a board

Choose **USB**, then **Select board**, and grant browser access to ZephyrForge. Check the full identity and
[live status](../README.md#read-the-dashboard) before making changes. The USB button can show a shortened ID.

## Wireless settings

In **Device information**, open **Boot configuration**. Enable Wi-Fi, then enter a network name or scan for one.
Follow the [Wi-Fi test and save steps](../../docs/guides/wireless.md#wi-fi). Bluetooth settings include key
generation on supported images.

A failed replacement test invalidates the previous tested pair. The form explains why Save is blocked and
checks again on confirmation. Test successfully or cancel to clear temporary credentials. Canceling reloads
flash and discards **all unsaved board settings**. If cancellation fails, saving remains blocked until cleanup
is confirmed.

## Recovery in the browser

Keep the originating tab open during [command recovery](../README.md#recover-after-a-timeout). Pending recovery
does not carry to a new tab. **Abandon unresolved recovery…** clears only the local record after confirmation,
not the board's state. Navigating away releases the board; returning through browser history starts disconnected
with drafts cleared.

Pending records from older Direct versions may have used Bluetooth, so Direct cannot safely match their results
over USB. Inspect the board before explicitly clearing such a recovery hold.
