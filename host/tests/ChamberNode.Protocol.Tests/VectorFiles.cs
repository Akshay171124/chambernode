using System.Text.Json;

namespace ChamberNode.Protocol.Tests;

/// <summary>Loads the shared JSON vectors (tests/vectors/*.json) that the C++ tests also read.</summary>
public static class VectorFiles
{
    public static byte[] Hex(string hex) => Convert.FromHexString(hex);

    private static IEnumerable<JsonElement> Cases(string file)
    {
        string path = Path.Combine(AppContext.BaseDirectory, "vectors", file);
        using JsonDocument doc = JsonDocument.Parse(File.ReadAllText(path));
        // Clone so the elements outlive the disposed document.
        return doc.RootElement.GetProperty("cases").EnumerateArray().Select(e => e.Clone()).ToList();
    }

    public static IEnumerable<object[]> Crc16() =>
        Cases("crc16.json").Select(c => new object[]
        {
            c.GetProperty("name").GetString()!,
            c.GetProperty("input_hex").GetString()!,
            Convert.ToUInt16(c.GetProperty("crc16").GetString()!, 16),
        });

    public static IEnumerable<object[]> Cobs() =>
        Cases("cobs.json").Select(c => new object[]
        {
            c.GetProperty("name").GetString()!,
            c.GetProperty("decoded_hex").GetString()!,
            c.GetProperty("encoded_hex").GetString()!,
        });

    public static IEnumerable<object[]> Frames() =>
        Cases("frames.json").Select(c => new object[]
        {
            c.GetProperty("name").GetString()!,
            (byte)c.GetProperty("seq").GetInt32(),
            (byte)c.GetProperty("cmd").GetInt32(),
            c.GetProperty("payload_hex").GetString()!,
            c.GetProperty("wire_hex").GetString()!,
        });
}
