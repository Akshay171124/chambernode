using System.Globalization;

namespace ChamberNode.Cli;

public sealed class UsageException : Exception
{
    public UsageException(string message) : base(message) { }
}

/// <summary>Where to talk to the device: a serial port, or (when <see cref="SerialPort"/> is null) host:port over TCP.</summary>
public sealed record LinkChoice(string? SerialPort, string Host, int Port);

public abstract record CliCommand;
public sealed record PingCommand(string Text) : CliCommand;
public sealed record ReadSensorCommand : CliCommand;
public sealed record ReadFlashIdCommand : CliCommand;
public sealed record FlashSelfTestCommand : CliCommand;
public sealed record I2cSpeedCommand(uint Hz) : CliCommand;
public sealed record I2cRecoverCommand : CliCommand;
public sealed record ListenCommand(int Milliseconds) : CliCommand;

public sealed record ParsedCommandLine(
    LinkChoice Link,
    TimeSpan Timeout,
    byte? Seq,
    IReadOnlyList<CliCommand> Commands,
    bool ShowHelp = false);

public static class CommandLine
{
    public const int DefaultTimeoutMs = 500;

    public const string Usage =
        """
        usage: chambernode [--tcp host:port | --serial PORT] [--timeout ms] [--seq n] <command> [args] [+ <command> [args]]...

        commands:
          ping [text]        echo text back (prints "pong" when no text)
          read-sensor        temperature, pressure, sensor variant
          read-flash-id      JEDEC id of the SPI flash
          flash-selftest     erase, program and verify one flash sector
          i2c-speed <hz>     100000 or 400000
          i2c-recover        clock out a stuck I2C bus
          listen <ms>        print device log frames for <ms> milliseconds

        defaults: --tcp localhost:4000, --timeout 500, random --seq
        exit codes: 0 ok, 1 device NACK, 2 timeout or link error, 64 usage
        """;

    public static ParsedCommandLine Parse(string[] args)
    {
        LinkChoice link = new(null, "localhost", 4000);
        int timeoutMs = DefaultTimeoutMs;
        byte? seq = null;
        int i = 0;

        for (; i < args.Length && args[i].StartsWith("--", StringComparison.Ordinal); i++)
        {
            switch (args[i])
            {
                case "--help":
                    return new ParsedCommandLine(link, TimeSpan.FromMilliseconds(timeoutMs), null, [], ShowHelp: true);
                case "--tcp":
                    link = ParseTcp(Value(args, ref i));
                    break;
                case "--serial":
                    link = new LinkChoice(Value(args, ref i), "", 0);
                    break;
                case "--timeout":
                    timeoutMs = ParseInt(Value(args, ref i), "--timeout", 1, int.MaxValue);
                    break;
                case "--seq":
                    seq = (byte)ParseInt(Value(args, ref i), "--seq", 0, 255);
                    break;
                default:
                    throw new UsageException($"unknown option '{args[i]}'");
            }
        }

        if (i >= args.Length)
        {
            throw new UsageException("no command given");
        }

        var commands = new List<CliCommand>();
        while (i < args.Length)
        {
            int start = i;
            while (i < args.Length && args[i] != "+")
            {
                i++;
            }
            commands.Add(ParseCommand(args[start..i]));
            if (i < args.Length)
            {
                i++;  // skip '+'
                if (i >= args.Length)
                {
                    throw new UsageException("expected a command after '+'");
                }
            }
        }
        return new ParsedCommandLine(link, TimeSpan.FromMilliseconds(timeoutMs), seq, commands);
    }

    // The device replies with status + echo in one payload of at most 256
    // bytes (kMaxPayload), so it echoes at most 255 bytes of text.
    private const int MaxPingBytes = 255;

    private static CliCommand ParseCommand(string[] words)
    {
        if (words.Length == 0)
        {
            throw new UsageException("expected a command before '+'");
        }
        string name = words[0];
        string[] rest = words[1..];

        switch (name)
        {
            case "ping":
                ExpectArgs(name, rest, 0, 1);
                if (rest.Length == 1 && System.Text.Encoding.UTF8.GetByteCount(rest[0]) > MaxPingBytes)
                {
                    throw new UsageException($"ping text is over {MaxPingBytes} UTF-8 bytes, the most the device echoes");
                }
                return new PingCommand(rest.Length == 1 ? rest[0] : "");
            case "read-sensor":
                ExpectArgs(name, rest, 0, 0);
                return new ReadSensorCommand();
            case "read-flash-id":
                ExpectArgs(name, rest, 0, 0);
                return new ReadFlashIdCommand();
            case "flash-selftest":
                ExpectArgs(name, rest, 0, 0);
                return new FlashSelfTestCommand();
            case "i2c-speed":
                ExpectArgs(name, rest, 1, 1);
                return new I2cSpeedCommand((uint)ParseInt(rest[0], "hz", 1, int.MaxValue));
            case "i2c-recover":
                ExpectArgs(name, rest, 0, 0);
                return new I2cRecoverCommand();
            case "listen":
                ExpectArgs(name, rest, 1, 1);
                return new ListenCommand(ParseInt(rest[0], "ms", 0, int.MaxValue));
            default:
                throw new UsageException($"unknown command '{name}'");
        }
    }

    private static void ExpectArgs(string name, string[] rest, int min, int max)
    {
        if (rest.Length < min || rest.Length > max)
        {
            throw new UsageException($"'{name}' takes {(min == max ? min.ToString(CultureInfo.InvariantCulture) : $"{min} to {max}")} argument(s), got {rest.Length}");
        }
    }

    private static string Value(string[] args, ref int i)
    {
        if (i + 1 >= args.Length)
        {
            throw new UsageException($"{args[i]} needs a value");
        }
        return args[++i];
    }

    private static int ParseInt(string text, string what, int min, int max)
    {
        if (!int.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out int value) || value < min || value > max)
        {
            throw new UsageException($"{what}: '{text}' is not an integer from {min} to {max}");
        }
        return value;
    }

    private static LinkChoice ParseTcp(string text)
    {
        int colon = text.LastIndexOf(':');
        if (colon <= 0 || !int.TryParse(text[(colon + 1)..], NumberStyles.None, CultureInfo.InvariantCulture, out int port) || port is < 1 or > 65535)
        {
            throw new UsageException($"--tcp: '{text}' is not host:port");
        }
        return new LinkChoice(null, text[..colon], port);
    }
}
