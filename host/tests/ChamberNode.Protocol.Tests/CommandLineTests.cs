using ChamberNode.Cli;
using ChamberNode.Protocol;

namespace ChamberNode.Protocol.Tests;

public class CommandLineTests
{
    [Fact]
    public void CommandLine_ParsesChainedCommands()
    {
        ParsedCommandLine p = CommandLine.Parse(["--seq", "16", "i2c-speed", "400000", "+", "read-sensor"]);

        Assert.Equal((byte)16, p.Seq);
        Assert.Equal(new LinkChoice(null, "localhost", 4000), p.Link);
        Assert.Equal(TimeSpan.FromMilliseconds(500), p.Timeout);
        Assert.Equal(2, p.Commands.Count);
        Assert.Equal(new I2cSpeedCommand(400000), p.Commands[0]);
        Assert.IsType<ReadSensorCommand>(p.Commands[1]);
    }

    [Fact]
    public void CommandLine_ParsesLinkAndTimeout()
    {
        ParsedCommandLine tcp = CommandLine.Parse(["--tcp", "10.0.0.5:9000", "--timeout", "250", "ping", "hello"]);
        Assert.Equal(new LinkChoice(null, "10.0.0.5", 9000), tcp.Link);
        Assert.Equal(TimeSpan.FromMilliseconds(250), tcp.Timeout);
        Assert.Equal(new PingCommand("hello"), tcp.Commands[0]);

        ParsedCommandLine serial = CommandLine.Parse(["--serial", "/dev/ttyACM0", "ping"]);
        Assert.Equal("/dev/ttyACM0", serial.Link.SerialPort);
        Assert.Equal(new PingCommand(""), serial.Commands[0]);
    }

    [Fact]
    public void CommandLine_RejectsUnknownCommand()
    {
        var e = Assert.Throws<UsageException>(() => CommandLine.Parse(["frobnicate"]));
        Assert.Contains("frobnicate", e.Message);
    }

    [Fact]
    public void Ping_TextUpTo255BytesIsAcceptedAndMoreIsAUsageError()
    {
        // The device echoes status + text in one 256-byte payload, so the text
        // limit is 255 UTF-8 bytes (Dispatcher: req.len > kMaxPayload - 1).
        Assert.IsType<PingCommand>(CommandLine.Parse(["ping", new string('a', 255)]).Commands[0]);
        Assert.Throws<UsageException>(() => CommandLine.Parse(["ping", new string('a', 256)]));
        // Length is in UTF-8 bytes, not chars: 128 two-byte characters = 256 bytes.
        Assert.Throws<UsageException>(() => CommandLine.Parse(["ping", new string('\u00e9', 128)]));
        Assert.IsType<PingCommand>(CommandLine.Parse(["ping", new string('\u00e9', 127)]).Commands[0]);
    }

    [Theory]
    [InlineData("--seq", "256", "ping")]
    [InlineData("--timeout", "0", "ping")]
    [InlineData("--tcp", "nohostport", "ping")]
    [InlineData("--bogus", "ping")]
    [InlineData("ping", "+")]
    [InlineData("+", "ping")]
    [InlineData("i2c-speed")]
    [InlineData("i2c-speed", "fast")]
    [InlineData("read-sensor", "extra")]
    [InlineData("--seq", "1")]
    public void CommandLine_RejectsUsageErrors(params string[] args)
    {
        Assert.Throws<UsageException>(() => CommandLine.Parse(args));
    }

    [Fact]
    public void FormatSensor_UsesCentiDegreesAndQ24_8()
    {
        // The firmware's read_sensor_response vector: decode the wire frame and
        // drop the leading status byte, as the CLI does.
        object[] row = VectorFiles.Frames().Single(r => (string)r[0] == "read_sensor_response");
        byte[] wire = VectorFiles.Hex((string)row[4]);
        Assert.True(Cobs.TryDecode(wire.AsSpan(0, wire.Length - 1), out byte[] decoded));
        Assert.Equal(FrameError.Ok, FrameCodec.TryDecode(decoded, out Frame? frame));
        Assert.Equal(0x00, frame!.Payload[0]);
        byte[] data = frame.Payload[1..];
        Assert.Equal("T=25.08 C P=100653.25 Pa variant=BME280", CommandRunner.FormatSensor(data));
        Assert.Equal("T=25.08 C P=100653.25 Pa variant=BMP280", CommandRunner.FormatSensor([.. data[..8], 0x58]));
        Assert.Equal("T=25.08 C P=100653.25 Pa variant=unknown(0x12)", CommandRunner.FormatSensor([.. data[..8], 0x12]));
        Assert.Null(CommandRunner.FormatSensor(data[..8]));
    }

    [Fact]
    public void Format_OtherCommandsAndErrors()
    {
        Assert.Equal("jedec=EF4016", CommandRunner.FormatSuccess(new ReadFlashIdCommand(), [0xEF, 0x40, 0x16]));
        Assert.Equal("ok pulses=9", CommandRunner.FormatSuccess(new I2cRecoverCommand(), [9]));
        Assert.Equal("pong", CommandRunner.FormatSuccess(new PingCommand(""), []));
        Assert.Equal("ok", CommandRunner.FormatSuccess(new FlashSelfTestCommand(), []));
        Assert.Equal("error: BadLength", CommandRunner.FormatError(new Response(0, 1, 2, [], 1)));
        Assert.Equal("error: DeviceError (device status 1)", CommandRunner.FormatError(new Response(0, 1, 4, [1], 1)));
        Assert.Equal("[log/warn] hot", CommandRunner.FormatLog(1, "hot"));
    }

    [Fact]
    public async Task BusyIsReportedAndExitsOne()
    {
        // The shared busy_response vector: decode the wire frame as the host would.
        object[] row = VectorFiles.Frames().Single(r => (string)r[0] == "busy_response");
        byte[] wire = VectorFiles.Hex((string)row[4]);
        Assert.True(Cobs.TryDecode(wire.AsSpan(0, wire.Length - 1), out byte[] decoded));
        Assert.Equal(FrameError.Ok, FrameCodec.TryDecode(decoded, out Frame? frame));
        var response = new Response(frame!.Seq, frame.Cmd, frame.Payload[0], frame.Payload[1..], 1);
        Assert.Equal("error: device busy (another command is still running); retry", CommandRunner.FormatError(response));

        var link = new ScriptedLink(_ => [(byte)ErrorCode.Busy]);
        var transport = new Transport(link, new TransportOptions(TimeSpan.FromSeconds(2), 3, 0));
        var stdout = new StringWriter();
        var stderr = new StringWriter();
        int code = await CommandRunner.RunAsync([new ReadFlashIdCommand()], transport, stdout, stderr, CancellationToken.None);
        Assert.Equal(1, code);
        Assert.Equal("error: device busy (another command is still running); retry" + Environment.NewLine, stderr.ToString());
        Assert.Equal("", stdout.ToString());
    }

    [Fact]
    public async Task Runner_ChainStopsAtFirstNackAndReturnsOne()
    {
        var link = new ScriptedLink(f => f.Cmd == Commands.SetI2cSpeed ? [(byte)ErrorCode.InvalidArgument] : [0, .. f.Payload]);
        var transport = new Transport(link, new TransportOptions(TimeSpan.FromSeconds(2), 3, 0));
        var stdout = new StringWriter();
        var stderr = new StringWriter();

        int code = await CommandRunner.RunAsync(
            [new PingCommand("a"), new I2cSpeedCommand(250000), new PingCommand("never")],
            transport, stdout, stderr, CancellationToken.None);

        Assert.Equal(1, code);
        Assert.Equal("a" + Environment.NewLine, stdout.ToString());
        Assert.Equal("error: InvalidArgument" + Environment.NewLine, stderr.ToString());
        Assert.Equal(2, link.Requests);
    }

    [Fact]
    public async Task Runner_MalformedSuccessResponseReturnsTwo()
    {
        var link = new ScriptedLink(_ => [0, 0xEF, 0x40]);  // ReadFlashId needs 3 data bytes, this has 2
        var transport = new Transport(link, new TransportOptions(TimeSpan.FromSeconds(2), 3, 0));
        var stdout = new StringWriter();
        var stderr = new StringWriter();

        int code = await CommandRunner.RunAsync([new ReadFlashIdCommand()], transport, stdout, stderr, CancellationToken.None);

        Assert.Equal(2, code);
        Assert.Equal("", stdout.ToString());
        Assert.Equal("error: malformed response (2 data byte(s))" + Environment.NewLine, stderr.ToString());
    }

    [Fact]
    public async Task Runner_TimeoutReturnsTwo()
    {
        var link = new FakeDeviceLink();
        link.DropNextResponses(int.MaxValue);
        var transport = new Transport(link, new TransportOptions(TimeSpan.FromMilliseconds(30), 2, 0));
        var stderr = new StringWriter();

        int code = await CommandRunner.RunAsync([new ReadFlashIdCommand()], transport, new StringWriter(), stderr, CancellationToken.None);

        Assert.Equal(2, code);
        Assert.Contains("No response", stderr.ToString());
    }

    /// <summary>Answers every request with the payload the script returns (status byte first).</summary>
    private sealed class ScriptedLink(Func<Frame, byte[]> script) : IByteLink
    {
        private readonly FrameParser _parser = new();
        private readonly System.Threading.Channels.Channel<byte[]> _q = System.Threading.Channels.Channel.CreateUnbounded<byte[]>();
        public int Requests { get; private set; }

        public ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken ct)
        {
            foreach (Frame f in _parser.Push(data.Span))
            {
                Requests++;
                _q.Writer.TryWrite(FrameCodec.Encode(new Frame(f.Seq, (byte)(f.Cmd | 0x80), script(f))));
            }
            return ValueTask.CompletedTask;
        }

        public async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct)
        {
            byte[] chunk = await _q.Reader.ReadAsync(ct);
            chunk.CopyTo(buffer);
            return chunk.Length;
        }

        public ValueTask DisposeAsync() => ValueTask.CompletedTask;
    }
}
