using ChamberNode.Protocol;

namespace ChamberNode.Protocol.Tests;

public class TransportTests
{
    // Generous for tests that expect an answer: a scheduler stall must not turn an attempt into a retry.
    private static readonly TimeSpan Patient = TimeSpan.FromSeconds(2);

    // Only for tests that intentionally time out.
    private static readonly TimeSpan Short = TimeSpan.FromMilliseconds(50);

    private static Transport Make(FakeDeviceLink link, byte seq = 10, int attempts = 3, TimeSpan? timeout = null) =>
        new(link, new TransportOptions(timeout ?? Patient, attempts, seq));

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

        Response r = await Make(link, timeout: Short).SendAsync(Commands.Ping, new byte[] { 9 });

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
        var transport = Make(link, timeout: Short);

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
            () => Make(link, timeout: Short).SendAsync(Commands.Ping, ReadOnlyMemory<byte>.Empty));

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
    public async Task Send_LogInSameReadAfterResponseIsRaisedBeforeSendReturns()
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
        Assert.Equal(new[] { "hi" }, logs);  // no later call was needed to see it
    }

    [Fact]
    public async Task Send_LateResponseToAttempt1ArrivingDuringAttempt2IsAccepted()
    {
        var link = new FakeDeviceLink();
        link.DropNextResponses(2);  // neither attempt gets an on-time answer
        var transport = Make(link, timeout: TimeSpan.FromMilliseconds(500));

        Task<Response> send = transport.SendAsync(Commands.Ping, new byte[] { 4 });
        while (link.RequestsSeen < 2)
        {
            await Task.Delay(1);  // wait until attempt 2 is on the wire
        }
        link.SendRaw(FrameCodec.Encode(new Frame(10, 0x81, [0, 4])));  // the "late" answer

        Response r = await send;
        Assert.Equal(2, r.Attempts);
        Assert.Equal(new byte[] { 4 }, r.Data);
        Assert.Equal(1, link.Executions);
    }

    [Fact]
    public async Task Send_IgnoresSameSeqFrameWithWrongCmd()
    {
        var link = new FakeDeviceLink();
        link.SendRaw(FrameCodec.Encode(new Frame(10, 0x82, [0, 0xEE])));  // seq matches, cmd is not 0x01 | 0x80

        Response r = await Make(link).SendAsync(Commands.Ping, new byte[] { 7 });

        Assert.Equal(1, r.Attempts);
        Assert.Equal(new byte[] { 7 }, r.Data);
    }
}
