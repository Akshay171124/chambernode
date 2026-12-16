using System.IO.Ports;

namespace ChamberNode.Protocol;

/// <summary>A real serial port (115200 8N1 by default). Not exercised by the simulator.</summary>
public sealed class SerialPortLink : IByteLink
{
    private readonly SerialPort _port;
    private bool _opened;

    public SerialPortLink(string portName, int baud = 115200)
    {
        _port = new SerialPort(portName, baud, Parity.None, 8, StopBits.One);
    }

    private Stream Open()
    {
        if (!_opened)
        {
            _port.Open();
            _opened = true;
        }
        return _port.BaseStream;
    }

    public ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct) =>
        Open().WriteAsync(data, ct);

    public ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct) =>
        Open().ReadAsync(buffer, ct);

    public ValueTask DisposeAsync()
    {
        _port.Dispose();
        return ValueTask.CompletedTask;
    }
}
