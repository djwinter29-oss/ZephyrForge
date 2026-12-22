// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Ji Dong

using System.Buffers.Binary;
using HidSharp;
using Xunit;

namespace ZephyrForge.Tests;

public sealed class NativeReconnectTests
{
    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void FeatureReadsNormalizeNativePrefixAndMaximumBufferPadding(bool linuxFeaturePrefix)
    {
        var device = new Device
        {
            FeatureReportLength = HidProtocol.ControlFeatureSize + 16,
            LinuxFeaturePrefix = linuxFeaturePrefix,
        };
        using var client = new ZephyrForgeHid(device, linuxFeaturePrefix);
        Assert.Equal(HidProtocol.ParseIdentityReport(IdentityReport()), client.ReadInfo());
        Assert.Equal(new byte[] { 12, 11, 13, 14, 15, 10 }, client.ReadConfiguration().StorageGpios);
        var length = device.FeatureReportLength + (linuxFeaturePrefix ? 1 : 0);
        Assert.Equal(new[] { length, length }, device.Stream.FeatureReadLengths);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void FeatureReadsRejectNonzeroPadding(bool linuxFeaturePrefix)
    {
        var device = new Device { LinuxFeaturePrefix = linuxFeaturePrefix };
        device.Stream.BadFeaturePadding = true;
        Assert.Throws<InvalidDataException>(() => new ZephyrForgeHid(device, linuxFeaturePrefix));
        Assert.Equal(1, device.Stream.Closes);
    }

    [Fact]
    public void MaximumSizedInputBufferPreservesTelemetryAndRejectsBadPadding()
    {
        var device = new Device();
        using var client = new ZephyrForgeHid(device);
        var report = new byte[HidProtocol.StoragePayloadSize + 1];
        report[0] = HidProtocol.TelemetryReportId;
        report[1] = 1;
        BinaryPrimitives.WriteUInt32LittleEndian(report.AsSpan(17), 240000000);
        device.Stream.Input = report;
        Assert.Equal(240000000u, client.ReadInputReport()!.Runtime!.SystemClockHz);
        report[^1] = 1;
        Assert.Throws<InvalidDataException>(() => client.ReadInputReport());
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void NativeFeatureControlUsesFullReportAndCorrelatesTheResult(bool linuxFeaturePrefix)
    {
        var device = new Device { LinuxFeaturePrefix = linuxFeaturePrefix };
        device.Stream.DetachOnWrite = false;
        using var client = new ZephyrForgeHid(device, linuxFeaturePrefix);
        client.Reboot();
        Assert.Equal(HidProtocol.ControlFeatureSize, device.Stream.LastWrite!.Length);
        Assert.Equal(new byte[] { HidProtocol.ControlReportId, 2, 1, (byte)Opcode.Reboot, 1 },
            device.Stream.LastWrite[..5]);
        Assert.False(client.CommandOutcomeUncertain);
    }

    [Fact]
    public void WindowsSizedBenchmarkInputAndCommandWork()
    {
        var device = new Device { LinuxFeaturePrefix = false };
        device.Stream.DetachOnWrite = false;
        device.Stream.Identity = () =>
        {
            var report = IdentityReport();
            report[18] |= HidProtocol.CapabilitySelfTest;
            return report;
        };
        using var client = new ZephyrForgeHid(device, false);
        client.Benchmark(true, 32);
        Assert.Equal(new byte[] { HidProtocol.ControlReportId, 2, 1, (byte)Opcode.SelfTest, 0, 1, 32, 0, 0, 0 },
            device.Stream.LastWrite![..10]);
        var input = new byte[HidProtocol.StoragePayloadSize + 1];
        input[0] = HidProtocol.BenchmarkReportId;
        input[1] = 1; input[2] = 9; input[3] = 3; input[4] = 3;
        BinaryPrimitives.WriteUInt32LittleEndian(input.AsSpan(5), 1048576);
        BinaryPrimitives.WriteUInt32LittleEndian(input.AsSpan(9), 524288);
        BinaryPrimitives.WriteUInt32LittleEndian(input.AsSpan(17), 500);
        device.Stream.Input = input;
        Assert.Equal(25, client.ReadInputReport()!.SelfTest!.ProgressPercent);
        input[^1] = 1;
        Assert.Throws<InvalidDataException>(() => client.ReadInputReport());
    }

    [Fact]
    public void LegacySettingsHealthFlagDoesNotTriggerAFeatureRead()
    {
        var device = new Device();
        device.Stream.Identity = () =>
        {
            var report = IdentityReport();
            report[17] = 2;
            return report;
        };
        using var client = new ZephyrForgeHid(device);
        client.ReadInfo();
        Assert.Single(device.Stream.FeatureReadLengths);
    }

    [Theory]
    [InlineData("read-timeout")]
    [InlineData("write-timeout")]
    [InlineData("input-size")]
    [InlineData("feature-size")]
    [InlineData("read")]
    [InlineData("bug")]
    public void InitialSetupFailureClosesTheOpenedStream(string failure)
    {
        var device = new Device { SetupFailure = failure };
        if (failure is "read" or "bug") device.Stream.Identity = () => FailureReport(failure);
        if (failure == "bug") Assert.Throws<ArgumentException>(() => new ZephyrForgeHid(device));
        else Assert.Throws<IOException>(() => new ZephyrForgeHid(device));
        Assert.Equal(1, device.Opens);
        Assert.Equal(1, device.Stream.Closes);
    }

    [Theory]
    [InlineData("read-timeout")]
    [InlineData("write-timeout")]
    [InlineData("input-size")]
    [InlineData("feature-size")]
    [InlineData("read")]
    [InlineData("bug")]
    public async Task InitialSetupAndCloseFailureStopsTheMonitorWithoutOpeningAgain(string failure)
    {
        var device = new Device { SetupFailure = failure };
        if (failure is "read" or "bug") device.Stream.Identity = () => FailureReport(failure);
        device.Stream.CloseError = new IOException("initial close failed");
        var monitor = new DeviceMonitor(() => new ZephyrForgeHid(device));
        try
        {
            monitor.Start();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(4));
            while (monitor.Snapshot.Error?.Contains("cleanup failed") != true)
                await Task.Delay(10, timeout.Token);
            Assert.False(monitor.Snapshot.Connected);
            Assert.Throws<BoardStateException>(() => monitor.ResyncCommand(true));
            var shutdown = await Assert.ThrowsAsync<IOException>(() => monitor.DisposeAsync().AsTask());
            var failedOpen = Assert.IsType<HidOpenCleanupException>(shutdown.InnerException);
            var causes = Assert.IsType<AggregateException>(failedOpen.InnerException);
            Assert.Equal(2, causes.InnerExceptions.Count);
            Assert.Equal("initial close failed", causes.InnerExceptions[1].Message);
            Assert.Throws<IOException>(() => failedOpen.Client.Dispose());
            Assert.Equal(1, device.Opens);
            Assert.Equal(1, device.Stream.Closes);
        }
        finally { await Assert.ThrowsAsync<IOException>(() => monitor.DisposeAsync().AsTask()); }
    }

    private static byte[] FailureReport(string failure)
    {
        if (failure == "read") throw new IOException("identity unavailable");
        if (failure == "bug") throw new ArgumentException("identity bug");
        var report = IdentityReport();
        return report;
    }

    private static byte[] IdentityReport()
    {
        var report = new byte[HidProtocol.IdentityFeatureSize];
        report[0] = HidProtocol.IdentityReportId;
        report[1] = 1;
        BinaryPrimitives.WriteUInt16LittleEndian(report.AsSpan(2), HidProtocol.FamilyId);
        for (var index = 0; index < 8; index++) report[index + 4] = (byte)index;
        report[15] = HidProtocol.McuEsp32S3;
        report[16] = HidProtocol.BoardEsp32S3DevKitC1;
        report[18] = 0x96;
        BinaryPrimitives.WriteUInt32LittleEndian(report.AsSpan(19), 524288);
        return report;
    }

    /// <summary>A device whose real HidSharp Open path returns a controlled native-stream substitute.</summary>
    private sealed class Device : HidDevice
    {
        public NativeStream Stream { get; }
        public string? SetupFailure { get; init; }
        public Exception? OpenError { get; set; }
        public int Opens { get; private set; }
        public int FeatureReportLength { get; init; } = HidProtocol.ControlFeatureSize;
        public bool LinuxFeaturePrefix { get; init; } = OperatingSystem.IsLinux();
        public Device() => Stream = new(this);
        public override int ProductID => HidProtocol.ProductId;
        public override int VendorID => HidProtocol.VendorId;
        public override int ReleaseNumberBcd => 0;
        public override string DevicePath => "/fake/hid";
        public override string GetFileSystemName() => DevicePath;
        public override int GetMaxInputReportLength() => SetupFailure == "input-size"
            ? throw new IOException("input size unavailable") : HidProtocol.StoragePayloadSize + 1;
        public override int GetMaxOutputReportLength() => 0;
        public override int GetMaxFeatureReportLength() => SetupFailure == "feature-size"
            ? throw new IOException("feature size unavailable") : FeatureReportLength;
        protected override DeviceStream OpenDeviceDirectly(OpenConfiguration configuration)
        {
            Opens++;
            if (OpenError is not null) throw OpenError;
            return Stream;
        }
    }

    /// <summary>Counts native writes and closes, including failed closes that must not be retried.</summary>
    private sealed class NativeStream(Device device) : HidStream(device)
    {
        public Func<byte[]> Identity { get; set; } = IdentityReport;
        public byte[]? Input { get; set; }
        public Exception? CloseError { get; set; }
        public bool DetachOnWrite { get; set; } = true;
        public bool BadFeaturePadding { get; set; }
        public byte[]? LastWrite { get; private set; }
        public int Writes { get; private set; }
        public int Closes { get; private set; }
        public List<int> FeatureReadLengths { get; } = [];
        public override int ReadTimeout
        {
            get;
            set
            {
                if (device.SetupFailure == "read-timeout") throw new IOException("read timeout unavailable");
                field = value;
            }
        }
        public override int WriteTimeout
        {
            get;
            set
            {
                if (device.SetupFailure == "write-timeout") throw new IOException("write timeout unavailable");
                field = value;
            }
        }
        public override void GetFeature(byte[] buffer, int offset, int count)
        {
            var prefix = device.LinuxFeaturePrefix ? 1 : 0;
            if (count != device.GetMaxFeatureReportLength() + prefix)
                throw new IOException("Feature buffer must include native prefix and device maximum report size");
            FeatureReadLengths.Add(count);
            byte[] report;
            if (buffer[offset] == HidProtocol.IdentityReportId) report = Identity();
            else if (buffer[offset] == HidProtocol.ConfigurationReportId)
                report = ProtocolTests.ConfigurationReport();
            else
            {
                report = new byte[HidProtocol.ControlFeatureSize];
                report[0] = HidProtocol.ControlReportId;
                report[1] = 2;
                report[2] = LastWrite?[2] ?? 1;
                report[3] = LastWrite?[3] ?? (byte)Opcode.SaveSettings;
                report[4] = (byte)ControlStatus.Completed;
                if (report[3] == (byte)Opcode.SaveSettings) report[6] = 240;
            }
            report.CopyTo(buffer, offset + prefix);
            if (BadFeaturePadding) buffer[offset + count - 1] = 1;
        }
        public override void SetFeature(byte[] buffer, int offset, int count)
        {
            Writes++;
            if (DetachOnWrite) throw new IOException("detached after SET");
            LastWrite = buffer.AsSpan(offset, count).ToArray();
        }
        public override int Read(byte[] buffer, int offset, int count)
        {
            if (Input is null) return 0;
            Input.CopyTo(buffer, offset);
            return Input.Length;
        }
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
        protected override void Dispose(bool disposing)
        {
            if (!disposing) return;
            Closes++;
            if (CloseError is not null) throw CloseError;
            base.Dispose(disposing);
        }
    }
}
