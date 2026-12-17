namespace ChamberNode.Protocol;

/// <summary>Command codes. A response carries the request code OR-ed with <see cref="ResponseFlag"/>.</summary>
public static class Commands
{
    public const byte Ping = 0x01;
    public const byte ReadSensor = 0x02;
    public const byte ReadFlashId = 0x03;
    public const byte FlashSelfTest = 0x10;
    public const byte SetI2cSpeed = 0x11;
    public const byte I2cRecover = 0x12;

    /// <summary>Unsolicited log frame (the 0x40-0x4F range is reserved for unsolicited commands).</summary>
    public const byte Log = 0x4F;

    public const byte ResponseFlag = 0x80;
}

/// <summary>Response status, carried in payload[0] of a response.</summary>
public enum ErrorCode : byte
{
    Ok = 0,
    UnknownCommand = 1,
    BadLength = 2,
    InvalidArgument = 3,
    DeviceError = 4,
    Busy = 5,
}
