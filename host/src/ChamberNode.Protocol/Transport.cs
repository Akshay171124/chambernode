using System.Text;

namespace ChamberNode.Protocol;

/// <param name="Timeout">How long to wait for the response to each attempt.</param>
/// <param name="MaxAttempts">Total attempts, including the first.</param>
/// <param name="InitialSeq">Sequence number of the first command; random when null.</param>
public sealed record TransportOptions(TimeSpan Timeout, int MaxAttempts, byte? InitialSeq)
{
    public TransportOptions() : this(TimeSpan.FromMilliseconds(500), 3, null) { }
}

/// <param name="Attempts">The attempt (1-based) that got the answer.</param>
public sealed record Response(byte Seq, byte Cmd, byte Status, byte[] Data, int Attempts)
{
    public bool IsAck => Status == 0;
}

public sealed class TransportTimeoutException : Exception
{
    public TransportTimeoutException(byte seq, byte cmd, int attempts, TimeSpan timeout)
        : base($"No response to command 0x{cmd:X2} (seq {seq}) after {attempts} attempt(s) of {timeout.TotalMilliseconds:F0} ms each.")
    {
        Attempts = attempts;
    }

    public int Attempts { get; }
}

/// <summary>
/// Stop-and-wait request/response over an <see cref="IByteLink"/>: one command in flight at a time.
/// A retry resends the identical frame (same seq, so the same CRC), which lets the firmware recognise
/// a duplicate and replay its cached answer instead of executing the command twice.
/// A response is accepted only if its seq and cmd (request cmd | 0x80) both match the request;
/// log frames and anything else that arrives meanwhile are never mistaken for the answer.
/// </summary>
public sealed class Transport
{
    private readonly IByteLink _link;
    private readonly TransportOptions _options;
    private readonly FrameParser _parser = new();
    private readonly Queue<Frame> _pending = new();
    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly byte[] _readBuffer = new byte[512];
    private byte _nextSeq;

    public Transport(IByteLink link, TransportOptions? options = null)
    {
        _link = link;
        _options = options ?? new TransportOptions();
        if (_options.MaxAttempts < 1)
        {
            throw new ArgumentOutOfRangeException(nameof(options), "MaxAttempts must be at least 1.");
        }
        _nextSeq = _options.InitialSeq ?? (byte)Random.Shared.Next(256);
    }

    /// <summary>Raised with (level, text) for each unsolicited log frame: level 0 Info, 1 Warn, 2 Error.</summary>
    public event Action<byte, string>? LogReceived;

    public ParserCounters Counters => _parser.Counters;

    public async Task<Response> SendAsync(byte cmd, ReadOnlyMemory<byte> payload, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            byte seq = _nextSeq++;
            byte[] wire = FrameCodec.Encode(new Frame(seq, cmd, payload.ToArray()));
            byte expectedCmd = (byte)(cmd | Commands.ResponseFlag);

            for (int attempt = 1; attempt <= _options.MaxAttempts; attempt++)
            {
                await _link.WriteAsync(wire, ct).ConfigureAwait(false);
                Frame? answer = await WaitForAsync(f => f.Seq == seq && f.Cmd == expectedCmd && f.Payload.Length >= 1,
                                                   _options.Timeout, ct).ConfigureAwait(false);
                if (answer is not null)
                {
                    return new Response(seq, cmd, answer.Payload[0], answer.Payload[1..], attempt);
                }
            }
            throw new TransportTimeoutException(seq, cmd, _options.MaxAttempts, _options.Timeout);
        }
        finally
        {
            _gate.Release();
        }
    }

    /// <summary>Receives frames without sending anything, so log frames are raised, for the given time.</summary>
    public async Task ListenAsync(TimeSpan duration, CancellationToken ct = default)
    {
        await _gate.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            await WaitForAsync(_ => false, duration, ct).ConfigureAwait(false);
        }
        finally
        {
            _gate.Release();
        }
    }

    /// <summary>
    /// Reads until a frame satisfies <paramref name="isMatch"/> (returned) or the time is up (null).
    /// Log frames are raised the moment they are parsed; every other non-matching frame is dropped.
    /// </summary>
    private async Task<Frame?> WaitForAsync(Func<Frame, bool> isMatch, TimeSpan timeout, CancellationToken ct)
    {
        using var timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeoutCts.CancelAfter(timeout);
        try
        {
            while (true)
            {
                // Non-log frames left over from the previous read come first, so none is lost when a match ends a batch early.
                while (_pending.Count > 0)
                {
                    Frame frame = _pending.Dequeue();
                    if (isMatch(frame))
                    {
                        return frame;
                    }
                    // else: stale seq, other cmd - ignore and keep waiting
                }

                int n = await _link.ReadAsync(_readBuffer, timeoutCts.Token).ConfigureAwait(false);
                if (n == 0)
                {
                    throw new IOException("The link was closed by the other side.");
                }
                foreach (Frame frame in _parser.Push(_readBuffer.AsSpan(0, n)))
                {
                    if (frame.Cmd == Commands.Log)
                    {
                        RaiseLog(frame);  // raised as soon as received, so a log in the same read as the last response is not lost
                    }
                    else
                    {
                        _pending.Enqueue(frame);
                    }
                }
            }
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            return null;  // this attempt timed out
        }
    }

    private void RaiseLog(Frame frame)
    {
        if (frame.Payload.Length < 1)
        {
            return;
        }
        LogReceived?.Invoke(frame.Payload[0], Encoding.UTF8.GetString(frame.Payload, 1, frame.Payload.Length - 1));
    }
}
