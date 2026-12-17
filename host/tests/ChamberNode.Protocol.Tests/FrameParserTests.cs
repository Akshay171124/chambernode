namespace ChamberNode.Protocol.Tests;

public class FrameParserTests
{
    private static readonly Frame A = new(0x10, 0x01, "hello"u8.ToArray());
    private static readonly Frame B = new(0x11, 0x02, [1, 2, 3, 4, 5, 6]);
    private static readonly Frame C = new(0x12, 0x03, [0, 0x11, 0, 0, 0x22]);

    private static byte[] Cat(params byte[][] parts) => parts.SelectMany(p => p).ToArray();

    private static void AssertCounters(ParserCounters c, int ok, int cobs, int crc, int length, int overflow)
    {
        Assert.Equal((uint)ok, c.FramesOk);
        Assert.Equal((uint)cobs, c.CobsErrors);
        Assert.Equal((uint)crc, c.CrcErrors);
        Assert.Equal((uint)length, c.LengthErrors);
        Assert.Equal((uint)overflow, c.Overflows);
    }

    private static void AssertSame(Frame expected, Frame actual)
    {
        Assert.Equal(expected.Seq, actual.Seq);
        Assert.Equal(expected.Cmd, actual.Cmd);
        Assert.Equal(expected.Payload, actual.Payload);
    }

    [Fact]
    public void BackToBackFrames()
    {
        var p = new FrameParser();
        var got = p.Push(Cat(FrameCodec.Encode(A), FrameCodec.Encode(B)));
        Assert.Equal(2, got.Count);
        AssertSame(A, got[0]);
        AssertSame(B, got[1]);
        AssertCounters(p.Counters, 2, 0, 0, 0, 0);
    }

    [Fact]
    public void FramesSplitAcrossPushesAndByteAtATime()
    {
        var p = new FrameParser();
        var all = new List<Frame>();
        foreach (byte b in Cat(FrameCodec.Encode(A), FrameCodec.Encode(B)))
        {
            all.AddRange(p.Push([b]));
        }
        Assert.Equal(2, all.Count);
        AssertCounters(p.Counters, 2, 0, 0, 0, 0);
    }

    [Fact]
    public void LeadingDelimitersAreIgnoredAndNotCounted()
    {
        var p = new FrameParser();
        var got = p.Push(Cat([0, 0], FrameCodec.Encode(A)));
        Assert.Single(got);
        AssertCounters(p.Counters, 1, 0, 0, 0, 0);
    }

    [Fact]
    public void BitFlipIsDroppedThenRecovers()
    {
        var p = new FrameParser();
        byte[] a = FrameCodec.Encode(A);
        Assert.NotEqual(0x00, a[6]);
        a[6] ^= 0x08;  // payload byte, result non-zero: pure CRC failure
        Assert.NotEqual(0x00, a[6]);
        var got = p.Push(Cat(a, FrameCodec.Encode(B)));
        Assert.Single(got);
        AssertSame(B, got[0]);
        AssertCounters(p.Counters, 1, 0, 1, 0, 0);
    }

    [Fact]
    public void BitFlipCreatingDelimiterSplitsFrameThenRecovers()
    {
        var p = new FrameParser();
        byte[] a = FrameCodec.Encode(A);
        Assert.Equal(0x08, a[4]);  // COBS code byte; clearing bit 3 gives 0x00
        a[4] ^= 0x08;
        var got = p.Push(Cat(a, FrameCodec.Encode(B)));
        Assert.Single(got);
        AssertSame(B, got[0]);
        // Fragment 1 (04 10 01 05) decodes to 3 bytes -> TooShort (length error);
        // fragment 2 has a code byte pointing past its end -> COBS truncated.
        AssertCounters(p.Counters, 1, 1, 0, 1, 0);
    }

    [Fact]
    public void TruncatedFrameRecovers()
    {
        var p = new FrameParser();
        byte[] a = FrameCodec.Encode(A);
        byte[] truncated = a[..(a.Length - 1 - 3)];  // drop delimiter and last 3 body bytes
        var got = p.Push(Cat(truncated, [0], FrameCodec.Encode(B)));
        Assert.Single(got);
        AssertSame(B, got[0]);
        AssertCounters(p.Counters, 1, 1, 0, 0, 0);
    }

    [Fact]
    public void MissingDelimiterMergesTwoFramesThenRecovers()
    {
        var p = new FrameParser();
        byte[] a = FrameCodec.Encode(A);
        // A loses its delimiter and merges with B; C follows intact.
        var got = p.Push(Cat(a[..^1], FrameCodec.Encode(B), FrameCodec.Encode(C)));
        Assert.Single(got);
        AssertSame(C, got[0]);
        AssertCounters(p.Counters, 1, 0, 0, 1, 0);
    }

    // Same invariant as the C++ RandomSingleCorruptionNeverLosesOtherFrames: 200 seeds,
    // 50 frames each, one bit flipped in one non-delimiter byte of one frame. Every
    // untouched frame must still arrive, in order. (System.Random is seeded, so this is
    // deterministic, but it does not produce the same byte stream as the C++ mt19937.)
    [Fact]
    public void RandomSingleCorruptionNeverLosesOtherFrames()
    {
        for (int seed = 0; seed < 200; seed++)
        {
            var rng = new Random(seed);
            var msgs = new List<Frame>();
            var wires = new List<byte[]>();
            for (int i = 0; i < 50; i++)
            {
                var payload = new byte[rng.Next(41)];
                rng.NextBytes(payload);
                var m = new Frame((byte)rng.Next(256), (byte)rng.Next(256), payload);
                msgs.Add(m);
                wires.Add(FrameCodec.Encode(m));
            }
            int victim = rng.Next(msgs.Count);
            int byteIdx = rng.Next(wires[victim].Length - 1);  // never the delimiter
            wires[victim][byteIdx] ^= (byte)(1 << rng.Next(8));

            var p = new FrameParser();
            var got = p.Push(wires.SelectMany(w => w).ToArray());

            Assert.True(p.Counters.FramesOk >= 49, $"seed {seed}");
            int next = 0;
            for (int i = 0; i < msgs.Count; i++)
            {
                if (i == victim)
                {
                    continue;
                }
                while (next < got.Count && !(got[next].Seq == msgs[i].Seq && got[next].Cmd == msgs[i].Cmd
                    && got[next].Payload.AsSpan().SequenceEqual(msgs[i].Payload)))
                {
                    next++;
                }
                Assert.True(next < got.Count, $"seed {seed} lost frame {i}");
                next++;
            }
        }
    }

    [Fact]
    public void GarbageWithoutDelimiterOverflows()
    {
        var p = new FrameParser();
        byte[] garbage = Enumerable.Repeat((byte)0x55, 1000).ToArray();
        var got = p.Push(Cat(garbage, [0], FrameCodec.Encode(B)));
        Assert.Single(got);
        AssertSame(B, got[0]);
        AssertCounters(p.Counters, 1, 0, 0, 0, 1);
    }

    [Fact]
    public void EncodedLimitIs264Bytes()
    {
        // 264 non-zero bytes fit (the delimiter then ends a bad frame, here a COBS error); the 265th overflows.
        var fits = new FrameParser();
        fits.Push(Cat(Enumerable.Repeat((byte)0x55, 264).ToArray(), [0]));
        AssertCounters(fits.Counters, 0, 1, 0, 0, 0);

        var over = new FrameParser();
        over.Push(Cat(Enumerable.Repeat((byte)0x55, 265).ToArray(), [0]));
        AssertCounters(over.Counters, 0, 0, 0, 0, 1);
    }

    [Fact]
    public void OverflowDiscardsUntilDelimiterThenAcceptsFramesAgain()
    {
        var p = new FrameParser();
        p.Push(Enumerable.Repeat((byte)0x55, 300).ToArray());
        // Still discarding: a whole frame without a leading delimiter is swallowed
        // up to its own delimiter, which only resynchronises.
        Assert.Empty(p.Push(FrameCodec.Encode(A)));
        var got = p.Push(FrameCodec.Encode(B));
        Assert.Single(got);
        AssertCounters(p.Counters, 1, 0, 0, 0, 1);
    }

    [Fact]
    public void DecodedOverMaxIsCobsError()
    {
        // 264 bytes of 0x01 decode to 263 zeros (> 262): rejected as a COBS error, as in C++.
        var p = new FrameParser();
        p.Push(Cat(Enumerable.Repeat((byte)0x01, 264).ToArray(), [0]));
        AssertCounters(p.Counters, 0, 1, 0, 0, 0);
    }

    [Fact]
    public void MaxSizeFramesParse()
    {
        var p = new FrameParser();
        var ramp = new Frame(9, 1, Enumerable.Range(0, 256).Select(i => (byte)i).ToArray());
        var nz = new Frame(10, 1, Enumerable.Range(1, 254).Select(i => (byte)i).ToArray());
        var got = p.Push(Cat(FrameCodec.Encode(ramp), FrameCodec.Encode(nz)));
        Assert.Equal(2, got.Count);
        AssertSame(ramp, got[0]);
        AssertSame(nz, got[1]);
        AssertCounters(p.Counters, 2, 0, 0, 0, 0);
    }

    [Fact]
    public void SharedFrameVectorsParseFromWire()
    {
        var cases = VectorFiles.Frames().ToList();
        Assert.Equal(7, cases.Count);  // an empty or truncated vector file must fail, not pass vacuously
        foreach (object[] c in cases)
        {
            var p = new FrameParser();
            var got = p.Push(VectorFiles.Hex((string)c[4]));
            Assert.Single(got);
            Assert.Equal((byte)c[1], got[0].Seq);
            Assert.Equal((byte)c[2], got[0].Cmd);
            Assert.Equal(VectorFiles.Hex((string)c[3]), got[0].Payload);
            AssertCounters(p.Counters, 1, 0, 0, 0, 0);
        }
    }
}
