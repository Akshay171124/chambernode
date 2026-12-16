using ChamberNode.Protocol;

namespace ChamberNode.Protocol.Tests;

public class TransportTests
{
    private static readonly TimeSpan Short = TimeSpan.FromMilliseconds(80);

    private static Transport Make(FakeDeviceLink link, byte seq = 10, int attempts = 3) =>
        new(link, new TransportOptions(Short, attempts, seq));

    [Fact]
    public async Task Send_HappyPath()
    {
        var link = new FakeDeviceLink();
        Response r = await Make(link).SendAsync(Commands.Ping, new byte[] { 1, 2, 3 });

        Assert.True(r.IsAck);
        Assert.Equal(10, r.Seq);
        Assert.Equal(Commands.Ping, r.Cmd);
        Assert.Equal(new byte[] { 1, 2, 3 }, r.Data);
        Assert.Equal(1, r.Attempts);
        Assert.Equal(1, link.Executions);
    }

    [Fact]
    public async Task Send_RetriesAfterDroppedResponse_SameSeq_ExecutedOnce()
    {
        var link = new FakeDeviceLink();
        link.DropNextResponses(1);

        Response r = await Make(link).SendAsync(Commands.Ping, new byte[] { 9 });

        Assert.Equal(2, r.Attempts);
        Assert.Equal(new byte[] { 9 }, r.Data);
        Assert.Equal(new byte[] { 10, 10 }, link.SeqsSeen);
        Assert.Equal(1, link.Executions);  // the retry was served from the cache
    }

    [Fact]
    public async Task Send_RetriesAfterCorruptedResponse()
    {
        var link = new FakeDeviceLink();
        link.CorruptNextResponse();
        var transport = Make(link);

        Response r = await transport.SendAsync(Commands.Ping, new byte[] { 5, 6 });

        Assert.Equal(2, r.Attempts);
        Assert.Equal(new byte[] { 5, 6 }, r.Data);
        Assert.Equal(1, link.Executions);
        Assert.True(transport.Counters.CobsErrors + transport.Counters.CrcErrors + transport.Counters.LengthErrors >= 1);
    }

    [Fact]
    public async Task Send_ThrowsAfterMaxAttempts()
    {
        var link = new FakeDeviceLink();
        link.DropNextResponses(int.MaxValue);

        var e = await Assert.ThrowsAsync<TransportTimeoutException>(
            () => Make(link).SendAsync(Commands.Ping, ReadOnlyMemory<byte>.Empty));

        Assert.Equal(3, e.Attempts);
        Assert.Equal(3, link.RequestsSeen);
        Assert.Contains("3 attempt", e.Message);
    }

    [Fact]
    public async Task Send_LogBeforeResponseIsSurfacedAndIgnoredForMatching()
    {
        var link = new FakeDeviceLink();
        link.InjectLogBeforeNextResponse(1, "sensor slow");
        var logs = new List<(byte, string)>();
        var transport = Make(link);
        transport.LogReceived += (level, text) => logs.Add((level, text));

        Response r = await transport.SendAsync(Commands.Ping, new byte[] { 7 });

        Assert.Equal(1, r.Attempts);
        Assert.Equal(new byte[] { 7 }, r.Data);
        Assert.Equal(new[] { ((byte)1, "sensor slow") }, logs);
    }

    [Fact]
    public async Task Send_IgnoresStaleResponseWithOtherSeq()
    {
        var link = new FakeDeviceLink();
        link.InjectStaleResponseBeforeNext(seq: 9);

        Response r = await Make(link).SendAsync(Commands.Ping, new byte[] { 7 });

        Assert.Equal(1, r.Attempts);
        Assert.Equal(new byte[] { 7 }, r.Data);  // not the stale {0xEE}
    }

    [Fact]
    public async Task Seq_IncrementsAndWraps()
    {
        var link = new FakeDeviceLink();
        var transport = Make(link, seq: 255);

        Response first = await transport.SendAsync(Commands.Ping, ReadOnlyMemory<byte>.Empty);
        Response second = await transport.SendAsync(Commands.Ping, ReadOnlyMemory<byte>.Empty);

        Assert.Equal(255, first.Seq);
        Assert.Equal(0, second.Seq);
        Assert.Equal(2, link.Executions);
    }

    [Fact]
    public async Task Send_LogFrameInSameReadAfterResponseIsNotLost()
    {
        var link = new FakeDeviceLink();
        var logs = new List<string>();
        var transport = Make(link);
        transport.LogReceived += (_, text) => logs.Add(text);

        // Response frame and a log frame delivered back to back in one chunk.
        byte[] response = FrameCodec.Encode(new Frame(10, 0x81, [0]));
        byte[] log = FrameCodec.Encode(new Frame(0, Commands.Log, [0, (byte)'h', (byte)'i']));
        link.SendRaw([.. response, .. log]);
        link.DropNextResponses(1);

        Response r = await transport.SendAsync(Commands.Ping, ReadOnlyMemory<byte>.Empty);
        Assert.True(r.IsAck);
        await transport.ListenAsync(TimeSpan.FromMilliseconds(1));
        Assert.Equal(new[] { "hi" }, logs);
    }
}
