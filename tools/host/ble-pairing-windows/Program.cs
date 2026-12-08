// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

using System.Globalization;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;
using Windows.Devices.Enumeration;

if (!OperatingSystem.IsWindows())
{
    Console.Error.WriteLine("This diagnostic requires Windows and its Bluetooth adapter.");
    return 1;
}
if (args.Length is < 1 or > 2 || (args.Length == 2 && args[1] is not ("--repair" or "--unpair-only")) ||
    args[0].Length != 12 ||
    !ulong.TryParse(args[0], NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out var address))
{
    Console.Error.WriteLine("Usage: dotnet run --project tools/host/ble-pairing-windows -- " +
        "BLUETOOTH_ADDRESS [--repair|--unpair-only]");
    Console.Error.WriteLine("Use 12 hexadecimal digits without separators, from chrome://bluetooth-internals.");
    return 1;
}

Console.WriteLine("Close Direct's Bluetooth connection and any old Windows pairing window first.");
var repair = args.Length == 2 && args[1] == "--repair";
var unpairOnly = args.Length == 2 && args[1] == "--unpair-only";
if (!unpairOnly)
{
    Console.WriteLine("This test uses native Windows pairing; Windows may show its system consent dialog.");
    Console.WriteLine("It accesses only the selected device and reads its encrypted identity.");
}
Console.WriteLine("It does not need a Control key, write settings, or unlock management.");
if (repair || unpairOnly)
{
    Console.WriteLine($"Entry removal targets only the Windows pairing entry for address {args[0]}.");
    Console.WriteLine("It does not erase board settings or change firmware security.");
}
Console.Write(unpairOnly
    ? "Authorize entry removal only for this device? Type yes: "
    : repair
        ? "Authorize entry removal and encrypted access for this device? Type yes: "
        : "Authorize encrypted access for this device? Type yes: ");
if (Console.ReadLine() != "yes")
{
    Console.Error.WriteLine("Operation not authorized; no device operation was started.");
    return 1;
}

using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
var stage = "opening device";
using var deadlineNotice = timeout.Token.Register(() =>
{
    Console.Error.WriteLine($"60-second deadline reached during {Volatile.Read(ref stage)}.");
    Console.Error.WriteLine(unpairOnly
        ? "Pairing-entry removal was not verified. Native cleanup may still be pending."
        : "Encrypted access was not verified. Native cleanup may still be pending.");
    Console.Error.WriteLine("If this process does not exit, press Ctrl+C; do not start a parallel pairing attempt.");
});
try
{
    if (repair || unpairOnly)
    {
        stage = "opening cached device for entry removal";
        using var cached = await BluetoothLEDevice.FromBluetoothAddressAsync(address).AsTask().WaitAsync(timeout.Token);
        if (cached is null)
        {
            Console.Error.WriteLine("Device is not in Windows' discovery cache; the pairing entry was not removed.");
            return 1;
        }
        Console.WriteLine($"Removing selected Windows pairing entry: {cached.Name}");
        Console.WriteLine($"Windows reports paired before removal: {cached.DeviceInformation.Pairing.IsPaired}");
        stage = "removing Windows pairing entry";
        var unpaired = await cached.DeviceInformation.Pairing.UnpairAsync().AsTask().WaitAsync(timeout.Token);
        Console.WriteLine($"Native unpairing result: {unpaired.Status}");
        if (unpaired.Status is not (DeviceUnpairingResultStatus.Unpaired or DeviceUnpairingResultStatus.AlreadyUnpaired))
        {
            Console.Error.WriteLine("Windows pairing entry removal failed; encrypted access was not started.");
            return 1;
        }
        if (unpairOnly)
        {
            Console.WriteLine("Unpair-only completed. No pairing or GATT reads were requested.");
            return 0;
        }
    }
    stage = "opening device";
    using var device = await BluetoothLEDevice.FromBluetoothAddressAsync(address).AsTask().WaitAsync(timeout.Token);
    if (device is null)
    {
        Console.Error.WriteLine("Device is not in Windows' discovery cache. Scan in Chrome first, then close its connection.");
        return 1;
    }
    Console.WriteLine($"Device: {device.Name}");
    Console.WriteLine($"Windows reports paired: {device.DeviceInformation.Pairing.IsPaired}");
    var pairing = device.DeviceInformation.Pairing.Custom;
    var acceptance = new TaskCompletionSource<Task>(TaskCreationOptions.RunContinuationsAsynchronously);
    void AcceptSelectedDevice(DeviceInformationCustomPairing sender, DevicePairingRequestedEventArgs request)
    {
        Console.WriteLine($"Native pairing request: {request.PairingKind}");
        if (request.PairingKind != DevicePairingKinds.ConfirmOnly)
        {
            Console.Error.WriteLine("Unsupported pairing request; it was not accepted.");
            return;
        }
        var deferral = request.GetDeferral();
        // Complete on an MTA worker rather than blocking the Windows pairing event.
        var worker = new Task(() =>
        {
            try
            {
                timeout.Token.ThrowIfCancellationRequested();
                request.Accept();
                Console.WriteLine("Confirm-only request accepted.");
            }
            finally
            {
                deferral.Complete();
            }
            Console.WriteLine("Windows pairing deferral completed.");
        });
        acceptance.SetResult(worker);
        worker.Start(TaskScheduler.Default);
    }
    stage = "native confirm-only pairing";
    pairing.PairingRequested += AcceptSelectedDevice;
    try
    {
        Console.WriteLine("Complete Windows' consent dialog for this selected board if shown.");
        var pending = pairing.PairAsync(DevicePairingKinds.ConfirmOnly, DevicePairingProtectionLevel.Encryption)
            .AsTask();
        var first = await Task.WhenAny(pending, acceptance.Task).WaitAsync(timeout.Token);
        if (first == acceptance.Task || acceptance.Task.IsCompletedSuccessfully)
        {
            await (await acceptance.Task).WaitAsync(timeout.Token);
        }
        var paired = await pending.WaitAsync(timeout.Token);
        Console.WriteLine($"Native pairing result: {paired.Status}; protection: {paired.ProtectionLevelUsed}");
        if (paired.Status == DevicePairingResultStatus.OperationAlreadyInProgress)
        {
            Console.Error.WriteLine("Windows already has a pairing operation pending; no GATT read was started.");
            Console.Error.WriteLine("Close other pairing clients. If this persists, restart Windows before retrying.");
            return 1;
        }
        if (paired.Status is not (DevicePairingResultStatus.Paired or DevicePairingResultStatus.AlreadyPaired))
        {
            Console.Error.WriteLine("Native pairing did not succeed; no GATT read was started.");
            return 1;
        }
    }
    finally
    {
        pairing.PairingRequested -= AcceptSelectedDevice;
    }
    stage = "management service discovery";
    var services = await device.GetGattServicesForUuidAsync(
        Guid.Parse("ef5c0000-7c91-4d70-8b32-6e856443f502"), BluetoothCacheMode.Uncached)
        .AsTask().WaitAsync(timeout.Token);
    Console.WriteLine($"Service discovery: {services.Status}; ATT error: {services.ProtocolError}");
    try
    {
        if (services.Status != GattCommunicationStatus.Success || services.Services.Count != 1)
        {
            Console.Error.WriteLine("Management service was not discovered.");
            return 1;
        }
        var service = services.Services[0];
        stage = "identity characteristic discovery";
        var characteristics = await service.GetCharacteristicsForUuidAsync(
            Guid.Parse("ef5c0001-7c91-4d70-8b32-6e856443f502"), BluetoothCacheMode.Uncached)
            .AsTask().WaitAsync(timeout.Token);
        Console.WriteLine($"Characteristic discovery: {characteristics.Status}; ATT error: {characteristics.ProtocolError}");
        if (characteristics.Status != GattCommunicationStatus.Success || characteristics.Characteristics.Count != 1)
        {
            Console.Error.WriteLine("Identity characteristic was not discovered.");
            return 1;
        }
        characteristics.Characteristics[0].ProtectionLevel = GattProtectionLevel.EncryptionRequired;
        stage = "encrypted identity read";
        Console.WriteLine("Requesting an uncached identity read with EncryptionRequired protection.");
        var read = await characteristics.Characteristics[0].ReadValueAsync(BluetoothCacheMode.Uncached)
            .AsTask().WaitAsync(timeout.Token);
        Console.WriteLine($"Encrypted identity read: {read.Status}; ATT error: {read.ProtocolError}; bytes: {read.Value?.Length}");
        if (read.Status != GattCommunicationStatus.Success || read.Value?.Length != 26)
        {
            Console.Error.WriteLine("Encrypted identity access was not verified.");
            if (read.ProtocolError == 5 && device.DeviceInformation.Pairing.IsPaired && !repair)
            {
                Console.Error.WriteLine("Windows reports paired, but encrypted access was not established.");
                Console.Error.WriteLine("This does not prove a saved bond exists. Inspect OS pairing state before repair.");
            }
            return 1;
        }
        stage = "maintaining encrypted connection";
        using var session = await GattSession.FromDeviceIdAsync(device.BluetoothDeviceId)
            .AsTask().WaitAsync(timeout.Token);
        if (session is null || !session.CanMaintainConnection)
        {
            Console.Error.WriteLine("Windows cannot maintain this GATT connection; Direct hand-off is not ready.");
            return 1;
        }
        session.MaintainConnection = true;
        var interrupted = 0;
        void ReportSessionChange(GattSession sender, GattSessionStatusChangedEventArgs change)
        {
            Console.WriteLine($"GATT session: {change.Status}; Bluetooth error: {change.Error}");
            if (change.Status == GattSessionStatus.Closed || change.Error != BluetoothError.Success)
            {
                Interlocked.Exchange(ref interrupted, 1);
                sender.MaintainConnection = false;
                Console.Error.WriteLine("The maintained link was interrupted; popup-free Direct access is not verified.");
            }
        }
        session.SessionStatusChanged += ReportSessionChange;
        try
        {
            // Holding an existing link avoids deliberately starting another non-bondable pairing exchange.
            var heldRead = await characteristics.Characteristics[0].ReadValueAsync(BluetoothCacheMode.Uncached)
                .AsTask().WaitAsync(timeout.Token);
            if (heldRead.Status != GattCommunicationStatus.Success || heldRead.Value?.Length != 26 ||
                session.SessionStatus != GattSessionStatus.Active || Volatile.Read(ref interrupted) != 0)
            {
                Console.Error.WriteLine($"Maintained encrypted read failed: {heldRead.Status}; " +
                    $"ATT error: {heldRead.ProtocolError}; session: {session.SessionStatus}");
                return 1;
            }
            Console.WriteLine("Encrypted access verified. Windows is maintaining the GATT connection.");
            timeout.CancelAfter(Timeout.InfiniteTimeSpan);
            Console.WriteLine("If no pairing popup remains, connect Direct to the same board now.");
            Console.WriteLine("Keep this helper open while using Direct; verify live uptime and no new popup.");
            Console.WriteLine("Disconnect Direct before pressing Enter to release the helper connection.");
            Console.ReadLine();
            if (session.SessionStatus != GattSessionStatus.Active || Volatile.Read(ref interrupted) != 0)
            {
                Console.Error.WriteLine("The maintained session closed; continued encrypted access was not verified.");
                return 1;
            }
            return 0;
        }
        finally
        {
            session.SessionStatusChanged -= ReportSessionChange;
            session.MaintainConnection = false;
        }
    }
    finally
    {
        foreach (var service in services.Services)
        {
            service.Dispose();
        }
    }
}
catch (OperationCanceledException)
{
    Console.Error.WriteLine($"Timed out or cancelled during {stage}; " +
        (unpairOnly ? "pairing-entry removal was not verified." : "encrypted access was not verified."));
    return 1;
}
