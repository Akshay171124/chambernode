namespace ChamberNode.Protocol;

/// <summary>
/// A bidirectional byte pipe to the device. The transport above it neither knows nor cares whether
/// the bytes travel over a TCP socket to the simulator or over a real serial port.
/// </summary>
public interface IByteLink : IAsyncDisposable
{
    ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct);

    /// <summary>Reads at least one byte, or returns 0 when the link is closed.</summary>
    ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct);
}
