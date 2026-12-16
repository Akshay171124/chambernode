namespace ChamberNode.Protocol.Tests;

public class CobsTests
{
    public static IEnumerable<object[]> Vectors() => VectorFiles.Cobs();

    [Theory]
    [MemberData(nameof(Vectors))]
    public void EncodeMatchesSharedVector(string name, string decodedHex, string encodedHex)
    {
        Assert.True(Convert.FromHexString(encodedHex).AsSpan().SequenceEqual(Cobs.Encode(VectorFiles.Hex(decodedHex))), name);
    }

    [Theory]
    [MemberData(nameof(Vectors))]
    public void DecodeMatchesSharedVector(string name, string decodedHex, string encodedHex)
    {
        Assert.True(Cobs.TryDecode(VectorFiles.Hex(encodedHex), out byte[] decoded), name);
        Assert.True(VectorFiles.Hex(decodedHex).AsSpan().SequenceEqual(decoded), name);
    }

    [Fact]
    public void EmptyInputEncodesToSingleOne()
    {
        Assert.Equal(new byte[] { 0x01 }, Cobs.Encode([]));
    }

    [Fact]
    public void Canonical254RunHasNoTrailingBlock()
    {
        byte[] input = Enumerable.Range(1, 254).Select(i => (byte)i).ToArray();
        byte[] enc = Cobs.Encode(input);
        Assert.Equal(255, enc.Length);
        Assert.Equal(0xFF, enc[0]);
    }

    [Fact]
    public void DecoderAcceptsNonCanonicalTrailingBlock()
    {
        byte[] enc = [.. new byte[] { 0xFF }, .. Enumerable.Range(1, 254).Select(i => (byte)i), 0x01];
        Assert.True(Cobs.TryDecode(enc, out byte[] dec));
        Assert.Equal(254, dec.Length);
    }

    [Fact]
    public void DecodeRejectsZeroInInput()
    {
        Assert.False(Cobs.TryDecode([0x02, 0x00], out _));
        Assert.False(Cobs.TryDecode([0x00], out _));
    }

    [Fact]
    public void DecodeRejectsTruncationAndEmpty()
    {
        Assert.False(Cobs.TryDecode([0x05, 0x11, 0x22], out _));
        Assert.False(Cobs.TryDecode([], out _));
    }
}
