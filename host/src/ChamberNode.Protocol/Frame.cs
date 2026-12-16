namespace ChamberNode.Protocol;

/// <summary>A decoded protocol frame. Payload length is at most <see cref="FrameCodec.MaxPayload"/>.</summary>
public sealed record Frame(byte Seq, byte Cmd, byte[] Payload);
