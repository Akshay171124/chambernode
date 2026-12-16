namespace ChamberNode.Protocol;

/// <summary>Counts of received frames and each kind of drop. Mirrors the firmware's ParserCounters.</summary>
public sealed class ParserCounters
{
    public uint FramesOk { get; internal set; }
    public uint CobsErrors { get; internal set; }
    public uint CrcErrors { get; internal set; }
    public uint LengthErrors { get; internal set; }
    public uint Overflows { get; internal set; }
}

/// <summary>
/// Stream parser: feed it received bytes in any chunking and it returns the frames
/// that completed. Corrupt frames are dropped and counted, never reported upward.
/// Behaves exactly like the firmware's cn::FrameParser.
/// </summary>
public sealed class FrameParser
{
    /// <summary>Longest COBS body accepted: cobsMaxEncodedSize(262) = 264 (the delimiter is not stored).</summary>
    private const int MaxEncodedBody = 264;

    private readonly byte[] _buffer = new byte[MaxEncodedBody];
    private int _length;
    private bool _discarding;

    public ParserCounters Counters { get; } = new();

    public IReadOnlyList<Frame> Push(ReadOnlySpan<byte> bytes)
    {
        var frames = new List<Frame>();
        foreach (byte b in bytes)
        {
            if (_discarding)
            {
                // After an overflow, ignore everything up to the next delimiter.
                if (b == 0x00)
                {
                    _discarding = false;
                }
                continue;
            }

            if (b == 0x00)
            {
                if (_length == 0)
                {
                    continue;  // leading or repeated delimiter: ignore, not an error
                }
                Frame? frame = FinishFrame();
                _length = 0;
                if (frame is not null)
                {
                    frames.Add(frame);
                }
                continue;
            }

            if (_length >= MaxEncodedBody)
            {
                Counters.Overflows++;
                _length = 0;
                _discarding = true;
                continue;
            }
            _buffer[_length++] = b;
        }
        return frames;
    }

    private Frame? FinishFrame()
    {
        // The firmware decodes into a 262-byte buffer, so a longer result is a COBS error there too.
        if (!Cobs.TryDecode(_buffer.AsSpan(0, _length), out byte[] decoded) || decoded.Length > FrameCodec.MaxDecodedFrame)
        {
            Counters.CobsErrors++;
            return null;
        }

        switch (FrameCodec.TryDecode(decoded, out Frame? frame))
        {
            case FrameError.Ok:
                Counters.FramesOk++;
                return frame;
            case FrameError.TooShort:
            case FrameError.LengthMismatch:
                Counters.LengthErrors++;
                return null;
            default:
                Counters.CrcErrors++;
                return null;
        }
    }
}
