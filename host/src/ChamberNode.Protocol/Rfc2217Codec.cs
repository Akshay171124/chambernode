namespace ChamberNode.Protocol;

/// <summary>
/// Telnet byte-stuffing used by RFC 2217 (serial-over-TCP), which builds on the telnet protocol of RFC 854.
/// 0xFF is IAC ("interpret as command"), so a data byte 0xFF is sent as IAC IAC. Option negotiation
/// (IAC WILL/WONT/DO/DONT x) and sub-negotiation (IAC SB ... IAC SE) are stripped from the received stream.
/// <see cref="Unescape"/> keeps state between calls because TCP may split a command at any byte.
/// </summary>
public sealed class Rfc2217Codec
{
    private const byte Iac = 0xFF;
    private const byte Se = 240;
    private const byte Sb = 250;
    private const byte Will = 251;
    private const byte Dont = 254;

    private enum State
    {
        Data,
        AfterIac,
        AfterOption,   // saw IAC WILL/WONT/DO/DONT, one option byte left
        Subnegotiation,
        SubnegotiationIac,
    }

    private State _state = State.Data;

    /// <summary>Doubles every 0xFF so the receiver does not read it as a command.</summary>
    public static byte[] Escape(ReadOnlySpan<byte> data)
    {
        int iacs = data.Count(Iac);
        var result = new byte[data.Length + iacs];
        int o = 0;
        foreach (byte b in data)
        {
            result[o++] = b;
            if (b == Iac)
            {
                result[o++] = Iac;
            }
        }
        return result;
    }

    /// <summary>
    /// Writes the data bytes found in <paramref name="input"/> to <paramref name="output"/> and returns how many.
    /// The output never needs to be longer than the input.
    /// </summary>
    public int Unescape(ReadOnlySpan<byte> input, Span<byte> output)
    {
        int o = 0;
        foreach (byte b in input)
        {
            switch (_state)
            {
                case State.Data:
                    if (b == Iac)
                    {
                        _state = State.AfterIac;
                    }
                    else
                    {
                        output[o++] = b;
                    }
                    break;

                case State.AfterIac:
                    if (b == Iac)
                    {
                        output[o++] = Iac;
                        _state = State.Data;
                    }
                    else if (b >= Will && b <= Dont)
                    {
                        _state = State.AfterOption;
                    }
                    else if (b == Sb)
                    {
                        _state = State.Subnegotiation;
                    }
                    else
                    {
                        _state = State.Data;  // two-byte command (NOP, GA, ...): nothing to keep
                    }
                    break;

                case State.AfterOption:
                    _state = State.Data;
                    break;

                case State.Subnegotiation:
                    if (b == Iac)
                    {
                        _state = State.SubnegotiationIac;
                    }
                    break;

                case State.SubnegotiationIac:
                    // IAC SE ends it; IAC IAC is an escaped data byte inside the subnegotiation (discarded).
                    _state = b == Se ? State.Data : State.Subnegotiation;
                    break;
            }
        }
        return o;
    }
}
