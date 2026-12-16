namespace ChamberNode.Protocol;

/// <summary>
/// Consistent Overhead Byte Stuffing (Cheshire and Baker, "Consistent Overhead Byte
/// Stuffing", IEEE/ACM Transactions on Networking, 1999). The output never contains
/// 0x00, so 0x00 can delimit frames on the wire.
/// </summary>
public static class Cobs
{
    private const int MaxRun = 254;

    /// <summary>
    /// Canonical encoding: no empty trailing 0x01 block after a final 254-byte run,
    /// and empty input encodes to a single 0x01.
    /// </summary>
    public static byte[] Encode(ReadOnlySpan<byte> input)
    {
        var output = new List<byte>(input.Length + (input.Length / MaxRun) + 1) { 0 };
        int codeIndex = 0;
        int run = 0;

        for (int i = 0; i < input.Length; i++)
        {
            byte b = input[i];
            if (b == 0)
            {
                output[codeIndex] = (byte)(run + 1);
                codeIndex = output.Count;
                output.Add(0);
                run = 0;
            }
            else
            {
                output.Add(b);
                run++;
                // A full block needs a successor only if more input follows.
                if (run == MaxRun && i + 1 < input.Length)
                {
                    output[codeIndex] = 0xFF;
                    codeIndex = output.Count;
                    output.Add(0);
                    run = 0;
                }
            }
        }

        output[codeIndex] = (byte)(run + 1);
        return output.ToArray();
    }

    /// <summary>
    /// Decodes <paramref name="encoded"/> (without the frame delimiter). Returns false for
    /// empty input, a 0x00 byte, or a block that runs past the end. Accepts the
    /// non-canonical form (a trailing empty block after a 254-byte run).
    /// </summary>
    public static bool TryDecode(ReadOnlySpan<byte> encoded, out byte[] decoded)
    {
        decoded = [];
        if (encoded.IsEmpty)
        {
            return false;
        }

        var output = new List<byte>(encoded.Length);
        int r = 0;
        while (r < encoded.Length)
        {
            byte code = encoded[r++];
            if (code == 0)
            {
                return false;
            }
            int n = code - 1;
            if (n > encoded.Length - r)
            {
                return false;
            }
            for (int k = 0; k < n; k++)
            {
                if (encoded[r + k] == 0)
                {
                    return false;
                }
                output.Add(encoded[r + k]);
            }
            r += n;
            // 0xFF means 254 data bytes with no implied zero; any other code implies a
            // zero unless this was the last block.
            if (code != 0xFF && r < encoded.Length)
            {
                output.Add(0);
            }
        }

        decoded = output.ToArray();
        return true;
    }
}
