using System.IO.Ports;
using System.Threading.Channels;

namespace ChamberNode.Protocol;

/// <summary>
/// A real serial port (115200 8N1 by default).
/// <para>
/// <c>SerialPort.BaseStream.ReadAsync</c> may ignore its cancellation token on some platforms, which would make the
/// transport's per-attempt timeout never fire and could leave a read outstanding that steals bytes from the next
/// attempt. So no async read is ever issued: a dedicated background thread does blocking <c>SerialPort.Read</c> calls
/// (with a short <c>ReadTimeout</c> so it notices shutdown) and queues the bytes in a channel; <see cref="ReadAsync"/>
/// only awaits that channel with the caller's token. A timed-out attempt therefore leaves nothing outstanding, and
/// bytes that arrive late stay queued in order for the next read.
/// </para>
/// <para>
/// Residual limitation: this class has never been exercised on a real port (the simulator uses
/// <see cref="TcpRfc2217Link"/>), and a blocked synchronous write is not cancellable.
/// </para>
/// </summary>
public sealed class SerialPortLink : IByteLink
{
    private readonly SerialPort _port;
    private readonly Channel<byte[]> _incoming = Channel.CreateUnbounded<byte[]>();
    private readonly CancellationTokenSource _stop = new();
    private byte[] _leftover = [];
    private bool _opened;

    public SerialPortLink(string portName, int baud = 115200)
    {
        _port = new SerialPort(portName, baud, Parity.None, 8, StopBits.One) { ReadTimeout = 100 };
    }

    private void EnsureOpen()
    {
        if (_opened)
        {
            return;
        }
        _port.Open();
        _opened = true;
        _ = Task.Factory.StartNew(ReadLoop, TaskCreationOptions.LongRunning);
    }

    private void ReadLoop()
    {
        var buffer = new byte[256];
        try
        {
            while (!_stop.IsCancellationRequested)
            {
                try
                {
                    int n = _port.Read(buffer, 0, buffer.Length);
                    if (n > 0)
                    {
                        _incoming.Writer.TryWrite(buffer[..n]);
                    }
                }
                catch (TimeoutException)
                {
                    // nothing arrived in 100 ms: loop and check for shutdown
                }
            }
            _incoming.Writer.TryComplete();
        }
        catch (Exception e)
        {
            _incoming.Writer.TryComplete(e);  // surfaces to the next ReadAsync
        }
    }

    public ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        EnsureOpen();
        _port.Write(data.ToArray(), 0, data.Length);
        return ValueTask.CompletedTask;
    }

    public async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct)
    {
        EnsureOpen();
        if (_leftover.Length == 0)
        {
            try
            {
                _leftover = await _incoming.Reader.ReadAsync(ct).ConfigureAwait(false);
            }
            catch (ChannelClosedException e) when (e.InnerException is not null)
            {
                // The read thread faulted (e.g. the device was unplugged): keep the cause.
                throw new IOException($"Serial read failed: {e.InnerException.Message}", e.InnerException);
            }
            catch (ChannelClosedException)
            {
                return 0;  // clean completion: end of stream
            }
        }
        int n = Math.Min(_leftover.Length, buffer.Length);
        _leftover.AsMemory(0, n).CopyTo(buffer);
        _leftover = _leftover[n..];
        return n;
    }

    public ValueTask DisposeAsync()
    {
        _stop.Cancel();
        _port.Dispose();
        return ValueTask.CompletedTask;
    }
}
