using System.Threading.Channels;
using ChamberNode.Protocol;

namespace ChamberNode.Protocol.Tests;

/// <summary>
/// In-memory device that answers like the firmware: one response per request with cmd | 0x80 and
/// payload = [status, data...]; corrupt requests get no answer; a repeat of the last (seq, CRC)
/// gets the cached response without executing again. The command is an echo: data = request payload.
/// </summary>
public sealed class FakeDeviceLink : IByteLink
{
    private readonly FrameParser _parser = new();
    private readonly Channel<byte[]> _toHost = Channel.CreateUnbounded<byte[]>();
    private (byte Seq, ushort Crc, byte[] Wire)? _cache;
    private int _dropResponses;
    private bool _corruptNext;
    private (byte Level, string Text)? _logBefore;
    private byte? _staleSeq;

    public int Executions { get; private set; }
    public int RequestsSeen { get; private set; }
    public List<byte> SeqsSeen { get; } = new();

    public void DropNextResponses(int n) => _dropResponses = n;
    public void CorruptNextResponse() => _corruptNext = true;
    public void InjectLogBeforeNextResponse(byte level, string text) => _logBefore = (level, text);
    public void InjectStaleResponseBeforeNext(byte seq) => _staleSeq = seq;

    /// <summary>Queues raw bytes for the host to read, as if the device had sent them.</summary>
    public void SendRaw(byte[] bytes) => _toHost.Writer.TryWrite(bytes);

    public ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct)
    {
        foreach (Frame request in _parser.Push(data.Span))
        {
            RequestsSeen++;
            SeqsSeen.Add(request.Seq);
            Handle(request);
        }
        return ValueTask.CompletedTask;
    }

    private void Handle(Frame request)
    {
        ushort crc = RequestCrc(request);
        byte[] wire;
        if (_cache is { } c && c.Seq == request.Seq && c.Crc == crc)
        {
            wire = c.Wire;  // duplicate: replay, do not execute
        }
        else
        {
            Executions++;
            byte[] payload = [0, .. request.Payload];
            wire = FrameCodec.Encode(new Frame(request.Seq, (byte)(request.Cmd | Commands.ResponseFlag), payload));
            _cache = (request.Seq, crc, wire);
        }

        if (_logBefore is { } log)
        {
            _logBefore = null;
            byte[] text = System.Text.Encoding.UTF8.GetBytes(log.Text);
            _toHost.Writer.TryWrite(FrameCodec.Encode(new Frame(0, Commands.Log, [log.Level, .. text])));
        }
        if (_staleSeq is { } stale)
        {
            _staleSeq = null;
            _toHost.Writer.TryWrite(FrameCodec.Encode(new Frame(stale, (byte)(request.Cmd | Commands.ResponseFlag), [0, 0xEE])));
        }
        if (_dropResponses > 0)
        {
            _dropResponses--;
            return;
        }
        if (_corruptNext)
        {
            _corruptNext = false;
            wire = (byte[])wire.Clone();
            wire[3] ^= 0x80;  // inside the body; the CRC (or COBS framing) no longer holds
            if (wire[3] == 0)
            {
                wire[3] = 0x7F;
            }
        }
        _toHost.Writer.TryWrite(wire);
    }

    private static ushort RequestCrc(Frame f)
    {
        byte[] raw = [f.Seq, f.Cmd, (byte)f.Payload.Length, (byte)(f.Payload.Length >> 8), .. f.Payload];
        return Crc16.CcittFalse(raw);
    }

    public async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct)
    {
        byte[] chunk = await _toHost.Reader.ReadAsync(ct);
        int n = Math.Min(chunk.Length, buffer.Length);
        chunk.AsMemory(0, n).CopyTo(buffer);
        if (n < chunk.Length)
        {
            // Not expected with the transport's buffer size; keep the rest for the next read.
            throw new InvalidOperationException("test read buffer too small");
        }
        return n;
    }

    public ValueTask DisposeAsync() => ValueTask.CompletedTask;
}
