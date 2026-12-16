namespace ChamberNode.Protocol;

public enum FrameError
{
    Ok,
    TooShort,
    LengthMismatch,
    CrcMismatch,
}

/// <summary>
/// Frame layout before COBS, all multi-byte fields little-endian:
/// seq u8 | cmd u8 | len u16 | payload[len] | crc16 u16. The CRC covers seq..payload.
/// On the wire the COBS bytes are followed by a single 0x00 delimiter.
/// </summary>
public static class FrameCodec
{
    public const int MaxPayload = 256;
    public const int HeaderSize = 4;
    public const int CrcSize = 2;
    public const int MaxDecodedFrame = HeaderSize + MaxPayload + CrcSize;  // 262

    /// <summary>Returns the COBS-encoded frame followed by the 0x00 delimiter.</summary>
    /// <exception cref="ArgumentException">The payload is longer than <see cref="MaxPayload"/>.</exception>
    public static byte[] Encode(Frame frame)
    {
        ArgumentNullException.ThrowIfNull(frame);
        int len = frame.Payload.Length;
        if (len > MaxPayload)
        {
            throw new ArgumentException($"Payload is {len} bytes; the maximum is {MaxPayload}.", nameof(frame));
        }

        var raw = new byte[HeaderSize + len + CrcSize];
        raw[0] = frame.Seq;
        raw[1] = frame.Cmd;
        raw[2] = (byte)(len & 0xFF);
        raw[3] = (byte)(len >> 8);
        frame.Payload.CopyTo(raw, HeaderSize);
        ushort crc = Crc16.CcittFalse(raw.AsSpan(0, HeaderSize + len));
        raw[HeaderSize + len] = (byte)(crc & 0xFF);
        raw[HeaderSize + len + 1] = (byte)(crc >> 8);

        byte[] encoded = Cobs.Encode(raw);
        var wire = new byte[encoded.Length + 1];
        encoded.CopyTo(wire, 0);  // last byte stays 0x00: the delimiter
        return wire;
    }

    /// <summary>Parses a COBS-decoded frame. The length is checked before the CRC.</summary>
    public static FrameError TryDecode(ReadOnlySpan<byte> decoded, out Frame? frame)
    {
        frame = null;
        if (decoded.Length < HeaderSize + CrcSize)
        {
            return FrameError.TooShort;
        }

        int len = decoded[2] | (decoded[3] << 8);
        if (len > MaxPayload || len != decoded.Length - (HeaderSize + CrcSize))
        {
            return FrameError.LengthMismatch;
        }

        int body = HeaderSize + len;
        int received = decoded[body] | (decoded[body + 1] << 8);
        if (Crc16.CcittFalse(decoded[..body]) != received)
        {
            return FrameError.CrcMismatch;
        }

        frame = new Frame(decoded[0], decoded[1], decoded.Slice(HeaderSize, len).ToArray());
        return FrameError.Ok;
    }
}
