using Xunit;
using static System.Buffers.Binary.BinaryPrimitives;

namespace OpenScope.Streaming;

public class SnapshotTests
{
    static byte[] Payload()
    {
        byte[] p=new byte[1048];
        WriteUInt32LittleEndian(p,0xf0123456);
        p[4]=1; p[5]=0x46;
        WriteUInt16LittleEndian(p.AsSpan(8),1024);
        WriteUInt16LittleEndian(p.AsSpan(10),24);
        WriteUInt32LittleEndian(p.AsSpan(12),125000000);
        WriteUInt32LittleEndian(p.AsSpan(16),320000);
        WriteUInt16LittleEndian(p.AsSpan(20),32);
        WriteUInt16LittleEndian(p.AsSpan(22),1);
        p[24]=255;
        Array.Fill(p,(byte)101,25,1023);
        return p;
    }

    [Fact]
    public void TrustOnlyMeasuredClocksAndSkipHead()
    {
        var p=Payload();
        var a=ScopeSnapshot.Parse(p,1);
        Assert.Equal(0xf0123456u,a.Id);
        Assert.Equal(125000000u,a.Rate);
        Assert.Equal(10,a.MillivoltsPerCode);
        Assert.Equal(1023,a.Samples.Length);
        Assert.All(a.Samples,v=>Assert.Equal(101,v));
        p[5]=0x86;
        Assert.Equal(0u,ScopeSnapshot.Parse(p,1).Rate);
        p[5]=0x30;
        var provisional=ScopeSnapshot.Parse(p,1);
        Assert.True(provisional.Provisional);
        Assert.Equal(0u,provisional.Rate);
        Assert.Equal(10,provisional.MillivoltsPerCode);
        p[5]=2;
        Assert.Equal(0,ScopeSnapshot.Parse(p,1).MillivoltsPerCode);
    }

    [Fact]
    public void RejectsWrongChannelDemoOrMalformedData()
    {
        var p=Payload();
        Assert.Throws<InvalidDataException>(()=>ScopeSnapshot.Parse(p,0));
        Assert.Throws<InvalidDataException>(()=>ScopeSnapshot.Parse(p[..^1],1));
        WriteUInt32LittleEndian(p,0);
        Assert.Throws<InvalidDataException>(()=>ScopeSnapshot.Parse(p,1));
        foreach (var (index,value) in new[]{(5,8),(9,2),(10,22),(11,4),(23,4)})
        {
            var bad=Payload();
            bad[index]=(byte)value;
            Assert.Throws<InvalidDataException>(()=>ScopeSnapshot.Parse(bad,1));
        }
    }

    sealed class FakeMonitor(byte[] data,CancellationTokenSource cancel, byte mask=2) : IMonitor
    {
        public int SettleMs => 0;
        public int Sent;
        public Action<int>? OnRequest;
        public byte Mask => mask;
        public Stream Open()=>new Port(data,this,cancel);
        public IDisposable Listen(AudioMonitor m, Func<float> v, Action<string> f)=>throw new NotSupportedException();

        sealed class Port(byte[] data,FakeMonitor monitor,CancellationTokenSource cancel) : MemoryStream(data)
        {
            public override int Read(byte[] buffer,int offset,int count)
            {
                int n=base.Read(buffer,offset,Math.Min(3,count));
                if (Position==Length) cancel.Cancel();
                return n;
            }
            public override void Write(byte[] buffer,int offset,int count)
            {
                Assert.Equal(monitor.Mask==0 ? Wire.Wrap(0x2a,[]) : Wire.Wrap(0x22,[monitor.Mask]),buffer.AsSpan(offset,count).ToArray());
                monitor.Sent++;
                monitor.OnRequest?.Invoke(monitor.Sent);
            }
        }
    }

    [Theory]
    [InlineData(-1)]
    [InlineData(0)]
    [InlineData(4)]
    [InlineData(5)]
    [InlineData(6)]
    [InlineData(12)]
    [InlineData(22)]
    [InlineData(91)]
    public void FastCh1RequiresHardwareRouteAndAlignedLanes(int changed)
    {
        byte[] left=Payload(), right=Payload();
        left[4]=0;
        Array.Fill(right,(byte)137,25,1023);
        if (changed is >=0 and <91) right[changed]^=(byte)(changed==5 ? 64 : 1);
        byte kind=changed==91 ? (byte)0x91 : (byte)0x94;
        using var cancel=new CancellationTokenSource(2000);
        var monitor=new FakeMonitor([..Wire.Wrap(kind,left),..Wire.Wrap(kind,right)],cancel,0);
        if (changed==91) monitor.OnRequest=_=>cancel.Cancel();
        var reader=new SnapshotReader(monitor,SnapshotReader.FastCh1);
        reader.Run(cancel.Token);
        Assert.Equal(1,monitor.Sent);
        if (changed<0)
        {
            var capture=Assert.IsType<ScopeSnapshot>(reader.Latest);
            Assert.Equal(250000000u,capture.Rate);
            Assert.Null(capture.Second);
            Assert.Equal(2046,capture.Samples.Length);
            Assert.All(capture.Samples,x=>Assert.Equal(101,x));
            Assert.Equal(137,capture.RawLanes!.Second!.Samples[0]);
            Assert.False(capture.AtRail);
            capture.Samples[1]=227; // Derived overshoot alone is not a railed ADC.
            Assert.False(capture.AtRail);
            capture.Samples[1]=101;
            capture.RawLanes.Second.Samples[100]=227;
            Assert.True(capture.AtRail);
        }
        else
        {
            Assert.Null(reader.Latest);
            Assert.Equal(1,reader.Invalid);
        }
    }

    [Fact]
    public void FastCh1MatchesFirmware()
    {
        byte[] left=Payload(), right=Payload();
        left[4]=0;
        for (int i=0;i<1023;i++)
        {
            left[i+25]=(byte)((i*37+13)%224);
            right[i+25]=(byte)((i*73+19)%228);
        }
        using var cancel=new CancellationTokenSource(2000);
        var monitor=new FakeMonitor([..Wire.Wrap(0x94,left),..Wire.Wrap(0x94,right)],cancel,0);
        var reader=new SnapshotReader(monitor,SnapshotReader.FastCh1);
        reader.Run(cancel.Token);
        var snap=Assert.IsType<ScopeSnapshot>(reader.Latest);
        uint hash=2166136261u;
        foreach (byte value in snap.Samples) hash=unchecked((hash^value)*16777619u);
        Assert.Equal(0x768c4e09u,hash);
    }

    [Fact]
    public void FastCh1RetainsBothOriginalLanesInArchive()
    {
        byte[] left=Payload(), right=Payload();
        left[4]=0;
        right[25]=140;
        using var cancel=new CancellationTokenSource(2000);
        byte[] first=[..Wire.Wrap(0x94,left),..Wire.Wrap(0x94,right)];
        left[0]+=2;
        right[0]+=2;
        var monitor=new FakeMonitor([..first,..Wire.Wrap(0x94,left),..Wire.Wrap(0x94,right)],cancel,0);
        var reader=new SnapshotReader(monitor,SnapshotReader.FastCh1);
        var dir=Directory.CreateTempSubdirectory();
        string path=Path.Combine(dir.FullName,"fast.jsonl");
        try
        {
            monitor.OnRequest=n=>{ if (n==2) Assert.True(reader.Record(path,reader.Connection)); };
            reader.Run(cancel.Token);
            var row=System.Text.Json.JsonSerializer.Deserialize<System.Text.Json.JsonElement>(File.ReadAllLines(path)[1]);
            Assert.True(row.GetProperty("pairedCh1").GetBoolean());
            Assert.Equal(125000000,row.GetProperty("rate").GetInt32());
            Assert.Equal(left[25..],row.GetProperty("first").GetProperty("samples").GetBytesFromBase64());
            Assert.Equal(right[25..],row.GetProperty("second").GetProperty("samples").GetBytesFromBase64());
        }
        finally { dir.Delete(true); }
    }

    [Theory]
    [InlineData(-1)]
    [InlineData(0)]
    [InlineData(4)]
    [InlineData(5)]
    [InlineData(6)]
    [InlineData(12)]
    [InlineData(22)]
    public void PairedViewsRequireSameAcquisition(int changed)
    {
        byte[] left=Payload(), right=Payload();
        left[4]=0;
        right[25]=120;
        if (changed>=0) right[changed]^=(byte)(changed==5 ? 64 : 1);
        using var cancel=new CancellationTokenSource(2000);
        var monitor=new FakeMonitor([..Wire.Wrap(0x91,left),..Wire.Wrap(0x91,right)],cancel,3);
        var reader=new SnapshotReader(monitor,SnapshotReader.Pair);
        reader.Run(cancel.Token);
        Assert.Equal(1,monitor.Sent);
        if (changed<0)
        {
            Assert.Equal(1,reader.Unique);
            Assert.Equal(101,reader.Latest!.Samples[0]);
            Assert.Equal(120,reader.Latest.Second!.Samples[0]);
        }
        else
        {
            Assert.Equal(1,reader.Invalid);
            Assert.Null(reader.Latest);
        }
    }

    [Theory]
    [InlineData(true,false)]
    [InlineData(false,false)]
    [InlineData(false,true)]
    public void CaptureRecordingKeepsPairsAndStopsOnFailure(bool fail, bool exists)
    {
        var dir=Directory.CreateTempSubdirectory("openscope-capture-");
        try
        {
            string path=Path.Combine(dir.FullName,"captures.scope.jsonl");
            if (exists) File.WriteAllText(path,"original");
            byte[] Pair(byte id)
            {
                byte[] p=Payload(), q=Payload();
                p[0]=q[0]=id;
                p[4]=0; p[7]=3; q[7]=4;
                q[25]=13;
                return [..Wire.Wrap(0x91,p),..Wire.Wrap(0x91,q)];
            }
            byte[] last=Pair(8);
            if (fail) last[^1]^=1;
            using var cancel=new CancellationTokenSource(3000);
            var monitor=new FakeMonitor([..Pair(1),..Pair(1),..Pair(2),..last],cancel,3);
            var reader=new SnapshotReader(monitor,SnapshotReader.Pair);
            monitor.OnRequest=n=>
            {
                if (n!=2) return;
                Assert.True(reader.CanRecord);
                Assert.False(reader.Record(path,reader.Connection-1));
                Assert.True(reader.Record(path,reader.Connection));
                Assert.False(reader.Record(path,reader.Connection));
            };
            reader.Run(cancel.Token);
            Assert.False(reader.Recording);
            Assert.False(reader.CanRecord);
            Assert.Equal(fail ? 2 : 3,reader.Unique);
            if (exists)
            {
                Assert.Equal("original", File.ReadAllText(path));
                Assert.Contains("failed", reader.FileStatus);
                return;
            }
            var rows=File.ReadAllLines(path).Select(line=>
                System.Text.Json.JsonSerializer.Deserialize<System.Text.Json.JsonElement>(line)).ToArray();
            Assert.Equal(fail ? 3 : 4,rows.Length);
            Assert.False(rows[0].GetProperty("continuous").GetBoolean());
            Assert.Equal(0xf0123402u,rows[1].GetProperty("id").GetUInt32());
            Assert.Equal(125000000,rows[1].GetProperty("rate").GetInt32());
            var first=rows[1].GetProperty("first");
            var second=rows[1].GetProperty("second");
            Assert.Equal(3,first.GetProperty("range").GetInt32());
            Assert.Equal(4,second.GetProperty("range").GetInt32());
            Assert.Equal(1023,first.GetProperty("samples").GetBytesFromBase64().Length);
            Assert.Equal(13,second.GetProperty("samples").GetBytesFromBase64()[0]);
            Assert.Equal(fail ? "Disconnected" : "Stopped",rows[^1].GetProperty("reason").GetString());
            Assert.Equal(0,rows[^1].GetProperty("queueDrops").GetInt32());
            Assert.Equal(fail ? 0 : 2,rows[^1].GetProperty("skippedCommits").GetInt32());
            Assert.Equal(fail ? 0 : 2,reader.Skipped);
            Assert.Equal(rows.Length-2,rows[^1].GetProperty("records").GetInt32());
        }
        finally { dir.Delete(true); }
    }

    [Fact]
    public void BusyReplyCannotCountOneAcquisitionTwice()
    {
        var frame=Wire.Wrap(0x91,Payload());
        using var cancel=new CancellationTokenSource(2000);
        var monitor=new FakeMonitor([..frame,..Wire.Wrap(0x82,[7]),..frame],cancel);
        var reader=new SnapshotReader(monitor,1);
        reader.Run(cancel.Token);
        Assert.Equal(3,monitor.Sent);
        Assert.Equal(1,reader.Unique);
        Assert.NotNull(reader.Latest);
        Assert.Equal(0,reader.Invalid);
    }

    [Theory]
    [InlineData(true)]
    [InlineData(false)]
    public void FragmentedReadNeverJoinsRecords(bool corrupt)
    {
        var frame=Wire.Wrap(0x91,Payload());
        var last=frame.ToArray();
        if (corrupt) last[^1]^=1;
        using var cancel=new CancellationTokenSource(2000);
        var monitor=new FakeMonitor([1,2,3,4,5,..Wire.Wrap(0x82,[7]),..frame,..last],cancel);
        var reader=new SnapshotReader(monitor,1);
        reader.Run(cancel.Token);
        Assert.Equal(3,monitor.Sent);
        Assert.Equal(1,reader.Unique);
        Assert.Equal(corrupt?1:0,reader.Invalid);
        Assert.Equal(corrupt,reader.Latest==null);
    }
}
