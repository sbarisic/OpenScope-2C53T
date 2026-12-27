// Portable offline filter. Only the Python collector owns the serial port.
using OpenScope.Streaming;
using System.Text.Json;
using static System.Buffers.Binary.BinaryPrimitives;
using System.Diagnostics;

if (args.Length != 7) throw new ArgumentException("wire u8 index session groups source divisor");
var timer=Stopwatch.StartNew();
uint session=uint.Parse(args[3]);
byte groups=byte.Parse(args[4]), source=byte.Parse(args[5]), divisor=byte.Parse(args[6]);
var timeline=new Timeline(session);
var reader=new FrameReader();
using var input=File.OpenRead(args[0]);
using var output=new FileStream(args[1],FileMode.CreateNew,FileAccess.Write,FileShare.Read,65536);
using var index=new StreamWriter(new FileStream(args[2],FileMode.Append));
var buf=new byte[65536];
long wrong=0;
void WriteBlock(Block block)
{
    if (source!=0 && !Wire.PatternMatches(block,source)) wrong++;
    long offset=output.Position;
    output.Write(block.Samples);
    index.WriteLine(JsonSerializer.Serialize(new {first=block.First,offset,count=block.Samples.Length,
        gap=block.Gap,flags=block.Flags,crc=Wire.Crc(block.Samples)}));
}
for (int n;(n=input.Read(buf))>0;)
{
    reader.Feed(buf.AsSpan(0,n),(cmd,p) => {
        if (cmd==Wire.Group) {
            if (groups==0) throw new InvalidDataException("Groups not negotiated");
            foreach (var b in timeline.AcceptGroup(p,groups)) WriteBlock(b);
        } else if (cmd==Wire.Data || cmd==Wire.Compact) {
            if (timeline.Accept(p,cmd==Wire.Compact) is Block block) WriteBlock(block);
        } else if (cmd==Wire.State && p[1]==2 && (ReadUInt32LittleEndian(p.AsSpan(4))!=session ||
                 p[3]!=source || (p.Length>=50 && p[48]!=divisor))) {
            throw new InvalidDataException("Unexpected source or session");
        }
    });
}
output.Flush();
index.Flush();
Console.WriteLine(JsonSerializer.Serialize(new {samples=output.Position, next=timeline.Next,
    gap=timeline.Lost,bad=reader.BadFrames,rejected=timeline.Rejected,wrong,
    decode_ms=timer.ElapsedMilliseconds}));
