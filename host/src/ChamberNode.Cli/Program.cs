using ChamberNode.Cli;
using ChamberNode.Protocol;

ParsedCommandLine parsed;
try
{
    parsed = CommandLine.Parse(args);
}
catch (UsageException e)
{
    Console.Error.WriteLine($"chambernode: {e.Message}");
    Console.Error.WriteLine(CommandLine.Usage);
    return ExitCodes.Usage;
}

if (parsed.ShowHelp)
{
    Console.WriteLine(CommandLine.Usage);
    return ExitCodes.Ok;
}

IByteLink link = parsed.Link.SerialPort is { } port
    ? new SerialPortLink(port)
    : new TcpRfc2217Link(parsed.Link.Host, parsed.Link.Port);
await using (link)
{
    var transport = new Transport(link, new TransportOptions(parsed.Timeout, 3, parsed.Seq));
    return await CommandRunner.RunAsync(parsed.Commands, transport, Console.Out, Console.Error, CancellationToken.None);
}
