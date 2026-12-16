namespace ChamberNode.Protocol;

/// <summary>
/// CRC-16/CCITT-FALSE, catalogued by RevEng as CRC-16/IBM-3740:
/// width 16, poly 0x1021, init 0xFFFF, no input/output reflection, xorout 0x0000.
/// Check value for ASCII "123456789" is 0x29B1.
/// </summary>
public static class Crc16
{
    private const ushort Polynomial = 0x1021;

    private static readonly ushort[] Table = BuildTable();

    private static ushort[] BuildTable()
    {
        var table = new ushort[256];
        for (int i = 0; i < 256; i++)
        {
            int crc = i << 8;
            for (int bit = 0; bit < 8; bit++)
            {
                crc = (crc & 0x8000) != 0 ? (crc << 1) ^ Polynomial : crc << 1;
            }
            table[i] = (ushort)crc;
        }
        return table;
    }

    /// <summary>Computes the CRC; pass a previous result as <paramref name="seed"/> to continue a running CRC.</summary>
    public static ushort CcittFalse(ReadOnlySpan<byte> data, ushort seed = 0xFFFF)
    {
        ushort crc = seed;
        foreach (byte b in data)
        {
            crc = (ushort)((crc << 8) ^ Table[(crc >> 8) ^ b]);
        }
        return crc;
    }
}
