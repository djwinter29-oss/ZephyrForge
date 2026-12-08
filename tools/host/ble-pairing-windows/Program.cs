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
if (args.Length != 1 || args[0].Length != 12 ||
    !ulong.TryParse(args[0], NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out var address))
{
    Console.Error.WriteLine("Usage: dotnet run --project tools/host/ble-pairing-windows -- BLUETOOTH_ADDRESS");
    Console.Error.WriteLine("Use 12 hexadecimal digits without separators, from chrome://bluetooth-internals.");
    return 1;
}

Console.WriteLine("Close Direct's Bluetooth connection and any old Windows pairing window first.");
Console.WriteLine("This test pairs only the selected device and reads its encrypted identity.");
Console.WriteLine("It does not need a Control key, write settings, or unlock management.");
Console.Write("Authorize confirm-only pairing for this device? Type yes: ");
if (Console.ReadLine() != "yes")
{
    Console.Error.WriteLine("Pairing not authorized; no device operation was started.");
    return 1;
}

using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
var stage = "opening device";
try
{
    using var device = await BluetoothLEDevice.FromBluetoothAddressAsync(address).AsTask(timeout.Token);
    if (device is null)
    {
        Console.Error.WriteLine("Device is not in Windows' discovery cache. Scan in Chrome first, then close its connection.");
        return 1;
    }
    Console.WriteLine($"Device: {device.Name}");
    var pairing = device.DeviceInformation.Pairing.Custom;
    void AcceptSelectedDevice(DeviceInformationCustomPairing sender, DevicePairingRequestedEventArgs request)
    {
        Console.WriteLine($"Native pairing request: {request.PairingKind}");
        if (request.PairingKind == DevicePairingKinds.ConfirmOnly)
        {
            request.Accept();
        }
    }
    stage = "native confirm-only pairing";
    pairing.PairingRequested += AcceptSelectedDevice;
    try
    {
        var paired = await pairing.PairAsync(DevicePairingKinds.ConfirmOnly,
            DevicePairingProtectionLevel.Encryption).AsTask(timeout.Token);
        Console.WriteLine($"Native pairing result: {paired.Status}; protection: {paired.ProtectionLevelUsed}");
        // Non-bondable encryption can succeed without a persistent Windows pairing record.
        // Verify access to the encrypted characteristic instead of treating a pairing result as success.
    }
    finally
    {
        pairing.PairingRequested -= AcceptSelectedDevice;
    }
    stage = "management service discovery";
    var services = await device.GetGattServicesForUuidAsync(
        Guid.Parse("ef5c0000-7c91-4d70-8b32-6e856443f502"), BluetoothCacheMode.Uncached).AsTask(timeout.Token);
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
            Guid.Parse("ef5c0001-7c91-4d70-8b32-6e856443f502"), BluetoothCacheMode.Uncached).AsTask(timeout.Token);
        Console.WriteLine($"Characteristic discovery: {characteristics.Status}; ATT error: {characteristics.ProtocolError}");
        if (characteristics.Status != GattCommunicationStatus.Success || characteristics.Characteristics.Count != 1)
        {
            Console.Error.WriteLine("Identity characteristic was not discovered.");
            return 1;
        }
        stage = "encrypted identity read";
        var read = await characteristics.Characteristics[0].ReadValueAsync(BluetoothCacheMode.Uncached)
            .AsTask(timeout.Token);
        Console.WriteLine($"Encrypted identity read: {read.Status}; ATT error: {read.ProtocolError}; bytes: {read.Value?.Length}");
        if (read.Status != GattCommunicationStatus.Success || read.Value?.Length != 26)
        {
            Console.Error.WriteLine("Encrypted identity access was not verified.");
            return 1;
        }
        Console.WriteLine("Encrypted access verified. Observe whether Windows left a pairing popup open.");
        Console.WriteLine("Press Enter to release this diagnostic connection. Non-bondable pairing is not saved.");
        Console.ReadLine();
        return 0;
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
    Console.Error.WriteLine($"Timed out or cancelled during {stage}; encrypted access was not verified.");
    return 1;
}
