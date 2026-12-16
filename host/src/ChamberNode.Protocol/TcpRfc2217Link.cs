using System.Net.Sockets;

namespace ChamberNode.Protocol;

/// <summary>
/// The simulator's serial port, exposed as a TCP socket (RFC 2217). Connects on first use.
/// Writes are telnet-escaped and reads are unescaped.
/// </summary>
public sealed class TcpRfc2217Link : IByteLink
{
    private readonly string _host;
    private readonly int _port;
    private readonly TcpClient _client = new() { NoDelay = true };
    private readonly Rfc2217Codec _codec = new();
    private NetworkStream? _stream;

    public TcpRfc2217Link(string host, int port)
    {
        _host = host;
        _port = port;
    }

    private async ValueTask<NetworkStream> StreamAsync(CancellationToken ct)
    {
        if (_stream is null)
        {
            await _client.ConnectAsync(_host, _port, ct).ConfigureAwait(false);
            _stream = _client.GetStream();
        }
        return _stream;
    }

    public async ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct)
    {
        NetworkStream stream = await StreamAsync(ct).ConfigureAwait(false);
        await stream.WriteAsync(Rfc2217Codec.Escape(data.Span), ct).ConfigureAwait(false);
    }

    public async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct)
    {
        NetworkStream stream = await StreamAsync(ct).ConfigureAwait(false);
        var raw = new byte[buffer.Length];
        while (true)
        {
            int n = await stream.ReadAsync(raw, ct).ConfigureAwait(false);
            if (n == 0)
            {
                return 0;
            }
            int data = _codec.Unescape(raw.AsSpan(0, n), buffer.Span);
            if (data > 0)
            {
                return data;  // a read that held only negotiation bytes yields no data: read again
            }
        }
    }

    public ValueTask DisposeAsync()
    {
        _client.Dispose();
        return ValueTask.CompletedTask;
    }
}
