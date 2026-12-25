using System.IO;
using System.IO.Ports;
using System.Management;
using System.Text.RegularExpressions;
using NAudio.Wave;

namespace OpenScope.Streaming;

public sealed record Port(string Name, string Serial)
{
    public override string ToString() => $"{Name} · {Serial}";

    public static Port[] List()
    {
        var ports = new List<Port>();
        using var search = new ManagementObjectSearcher(
            @"SELECT Name, PNPDeviceID FROM Win32_PnPEntity WHERE PNPClass='Ports'");
        using var devices = search.Get();
        foreach (ManagementObject d in devices)
        {
            using (d)
            {
                string id = d["PNPDeviceID"] as string ?? "";
                if (!id.StartsWith(@"USB\VID_2E3C&PID_5740\", StringComparison.OrdinalIgnoreCase)) continue;
                string serial = id.Split('\\').Last();
                var m = Regex.Match(d["Name"] as string ?? "", @"\((COM\d+)\)");
                if (m.Success && Regex.IsMatch(serial, "^[0-9A-Fa-f]{12}$"))
                    ports.Add(new(m.Groups[1].Value, serial));
            }
        }
        return ports.ToArray();
    }
}

sealed class Speaker(AudioMonitor monitor, Func<float> volume) : ISampleProvider
{
    public WaveFormat WaveFormat { get; } = WaveFormat.CreateIeeeFloatWaveFormat(AudioMonitor.OutputRate, 1);
    public int Read(float[] buffer, int offset, int count)
    {
        monitor.Read(buffer.AsSpan(offset, count), volume());
        return count;
    }
}


public sealed class WindowsMonitor(Port device) : IMonitor
{
    public Stream Open()
    {
        var match = Port.List().Where(p => p.Serial == device.Serial).ToArray();
        if (match.Length != 1) throw new IOException("Waiting for the same scope");
        var port = new SerialPort(match[0].Name, 115200)
        {
            ReadTimeout = 100,
            WriteTimeout = 500,
            DtrEnable = true,
            ReadBufferSize = 131072
        };
        try
        {
            port.Open();
            return new ReadAheadStream(new SerialStream(port));
        }
        catch
        {
            port.Dispose();
            throw;
        }
    }

    sealed class SerialStream(SerialPort port) : Stream
    {
        bool fresh = true;
        public override int Read(byte[] data, int offset, int count) => port.Read(data, offset, count);
        public override void Write(byte[] data, int offset, int count)
        {
            if (fresh) { port.DiscardInBuffer(); fresh = false; }
            port.Write(data, offset, count);
        }
        protected override void Dispose(bool disposing)
        {
            if (disposing) port.Dispose();
            base.Dispose(disposing);
        }
        public override bool CanRead => true;
        public override bool CanWrite => true;
        public override bool CanSeek => false;
        public override long Length => throw new NotSupportedException();
        public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
        public override void Flush() { }
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
    }

    public IDisposable Listen(AudioMonitor monitor, Func<float> volume, Action<string> failed)
    {
        var sound = new WasapiOut(NAudio.CoreAudioApi.AudioClientShareMode.Shared, true, 30);
        try
        {
            sound.PlaybackStopped += (_, e) =>
            {
                if (e.Exception != null) failed(e.Exception.Message);
            };
            sound.Init(new Speaker(monitor, volume).ToWaveProvider());
            sound.Play();
            return sound;
        }
        catch
        {
            sound.Dispose();
            throw;
        }
    }
}
