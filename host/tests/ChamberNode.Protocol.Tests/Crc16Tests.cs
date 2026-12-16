namespace ChamberNode.Protocol.Tests;

public class Crc16Tests
{
    public static IEnumerable<object[]> Vectors() => VectorFiles.Crc16();

    [Theory]
    [MemberData(nameof(Vectors))]
    public void MatchesSharedVector(string name, string inputHex, ushort expected)
    {
        Assert.True(expected == Crc16.CcittFalse(VectorFiles.Hex(inputHex)), name);
    }

    [Fact]
    public void CheckValueIs29B1()
    {
        Assert.Equal(0x29B1, Crc16.CcittFalse("123456789"u8));
    }

    [Fact]
    public void SeedAllowsIncrementalComputation()
    {
        byte[] data = "123456789"u8.ToArray();
        ushort partial = Crc16.CcittFalse(data.AsSpan(0, 4));
        Assert.Equal(0x29B1, Crc16.CcittFalse(data.AsSpan(4), partial));
    }
}
