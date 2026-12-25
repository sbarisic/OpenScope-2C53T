using Xunit;

namespace OpenScope.Streaming;

public class ReadAheadTests
{
    [Fact]
    public void WrapsWithoutOverwritingUnreadBytes()
    {
        var bytes = new byte[917533];
        new Random(11).NextBytes(bytes);
        using var s = new ReadAheadStream(new MemoryStream(bytes));
        var output = new byte[bytes.Length];
        s.ReadExactly(output, 0, 3);
        Thread.Sleep(20);
        for (int i=3; i<output.Length; i+=1019)
            s.ReadExactly(output, i, Math.Min(1019,output.Length-i));
        Assert.Equal(bytes,output);
        Assert.Equal(0,s.Read(output,0,1));
    }

    sealed class SerialFake() : MemoryStream([1,2,3])
    {
        int calls;
        public override int Read(byte[] data,int offset,int count) => calls++ switch {
            0 => throw new TimeoutException(),
            1 => base.Read(data,offset,count),
            _ => throw new IOException("unplugged")
        };
    }

    [Fact]
    public void TimeoutRetriesAndUnplugDrainsPendingBytes()
    {
        using var s = new ReadAheadStream(new SerialFake());
        var bytes = new byte[3];
        s.ReadExactly(bytes);
        Assert.Equal(new byte[]{1,2,3},bytes);
        Assert.Throws<IOException>(()=>s.Read(bytes,0,3));
    }
}
