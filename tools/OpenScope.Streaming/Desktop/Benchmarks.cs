using System.IO;
using System.Text.Json;
using System.Windows;
using Microsoft.Win32;
using NAudio.CoreAudioApi;

namespace OpenScope.Streaming;

public partial class MainWindow
{
    static readonly string Store = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
        "OpenScope", "qualified.json");
    readonly List<Qualification> qualified = LoadResults();
    bool testing;
    string diskRoot = LastDrive();
    static string LastDrive()
    {
        try
        {
            string root = File.ReadAllText(Store + ".drive");
            if (Path.IsPathFullyQualified(root) && Path.GetPathRoot(root) == root && Directory.Exists(root))
                return root;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        return Path.GetPathRoot(Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments)) ?? "";
    }
    readonly List<long> ages = [];
    long previousDraw, longestPause, pendingTrace;
    int ActiveRate => (int)(link?.Rate ?? Wire.Rate);
    int Seconds => new[] {30,600,1800}[Duration.SelectedIndex];
    byte Requested => Rates.SelectedIndex <= 0 ? (byte)50 : (byte)(51 - Rates.SelectedIndex);
    // The automatic rate callback runs off the dispatcher thread.
    volatile Workload chart=Workload.Plot;
    Workload Features(bool disk) => (disk ? Workload.Disk : 0) |
        (ShowTrace.IsChecked == true ? chart : 0) |
        (Listen.IsChecked == true && Source.SelectedIndex != 3 ? Workload.Audio : 0);

    static List<Qualification> LoadResults()
    {
        try { return JsonSerializer.Deserialize<List<Qualification>>(File.ReadAllText(Store)) ?? []; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException) { return []; }
    }

    string Profile(Port port)
    {
        string endpoint;
        try
        {
            using var enumerator = new MMDeviceEnumerator();
            using var device = enumerator.GetDefaultAudioEndpoint(DataFlow.Render, Role.Multimedia);
            endpoint = device.ID;
        }
        catch { endpoint = "no-output"; }
        string detector=Tuning.Mode==AudioMode.Direct ? "" : "|"+Tuning.Mode;
        return $"{Environment.MachineName}|{port.Serial}|{port.Name}|{GetType().Module.ModuleVersionId}|{typeof(Link).Module.ModuleVersionId}|{diskRoot}|{endpoint}{detector}";
    }

    RadioTuning Tuning
    {
        get
        {
            if (Source.SelectedIndex is not (0 or 1) || Detector.SelectedIndex<=0) return default;
            const System.Globalization.NumberStyles style=System.Globalization.NumberStyles.AllowDecimalPoint;
            string text=Carrier.Text.Trim();
            if (!double.TryParse(text,style,System.Globalization.CultureInfo.CurrentCulture,out double khz))
                double.TryParse(text,style,System.Globalization.CultureInfo.InvariantCulture,out khz);
            return new((AudioMode)Detector.SelectedIndex,khz*1000);
        }
    }

    bool CheckTuning()
    {
        // Auto must be valid at its compatibility rate on every reconnect.
        double rate=(double)Wire.Clock/Requested;
        if (Tuning.ValidFor(rate)) return true;
        Status.Text=$"Carrier must be 12 to {rate/2000-12:0.###} kHz for this rate";
        Carrier.Focus();
        Carrier.SelectAll();
        return false;
    }

    Link NewLink(Port port, bool bench)
    {
        var wanted = Features(PlanDisk.IsChecked == true);
        string profile = Profile(port);
        var tuning=Tuning;
        var l = new Link(new WindowsMonitor(port), (byte)Ranges.SelectedIndex, (byte)Coupling.SelectedIndex,
            (byte)Source.SelectedIndex, Requested) {
            Tuning = tuning, Profile = profile, TraceEnabled = (wanted & (Workload.Plot|Workload.Spectrum))!=0,
            AudioEnabled = wanted.HasFlag(Workload.Audio), Volume = bench ? 0 : (float)Volume.Value
        };
        if (Rates.SelectedIndex == 0)
            l.AutoDivisor = fw => Qualification.Choose(qualified,l.Profile,fw,
                (wanted & Workload.Disk) | (l.AudioEnabled ? Workload.Audio : 0) |
                (l.TraceEnabled ? chart : 0));
        return l;
    }

    void Preview()
    {
        double rate = Wire.Clock / (double)Requested * (Source.SelectedIndex == 3 ? 1.2 : 1);
        string size = PlanDisk.IsChecked == true && Rates.SelectedIndex > 0 ? $" · {rate*Seconds/1e6:N0} MB raw plus index" : "";
        Advice.Text = (Rates.SelectedIndex == 0 ? "Auto · compatibility rate until qualified" : Requested < 13 ? "* Compression needed for sustained capture" : "Manual · native sampling")
            + $"    {Features(PlanDisk.IsChecked == true)}{size}    ·    30 min on FPGA test qualifies Auto";
    }

    void ShowQualification(Link l)
    {
        if (!l.Running) { Advice.Text = "Waiting for rate confirmation"; return; }
        var mode = Features(l.Writer != null || PlanDisk.IsChecked == true);
        bool covered = qualified.Any(q => q != null && q.Profile == l.Profile && q.Firmware == l.BuildToken &&
            q.Divisor == l.Divisor && (q.Workload & mode) == mode);
        string state = covered ? "Qualified" : l.Divisor == 50 ? "Compatibility rate" : "Unqualified for these features";
        Advice.Text = $"{(Rates.SelectedIndex == 0 ? "Auto" : "Manual")} · {state} · {mode}" +
            (l.Divisor < 13 ? " · Needs compressible input" : "") +
            (l.Missing > 0 ? (l.Writer != null ? " · Gaps marked, rate locked" : " · Gaps detected, try a lower rate") :
                l.Writer != null && !covered ? " · Recording rate locked" : "");
    }

    void OnRendering(object? sender, EventArgs args)
    {
        if (pendingTrace == 0 || !IsVisible || WindowState == WindowState.Minimized) return;
        long stamp = pendingTrace;
        pendingTrace = 0;
        long now = Environment.TickCount64;
        if (previousDraw != 0) longestPause = Math.Max(longestPause, now - previousDraw);
        previousDraw = now;
        ages.Add(now - stamp);
    }

    async void RunBenchmark(object sender, RoutedEventArgs args)
    {
        if (testing) { cancel?.Cancel(); return; }
        if (cancel != null || Devices.SelectedItem is not Port port) { Status.Text = "Select an idle scope"; return; }
        if (!CheckTuning()) return;
        bool disk = PlanDisk.IsChecked == true;
        Workload mode = Features(disk);
        if (mode == 0) { Advice.Text = "Enable a consumer first"; return; }
        var pick = new OpenFolderDialog { Title = "Save benchmark report and optional recording" };
        if (pick.ShowDialog(this) != true) return;
        if (disk) diskRoot = Path.GetPathRoot(pick.FolderName) ?? "";
        string stem = Path.Combine(pick.FolderName, $"CH1-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}");
        int seconds = Seconds;
        byte source = (byte)Source.SelectedIndex;
        if (source == 3 && disk) { Status.Text = "Disable disk for MCU margin tests"; return; }
        bool plot = (mode & (Workload.Plot|Workload.Spectrum))!=0, audio = mode.HasFlag(Workload.Audio);
        testing = true;
        ages.Clear();
        longestPause = previousDraw = pendingTrace = 0;
        if (plot) System.Windows.Media.CompositionTarget.Rendering += OnRendering;
        Connect.IsEnabled = Scan.IsEnabled = Devices.IsEnabled = Ranges.IsEnabled = Coupling.IsEnabled =
            Rates.IsEnabled = Source.IsEnabled = Listen.IsEnabled = ShowTrace.IsEnabled =
            SpanBox.IsEnabled = SpectrumZoom.IsEnabled = TuningControls.IsEnabled = Duration.IsEnabled = PlanDisk.IsEnabled = false;
        Benchmark.Content = "Cancel benchmark";
        var l = link = NewLink(port,true);
        using var cts = cancel = new CancellationTokenSource();
        var token = cts.Token;
        string? failure = null;
        uint session = 0;
        long saved = 0, p95 = 0;
        double elapsed = 0, actual = 0;
        bool completed = false;
        try
        {
            work = Task.Run(() => l.Run(token));
            try
            {
                for (int i = 0; i < 80 && !l.Running && !work.IsCompleted; i++) await Task.Delay(100,token);
                if (!l.Running) throw new IOException(l.Status);
                session = l.Session;
                if (disk)
                {
                    if (new DriveInfo(diskRoot).AvailableFreeSpace < l.Rate * seconds * 1.4 + 16000000)
                        throw new IOException("Insufficient disk space");
                    l.Record(stem,session);
                    if (l.Writer == null) throw new IOException("Recorder unavailable");
                }
                if (plot) previousDraw = Environment.TickCount64;
                var start = l.Received;
                var clock = System.Diagnostics.Stopwatch.StartNew();
                while (clock.Elapsed.TotalSeconds < seconds)
                {
                    await Task.Delay(125,token);
                    if (!l.Running || session != l.Session || disk && l.Writer == null)
                        throw new IOException("Session or recorder interrupted");
                    if (plot && WindowState == WindowState.Minimized)
                        throw new IOException("Keep the trace visible during qualification");
                    Advice.Text = $"{mode} · {clock.Elapsed:mm\\:ss} / {TimeSpan.FromSeconds(seconds):mm\\:ss} · {l.Throughput:N0} S/s · max read interval {l.WorstReadMs} ms";
                }
                if (plot) longestPause = Math.Max(longestPause, Environment.TickCount64 - previousDraw);
                elapsed = clock.Elapsed.TotalSeconds;
                actual = (l.Received - start) / elapsed;
                completed = true;
            }
            finally
            {
                if (plot) System.Windows.Media.CompositionTarget.Rendering -= OnRendering;
                cts.Cancel();
                await work;
            }
            if (disk) saved = await Task.Run(() => Qualification.Verify(stem,session,l.Divisor,source));
        }
        catch (OperationCanceledException) { failure = "Cancelled"; }
        catch (Exception ex) { failure = ex.GetBaseException().Message; }
        try
        {
            ages.Sort();
            if (ages.Count > 0) p95 = ages[(ages.Count - 1)*95/100];
            bool pass = completed && failure == null && session == l.Session && l.CleanStop &&
                l.FinalSamples == l.Received && l.SourceLoss == 0 && l.QueueLoss == 0 && l.DeviceFaults == 0 &&
                l.Missing == 0 && l.Bad == 0 && l.PatternErrors == 0 && l.DiskLoss == 0 && !l.WriterFailed &&
                Math.Abs(actual/l.Rate-1) < 0.01 && (!disk || saved >= seconds*l.Rate*0.99) &&
                (!plot || ages.Count > seconds && p95 <= 100 && longestPause < 1000) &&
                (!audio || l.AudioError == "" && l.Monitor is {Underruns:0,Overruns:0} m && m.Played >= (seconds-1)*AudioMonitor.OutputRate*0.99);
            bool promote = pass && source == 1 && seconds >= 1800 && l.Version == 2 && l.BuildToken != 0;
            var result = new Qualification(l.Profile,l.BuildToken,mode,l.Divisor);
            string report = stem + ".benchmark.json";
            await File.WriteAllTextAsync(report,JsonSerializer.Serialize(new {
                result, source, session, seconds, elapsed, l.Tuning, actual, l.Rate, pass, promote, failure,
                l.Version, l.Received, l.Missing, l.Bad, l.PatternErrors, l.DiskLoss, l.WriterPeak, saved, l.WorstReadMs,
                l.AudioError, l.Monitor?.Played, l.Monitor?.Underruns, l.Monitor?.Overruns, p95, longestPause, presented = ages.Count,
                l.DataBytes, l.GroupedBlocks, l.RepeatBlocks, l.StepBlocks, l.SlopeBlocks, l.RepackedBlocks,
                l.Counters, l.CleanStop, l.SourceLoss, l.QueueLoss, l.DeviceFaults, l.FinalSamples
            },new JsonSerializerOptions { WriteIndented = true }));
            if (promote || completed && !pass && source == 1)
            {
                qualified.RemoveAll(q => q == null || q == result ||
                    (!pass && q.Profile == result.Profile && q.Firmware == result.Firmware &&
                     q.Divisor == result.Divisor && (q.Workload & mode) == mode));
                if (promote) qualified.Add(result);
                Directory.CreateDirectory(Path.GetDirectoryName(Store)!);
                File.WriteAllText(Store,JsonSerializer.Serialize(qualified));
                if (promote && disk) File.WriteAllText(Store + ".drive",diskRoot);
            }
            Status.Text = promote ? "Qualified for Auto" : pass ? "Check passed" : "Check incomplete or failed";
            Footer.Text = $"{failure}  {report}";
        }
        catch (Exception ex) { Status.Text = "Report error"; Footer.Text = ex.Message; }
        finally
        {
            testing = false;
            link = null;
            cancel = null;
            Benchmark.Content = "Run benchmark";
            Connect.IsEnabled = Scan.IsEnabled = Devices.IsEnabled = Ranges.IsEnabled = Coupling.IsEnabled =
                Rates.IsEnabled = Source.IsEnabled = Listen.IsEnabled = ShowTrace.IsEnabled =
                SpanBox.IsEnabled = SpectrumZoom.IsEnabled = TuningControls.IsEnabled = Duration.IsEnabled = PlanDisk.IsEnabled = true;
            Record.IsEnabled = false;
            Record.Content = "Record raw";
        }
    }
}
