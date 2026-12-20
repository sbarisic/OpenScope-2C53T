using static System.Buffers.Binary.BinaryPrimitives;
using Xunit;

namespace OpenScope.Streaming;

// Opt-in, accelerated PC data-path run. No serial device or sound card.
// Copy through the actual wire parser, raw writer, and 48 kHz resampler.
public class Soak
{
    [Fact]
    public async Task SamplePipeline()
    {
        ulong count = Environment.GetEnvironmentVariable("CH1_SOAK") == "1" ? 450000000UL : 250000UL;
        string stem = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString());
        var recorder = new Recorder(stem, 123, 3, true, 1);
        var timeline = new Timeline(123);
        var parser = new FrameReader();
        var speaker = new AudioMonitor();
        var audio = new float[480];
        ulong played = 0;
        var p = new byte[540];
        p[0] = 1;
        p[1] = 4;
        WriteUInt32LittleEndian(p.AsSpan(4), 123);
        WriteUInt32LittleEndian(p.AsSpan(20), 123);
        void Consume(byte cmd, byte[] payload)
        {
            var b = timeline.Accept(payload)!;
            if (cmd != Wire.Data || !Wire.PatternMatches(b)) throw new InvalidDataException();
            recorder.Add(b);
            speaker.Add(b);
            while (timeline.Next >= played + 30000)
            {
                speaker.Read(audio, 0.2f);
                played += 2500;
            }
        }
        try
        {
            for (ulong first = 0; first < count; first += 512)
            {
                int n = (int)Math.Min(512UL, count - first);
                WriteUInt16LittleEndian(p.AsSpan(2), (ushort)n);
                WriteUInt64LittleEndian(p.AsSpan(8), first);
                WriteUInt32LittleEndian(p.AsSpan(16), (uint)(first / 512));
                for (int i = 0; i < n; i++) p[24 + i] = (byte)((int)(first / 512) ^ i ^ (i >> 8));
                WriteUInt32LittleEndian(p.AsSpan(n + 24), Wire.Crc(p.AsSpan(0, n + 24)));
                parser.Feed(Wire.Wrap(Wire.Data, p.AsSpan(0, n + 28)), Consume);
            }
            await recorder.Finish("complete", timeline.Next);
            Assert.Equal(count, timeline.Next);
            Assert.Equal(0UL, timeline.Lost);
            Assert.Equal(0, recorder.QueueDrops);
            Assert.Equal(0, parser.BadFrames);
            Assert.Equal(0, speaker.Overruns + speaker.Underruns);
            using var raw = File.OpenRead(stem + ".u8");
            Assert.Equal((long)count, raw.Length);
            var bytes = new byte[512];
            for (long offset = 0; offset < (long)count; offset += 512)
            {
                int n = (int)Math.Min(512, raw.Length - offset);
                raw.ReadExactly(bytes, 0, n);
                for (int i = 0; i < n; i++)
                    if (bytes[i] != (byte)((int)(offset / 512) ^ i ^ (i >> 8)))
                        throw new InvalidDataException($"Mismatch at {offset + i}");
            }
        }
        finally
        {
            if (!recorder.Completion.IsCompleted) await recorder.Finish("failed", null);
            File.Delete(stem + ".u8");
            File.Delete(stem + ".jsonl");
        }
    }
}