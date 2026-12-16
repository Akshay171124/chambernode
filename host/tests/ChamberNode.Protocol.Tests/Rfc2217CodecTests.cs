using System.Net;
using System.Net.Sockets;
using ChamberNode.Protocol;

namespace ChamberNode.Protocol.Tests;

public class Rfc2217CodecTests
{
    private static byte[] Unescape(Rfc2217Codec codec, params byte[] input)
    {
        var output = new byte[input.Length];
        int n = codec.Unescape(input, output);
        return output[..n];
    }

    [Fact]
    public void Escape_DoublesIac()
    {
        Assert.Equal(new byte[] { 0x00, 0xFF, 0xFF, 0x01 }, Rfc2217Codec.Escape([0x00, 0xFF, 0x01]));
    }

    [Fact]
    public void Unescape_StripsNegotiationAndKeepsData()
    {
        byte[] result = Unescape(new Rfc2217Codec(), 0x41, 0xFF, 0xFF, 0x42, 0xFF, 0xFB, 0x01, 0x43);
        Assert.Equal(new byte[] { 0x41, 0xFF, 0x42, 0x43 }, result);
    }

    [Fact]
    public void Unescape_IacSplitAcrossReads()
    {
        var codec = new Rfc2217Codec();
        Assert.Empty(Unescape(codec, 0xFF));
        Assert.Equal(new byte[] { 0xFF }, Unescape(codec, 0xFF));
    }

    [Fact]
    public void Unescape_NegotiationSplitAtEveryByte()
    {
        var codec = new Rfc2217Codec();
        Assert.Empty(Unescape(codec, 0xFF));
        Assert.Empty(Unescape(codec, 0xFD));
        Assert.Equal(new byte[] { 0x07 }, Unescape(codec, 0x2C, 0x07));
    }

    [Fact]
    public void Unescape_StripsSubnegotiation()
    {
        // IAC SB COM-PORT(44) SET-BAUDRATE(1) 00 01 C2 00 IAC SE, with an escaped 0xFF inside, then data
        var codec = new Rfc2217Codec();
        byte[] result = Unescape(codec, 0xFF, 0xFA, 0x2C, 0x01, 0xFF, 0xFF, 0xC2, 0xFF, 0xF0, 0x55);
        Assert.Equal(new byte[] { 0x55 }, result);
    }

    [Fact]
    public void Unescape_SubnegotiationSplitAcrossCallsIncludingIacIacInside()
    {
        // IAC SB 44 01 IAC IAC C2 IAC SE 55, delivered in pieces that cut every command
        var codec = new Rfc2217Codec();
        byte[][] pieces = [[0xFF], [0xFA], [0x2C, 0x01, 0xFF], [0xFF], [0xC2, 0xFF], [0xF0], [0x55]];
        var data = new List<byte>();
        foreach (byte[] piece in pieces)
        {
            data.AddRange(Unescape(codec, piece));
        }
        Assert.Equal(new byte[] { 0x55 }, data);
    }

    [Fact]
    public async Task TcpLink_DoublesFfOnTheWireAndUnescapesReplies()
    {
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;

        Task<byte[]> server = Task.Run(async () =>
        {
            using TcpClient client = await listener.AcceptTcpClientAsync();
            NetworkStream s = client.GetStream();
            var received = new byte[4];
            await s.ReadExactlyAsync(received);
            await s.WriteAsync(new byte[] { 0x01, 0xFF, 0xFF, 0x02 });
            return received;
        });

        using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10));
        await using var link = new TcpRfc2217Link("127.0.0.1", port);
        await link.WriteAsync(new byte[] { 0x00, 0xFF, 0x01 }, cts.Token);
        Assert.Equal(new byte[] { 0x00, 0xFF, 0xFF, 0x01 }, await server);

        var buffer = new byte[16];
        var got = new List<byte>();
        while (got.Count < 3)
        {
            int n = await link.ReadAsync(buffer, cts.Token);
            Assert.True(n > 0);
            got.AddRange(buffer[..n]);
        }
        Assert.Equal(new byte[] { 0x01, 0xFF, 0x02 }, got);
    }
}
