using System.Buffers.Binary;
using System.Globalization;
using ChamberNode.Protocol;

namespace ChamberNode.Cli;

public static class ExitCodes
{
    public const int Ok = 0;
    public const int Nack = 1;
    public const int LinkError = 2;
    public const int Usage = 64;
}

/// <summary>Runs parsed commands in order on one transport and formats their output.</summary>
public static class CommandRunner
{
    public static async Task<int> RunAsync(IReadOnlyList<CliCommand> commands, Transport transport,
                                           TextWriter stdout, TextWriter stderr, CancellationToken ct)
    {
        transport.LogReceived += (level, text) => stdout.WriteLine(FormatLog(level, text));
        foreach (CliCommand command in commands)
        {
            int code = await RunOneAsync(command, transport, stdout, stderr, ct).ConfigureAwait(false);
            if (code != ExitCodes.Ok)
            {
                return code;  // a chain stops at its first failure
            }
        }
        return ExitCodes.Ok;
    }

    private static async Task<int> RunOneAsync(CliCommand command, Transport transport,
                                               TextWriter stdout, TextWriter stderr, CancellationToken ct)
    {
        try
        {
            if (command is ListenCommand listen)
            {
                await transport.ListenAsync(TimeSpan.FromMilliseconds(listen.Milliseconds), ct).ConfigureAwait(false);
                return ExitCodes.Ok;
            }

            (byte cmd, byte[] payload) = Request(command);
            Response r = await transport.SendAsync(cmd, payload, ct).ConfigureAwait(false);
            if (!r.IsAck)
            {
                stderr.WriteLine(FormatError(r));
                return ExitCodes.Nack;
            }
            string? text = FormatSuccess(command, r.Data);
            if (text is null)
            {
                stderr.WriteLine($"error: malformed response ({r.Data.Length} data byte(s))");
                return ExitCodes.LinkError;
            }
            stdout.WriteLine(text);
            return ExitCodes.Ok;
        }
        catch (TransportTimeoutException e)
        {
            stderr.WriteLine($"error: {e.Message}");
            return ExitCodes.LinkError;
        }
        catch (Exception e) when (e is IOException or System.Net.Sockets.SocketException or InvalidOperationException or UnauthorizedAccessException)
        {
            stderr.WriteLine($"error: link: {e.Message}");
            return ExitCodes.LinkError;
        }
    }

    private static (byte Cmd, byte[] Payload) Request(CliCommand command) => command switch
    {
        PingCommand p => (Commands.Ping, System.Text.Encoding.UTF8.GetBytes(p.Text)),
        ReadSensorCommand => (Commands.ReadSensor, []),
        ReadFlashIdCommand => (Commands.ReadFlashId, []),
        FlashSelfTestCommand => (Commands.FlashSelfTest, []),
        I2cSpeedCommand s => (Commands.SetI2cSpeed, [(byte)s.Hz, (byte)(s.Hz >> 8), (byte)(s.Hz >> 16), (byte)(s.Hz >> 24)]),
        I2cRecoverCommand => (Commands.I2cRecover, []),
        _ => throw new InvalidOperationException($"no request for {command}"),
    };

    /// <summary>Returns the line to print, or null when the response data does not have the expected layout.</summary>
    public static string? FormatSuccess(CliCommand command, byte[] data)
    {
        switch (command)
        {
            case PingCommand:
                return data.Length == 0 ? "pong" : System.Text.Encoding.UTF8.GetString(data);
            case ReadSensorCommand:
                return FormatSensor(data);
            case ReadFlashIdCommand:
                return data.Length == 3 ? "jedec=" + Convert.ToHexString(data) : null;
            case I2cRecoverCommand:
                return data.Length == 1 ? $"ok pulses={data[0].ToString(CultureInfo.InvariantCulture)}" : null;
            default:
                return "ok";
        }
    }

    /// <summary>Layout: i32 temperature (centi-degC), u32 pressure (Q24.8 Pa), u8 chip id; little-endian.</summary>
    public static string? FormatSensor(byte[] data)
    {
        if (data.Length != 9)
        {
            return null;
        }
        int centi = BinaryPrimitives.ReadInt32LittleEndian(data.AsSpan(0, 4));
        uint q248 = BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(4, 4));
        string variant = data[8] switch
        {
            0x60 => "BME280",
            0x58 => "BMP280",
            byte other => $"unknown(0x{other:X2})",
        };
        return string.Create(CultureInfo.InvariantCulture, $"T={centi / 100.0:F2} C P={q248 / 256.0:F2} Pa variant={variant}");
    }

    public static string FormatError(Response r)
    {
        var code = (ErrorCode)r.Status;
        if (code == ErrorCode.Busy)
        {
            return "error: device busy (another command is still running); retry";
        }
        string name = Enum.IsDefined(code) ? code.ToString() : $"unknown(0x{r.Status:X2})";
        if (code == ErrorCode.DeviceError && r.Data.Length >= 1)
        {
            return $"error: {name} (device status {r.Data[0]})";
        }
        return $"error: {name}";
    }

    public static string FormatLog(byte level, string text)
    {
        string name = level switch { 0 => "info", 1 => "warn", 2 => "error", _ => $"level{level}" };
        return $"[log/{name}] {text}";
    }
}
