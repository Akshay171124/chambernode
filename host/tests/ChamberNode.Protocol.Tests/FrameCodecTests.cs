namespace ChamberNode.Protocol.Tests;

public class FrameCodecTests
{
    public static IEnumerable<object[]> Vectors() => VectorFiles.Frames();

    [Theory]
    [MemberData(nameof(Vectors))]
    public void EncodeMatchesSharedVector(string name, byte seq, byte cmd, string payloadHex, string wireHex)
    {
        byte[] wire = FrameCodec.Encode(new Frame(seq, cmd, VectorFiles.Hex(payloadHex)));
        Assert.True(Convert.FromHexString(wireHex).AsSpan().SequenceEqual(wire), name);
    }

    [Theory]
    [MemberData(nameof(Vectors))]
    public void DecodeMatchesSharedVector(string name, byte seq, byte cmd, string payloadHex, string wireHex)
    {
        byte[] wire = VectorFiles.Hex(wireHex);
        Assert.Equal(0x00, wire[^1]);
        Assert.True(Cobs.TryDecode(wire.AsSpan(0, wire.Length - 1), out byte[] decoded), name);
        Assert.Equal(FrameError.Ok, FrameCodec.TryDecode(decoded, out Frame? frame));
        Assert.NotNull(frame);
        Assert.Equal(seq, frame.Seq);
        Assert.Equal(cmd, frame.Cmd);
        Assert.True(VectorFiles.Hex(payloadHex).AsSpan().SequenceEqual(frame.Payload), name);
    }

    [Fact]
    public void Encode_Rejects257BytePayload()
    {
        Assert.Throws<ArgumentException>(() => FrameCodec.Encode(new Frame(0, 1, new byte[257])));
    }

    [Fact]
    public void Encode_Accepts256BytePayload()
    {
        Assert.Equal(0x00, FrameCodec.Encode(new Frame(0, 1, new byte[256]))[^1]);
    }

    [Fact]
    public void Decode_TooShort()
    {
        Assert.Equal(FrameError.TooShort, FrameCodec.TryDecode(new byte[5], out Frame? f));
        Assert.Null(f);
    }

    [Fact]
    public void Decode_LengthMismatch()
    {
        // header says len=1 but there is no payload byte.
        Assert.Equal(FrameError.LengthMismatch, FrameCodec.TryDecode([0, 1, 1, 0, 0, 0], out _));
    }

    [Fact]
    public void Decode_LengthOver256IsLengthMismatchEvenIfSizeAgrees()
    {
        byte[] d = new byte[4 + 257 + 2];
        d[2] = 0x01;
        d[3] = 0x01;  // len = 257
        Assert.Equal(FrameError.LengthMismatch, FrameCodec.TryDecode(d, out _));
    }

    [Fact]
    public void Decode_LengthIsCheckedBeforeCrc()
    {
        // Wrong length AND wrong CRC: must report the length error.
        Assert.Equal(FrameError.LengthMismatch, FrameCodec.TryDecode([0, 1, 2, 0, 9, 9], out _));
    }

    [Fact]
    public void Decode_CrcMismatch()
    {
        Assert.Equal(FrameError.CrcMismatch, FrameCodec.TryDecode([0, 1, 0, 0, 0, 0], out _));
    }
}
