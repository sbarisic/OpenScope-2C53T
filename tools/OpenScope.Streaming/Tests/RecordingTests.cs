using Xunit;

namespace OpenScope.Streaming;

public class RecordingTests
{
    [Theory]
    [InlineData(1)]
    [InlineData(4)]
    [InlineData(5)]
    [InlineData(6)]
    public void PatternWrapAndCorruption(byte source)
    {
        byte[] bytes = new byte[512];
        for (int tag = 65535; tag < 65535 + 256; ++tag)
        {
            for (int i = 0; i < bytes.Length; i++)
                bytes[i] = source switch
                {
                    4 => (byte)(tag ^ (i / 8)),
                    5 => (byte)((tag % 4) + (tag / 4 % 2) * 128 + 4 * Math.Min(i % 64, 63 - i % 64)),
                    _ => (byte)(i ^ (i / 256) ^ tag)
                };
            Block b = new((ulong)tag * 512, bytes, 0, 0);
            Assert.True(Wire.PatternMatches(b, source));
            bytes[tag % 512] ^= 0x80;
            Assert.False(Wire.PatternMatches(b, source));
        }
    }

    [Theory]
    [InlineData("\r\n", 16383)]
    [InlineData("\r\n", 16384)]
    [InlineData("\n", 32702)]
    [InlineData("\r", 32704)]
    public async Task ReadbackChecksCanonicalAndReformattedRows(string newline, int headerSize)
    {
        var dir = Directory.CreateTempSubdirectory("openscope-readback-");
        try
        {
            string path = Path.Combine(dir.FullName, "rec");
            var recorder = new Recorder(path, 42, 0, false, 1, 0, null, 2, 2);
            var expected = Enumerable.Range(0,512).Select(i => (byte)(i ^ (i / 256))).ToArray();
            recorder.Add(new Block(0, expected, 0, 255));
            await recorder.Finish("Stopped", 512);
            string file = path + ".jsonl";
            string[] rows = File.ReadAllLines(file);
            rows[0] = rows[0].PadRight(headerSize);
            string valid = string.Join(newline, rows);
            long Check(string text)
            {
                File.WriteAllText(file, text);
                return Qualification.Verify(path, 42, 2, 1);
            }
            Assert.Equal(512, Check(valid));
            Assert.Equal(512, Check(valid.Replace(rows[1], """{ "offset":0, "count":512, "first":0, "type":"data" }""")));
            foreach (string key in new[] { "first", "offset", "count", "next" })
                Assert.Throws<InvalidDataException>(() => Check(valid.Replace($"\"{key}\":", $"\"{key}\":1")));
            Assert.Throws<InvalidDataException>(() => Check(valid + newline + rows[1]));
            Assert.Throws<InvalidDataException>(() => Check(valid.Replace(rows[1], """{"type":"gap"}""")));
            expected[^1] ^= 1;
            File.WriteAllBytes(path + ".u8", expected);
            Assert.Throws<InvalidDataException>(() => Check(valid));
        }
        finally { dir.Delete(true); }
    }
}
