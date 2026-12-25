using System.Windows.Controls;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.Win32;

namespace OpenScope.Streaming;

public partial class MainWindow : Window
{
    [STAThread]
    public static void Main() => new Application().Run(new MainWindow());

    static readonly int[] SpansUs = [10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 250000];
    readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromMilliseconds(80) };
    Link? link;
    CancellationTokenSource? cancel;
    Task? work;
    bool exiting;
    public MainWindow()
    {
        InitializeComponent();
        SpanBox.ItemsSource = SpansUs.Select(t => t < 1000 ? $"{t} µs" : $"{t/1000} ms").Append("Spectrum");
        SpanBox.SelectionChanged += (_,_) =>
        {
            chart = SpanBox.SelectedIndex==SpansUs.Length ? Workload.Spectrum : Workload.Plot;
            EdgeLock.Visibility = chart==Workload.Plot ? Visibility.Visible : Visibility.Collapsed;
            SpectrumZoom.Visibility = chart==Workload.Spectrum ? Visibility.Visible : Visibility.Collapsed;
        };
        SpanBox.SelectedIndex = Array.IndexOf(SpansUs, 20000);
        Rates.Items.Add("Auto");
        for (int d = 50; d >= 2; d--) Rates.Items.Add($"{Wire.Clock / (1000.0*d):0.###} kS/s{(d < 13 ? " *" : "")}");
        Rates.SelectedIndex = 0;
        Ranges.ItemsSource = Enumerable.Range(0, Ch1Scale.Count).Select(Ch1Scale.RangeLabel);
        Ranges.SelectedIndex = 8;
        Ranges.SelectionChanged += (_, _) => Draw([]);
        Coupling.SelectionChanged += (_, _) => Draw([]);
        Source.SelectionChanged += (_, _) => SelectSource();
        Detector.SelectionChanged += (_, _) => CarrierGroup.Visibility =
            Detector.SelectedIndex==0 ? Visibility.Collapsed : Visibility.Visible;
        SetupShell();
        Loaded += Refresh;
        timer.Tick += (_, _) => Tick();
        timer.Start();
        Closed += (_,_) =>
        {
            timer.Stop();
            SetRendering(false);
        };
        Closing += async (_, e) =>
        {
            reviewOpen?.Cancel();
            Review.StopPlayback();
            if (work is not { IsCompleted: false }) return;
            e.Cancel = true;
            if (exiting) return;
            exiting = true;
            cancel?.Cancel();
            try { await work; } catch(Exception ex) { Status.Text=ex.Message; }
            _ = Dispatcher.BeginInvoke(Close);
        };
    }

    async void Refresh(object sender, RoutedEventArgs e)
    {
        Scan.IsEnabled = Connect.IsEnabled = false;
        try
        {
            var ports = await Task.Run(Port.List);
            Devices.ItemsSource = ports;
            if (ports.Length == 1) Devices.SelectedIndex = 0;
            Status.Text = ports.Length == 0 ? "No OpenScope USB port found" : "Ready";
        }
        catch (Exception ex) { Status.Text = ex.Message; }
        finally { Scan.IsEnabled = Connect.IsEnabled = true; }
    }

    async void ToggleLink(object sender, RoutedEventArgs e)
    {
        if (testing) return;
        if (cancel != null) { cancel.Cancel(); Connect.IsEnabled = false; return; }
        if (Devices.SelectedItem is not Port port) { Status.Text = "Select a scope first"; return; }
        if (Navigation.SelectedIndex==3) { Status.Text="Choose an instrument to connect.";return; }
        Review.StopPlayback();
        cancel=new();
        Scan.IsEnabled=Devices.IsEnabled=false;
        Connect.Content="Disconnect";
        var token=cancel.Token;
        try {
            work=RunConnected(port,new WindowsMonitor(port),token);
            await work;
        }
        catch(OperationCanceledException) when(token.IsCancellationRequested) {}
        catch(Exception ex) {Status.Text=ex.Message;}
        finally {
            cancel.Dispose();
            cancel=null;
            Connect.Content="Connect";
            Connect.IsEnabled=Scan.IsEnabled=Devices.IsEnabled=true;
            if(token.IsCancellationRequested)Status.Text="Disconnected";
            if(Navigation.SelectedIndex<0)Navigation.SelectedIndex=2;
            if(Navigation.SelectedIndex==3)DisplayPage(3);
        }
    }

    async void ToggleRecording(object sender, RoutedEventArgs e)
    {
        var current = link;
        if (current == null) return;
        if (current.Writer != null) { await current.CloseFile("Saved"); return; }
        uint session = current.Session;
        var picker = new SaveFileDialog { Filter = "Unsigned CH1 samples|*.u8", FileName = $"CH1-{DateTime.Now:yyyyMMdd-HHmmss}.u8" };
        if (picker.ShowDialog(this) == true && current == link && current.Running)
        {
            string stem = System.IO.Path.ChangeExtension(picker.FileName, null)!;
            if (System.IO.File.Exists(stem + ".u8") || System.IO.File.Exists(stem + ".jsonl"))
            {
                current.FileStatus = "File already exists. Choose a new name.";
                return;
            }
            diskRoot = System.IO.Path.GetPathRoot(stem) ?? "";
            if (Devices.SelectedItem is Port port) current.Profile = Profile(port);
            current.Record(stem, session);
        }
    }

    bool rendering;
    long nextFrame;

    void SetRendering(bool enabled)
    {
        if (rendering==enabled) return;
        rendering=enabled;
        nextFrame=0;
        if (enabled) CompositionTarget.Rendering+=PresentTrace;
        else CompositionTarget.Rendering-=PresentTrace;
    }

    // Follow the compositor up to 60 Hz. Skip missed deadlines and
    // always use the latest complete record. No queue of draw requests.
    void PresentTrace(object? sender, EventArgs args)
    {
        if (!IsVisible || WindowState==WindowState.Minimized) return;
        long now=((RenderingEventArgs)args).RenderingTime.Ticks;
        const long interval=TimeSpan.TicksPerSecond/60;
        if (now+TimeSpan.TicksPerMillisecond<nextFrame) return;
        nextFrame=nextFrame==0 || now-nextFrame>=interval ? now+interval : nextFrame+interval;
        if (SnapshotMode) DrawSnapshot();
        else if (link is { Running:true, TraceEnabled:true } live) DrawLatest(live);
    }

    void Tick()
    {
        UpdateShell();
        if(switching || instrument<0 || meter!=null || (cancel==null && Navigation.SelectedIndex is 2 or 3)) {
            SetRendering(false);return;
        }
        SetRendering(LivePanel.IsVisible && WindowState!=WindowState.Minimized &&
            (snapshots!=null || link is { Running:true } && ShowTrace.IsChecked==true));
        if (SnapshotMode) { if (!rendering && LivePanel.IsVisible) DrawSnapshot(); return; }
        Level.Text = $"{Volume.Value:P0}";
        var l = link;
        if (l == null) { displayHistory = []; Draw([]); if (!testing) Preview(); return; }
        l.AudioEnabled = Listen.IsChecked == true;
        l.TraceEnabled = ShowTrace.IsChecked == true;
        if (!testing) ShowQualification(l);
        Status.Text = l.Status;
        l.Volume = !testing && Listen.IsChecked == true ? (float)Volume.Value : 0;
        Record.IsEnabled = !testing && l.Running && SourceId != 3;
        Record.Content = l.Writer == null ? "Record raw" : "Stop recording";
        Stats.Text = $"Samples {l.Received:N0}    Lost {l.Missing:N0}    Invalid {l.Bad + l.PatternErrors:N0}    Audio underruns {l.Monitor?.Underruns ?? 0}    Disk loss {l.DiskLoss + (l.Writer?.QueueDrops ?? 0)}";
        // Device counters overlap the absolute-index gap count and can
        // arrive a status interval later. Keep them separate from Lost.
        string cause = l.Version == 2 && (l.SourceLoss > 0 || l.QueueLoss > 0)
            ? $"Device losses    FPGA {l.SourceLoss:N0}    USB queue {l.QueueLoss:N0}" : "";
        Footer.Text = string.Join("    ", new[] { tuneError, l.AudioError, cause, l.FileStatus }.Where(s => s.Length > 0));
        Footer.ToolTip = Footer.Text;
        Stats.ToolTip = l.Counters is {Length: >= 8} c
            ? $"Blocks read {c[0]:N0}    FPGA compressed {c[4]:N0}    Peak queue {c[3]:N0} slots\n" +
              $"Longest SPI read {c[1]/240.0:N1} µs    Packing {c[2]/240.0:N1} µs    USB gap {c[6]/240.0:N1} µs"
            : null;
        Hint.Text = l.Running
            ? $"{l.Throughput:N0} S/s  ·  {l.DataBytesPerSecond/1000.0:N0} kB/s data"
            : "Waiting for stream";
        if (l.Running && l.DataBytesPerSecond > 0 && l.Version == 2)
            Hint.Text += $"  ·  {(double)l.Throughput / l.DataBytesPerSecond:0.00}×";
        if (LivePanel.IsVisible && !rendering && WindowState!=WindowState.Minimized) DrawLatest(l);
    }

    // The UI consumes these immutable block references synchronously.
    // Once the quarter-second history fills, its length stays constant.
    Block[] displayHistory = [];

    void DrawLatest(Link l)
    {
        uint session;
        double? factoryZero;
        long snapshotStamp;
        lock (l.Gate)
        {
            int count = l.Running && l.TraceEnabled ? l.Trace.Count : 0;
            if (count == 0) displayHistory = [];
            else
            {
                if (displayHistory.Length != count) displayHistory = new Block[count];
                l.Trace.CopyTo(displayHistory, 0);
            }
            session = l.Session;
            factoryZero = l.FactoryZero;
            snapshotStamp = l.LatestTrace;
        }
        Draw(displayHistory, session, factoryZero);
        if (testing && l.Running && l.TraceEnabled && displayHistory.Length != 0)
            pendingTrace = snapshotStamp;
    }

    uint referenceSession;
    double? dcZero;

    void SetZero(object sender, RoutedEventArgs e)
    {
        if (link is not { Running: true } current) return;
        lock (current.Gate)
        {
            if (current.Session != referenceSession) return;
            // Require at least 100 ms of contiguous data. A railed input
            // cannot establish a useful ground reference.
            var mean = Ch1Scale.RecentMean(current.Trace.ToArray(), (int)current.Rate / 10, (int)current.Rate);
            if (mean is > 0 and < 255) dcZero = mean;
        }
    }

    Ch1Scale DrawScale(Block[] history, int w, int h, double? dcReference)
    {
        bool analog = SourceId == 0, ac = Coupling.SelectedIndex == 1;
        double? mean = analog ? Ch1Scale.RecentMean(history, ac ? 1 : ActiveRate / 10, ActiveRate) : null;
        double? zero = ac ? mean : dcReference;
        var scale = new Ch1Scale(Ranges.SelectedIndex, zero ?? 127.5);
        DrawAxis(scale, analog, w, h);
        Rate.Text = link is { Running:true } l ? $"{l.Rate/1000:0.###} kS/s    ·    8-bit    ·    V{l.Version}" : "8-bit";
        Readings.Text = analog ? "CH1    " + Ch1Scale.RangeLabel(scale.Range) : "Digital test pattern";
        Zero.Visibility = analog && !ac ? Visibility.Visible : Visibility.Collapsed;
        Zero.IsEnabled = analog && !ac && mean is > 0 and < 255;
        ZeroLine.Visibility = analog && zero.HasValue ? Visibility.Visible : Visibility.Hidden;
        ZeroLine.X2 = w;
        ZeroLine.Y1 = ZeroLine.Y2 = h * Ch1Scale.HeightFraction(scale.Zero);
        Reference.Text = !analog ? "Generated signal" :
            ac ? "AC · Relative to recent average" :
            dcZero.HasValue ? "DC · Manual zero for this session" :
            dcReference.HasValue ? "DC · Factory zero" : "DC · Apply 0 V to set the reference";
        return scale;
    }

    (Ch1Scale Upper, bool Analog, int Width, int Height, Ch1Scale? Lower) traceAxis;

    // Keep ticks anchored to zero even with an asymmetric input span.
    // The full converter range stays visible, including both clipping rails.
    void DrawAxis(Ch1Scale scale, bool analog, int w, int h, Ch1Scale? second = null)
    {
        // Spectrum replaces the grid and hides Axis. Always restore it
        // on the first frame back, even with the same voltage scale.
        var key = (scale, analog, w, h, second);
        if (Axis.Visibility == Visibility.Visible && traceAxis == key) return;
        traceAxis = key;
        CarrierLine.Visibility=Visibility.Hidden;
        SpectrumAxis.Visibility=Visibility.Hidden;
        Axis.Visibility=Visibility.Visible;
        int visible = 0;
        var grid = new StreamGeometry();
        using (var c = grid.Open())
        {
            for (int i = 0; i <= 10; i++)
            {
                c.BeginFigure(new(w * i / 10.0, 0), false, false);
                c.LineTo(new(w * i / 10.0, h), true, false);
            }
            void Ticks(Ch1Scale scale, bool analog, double top, double height)
            {
                for (int div = -8; div <= 8; div++)
                {
                    double y = height * Ch1Scale.HeightFraction(scale.Zero + div * 32);
                    if (y < 0 || y > height) continue;
                    y += top;
                    c.BeginFigure(new(0, y), false, false);
                    c.LineTo(new(w, y), true, false);
                    if (div % 2 != 0 || (second.HasValue && Math.Abs(y-h/2.0)<11)) continue;
                    if (visible == Axis.Children.Count)
                        Axis.Children.Add(new TextBlock { Width = 83, TextAlignment = TextAlignment.Right });
                    var tick = (TextBlock)Axis.Children[visible++];
                    tick.Visibility = Visibility.Visible;
                    tick.Text = analog ? Ch1Scale.Format(scale.Span(div * 32)) : $"{50 + div * 12.5:0}%";
                    Canvas.SetTop(tick, Math.Clamp(y - 9, top, top + Math.Max(0, height - 18)));
                }
            }
            if (second is { } lower)
            {
                Ticks(scale,analog,0,h/2.0);
                Ticks(lower,lower.ReportedGain>0,h/2.0,h/2.0);
                c.BeginFigure(new(0,h/2.0),false,false);
                c.LineTo(new(w,h/2.0),true,false);
            }
            else Ticks(scale,analog,0,h);
        }
        for (int i = visible; i < Axis.Children.Count; i++) Axis.Children[i].Visibility = Visibility.Hidden;
        grid.Freeze();
        GridLines.Data = grid;
    }

    void Draw(Block[] history, uint session = 0, double? factoryZero = null)
    {
        Trace2.Data = null;
        if (session != referenceSession || history.Length == 0)
        {
            referenceSession = session;
            dcZero = null;
        }
        double? dcReference = history.Length > 0 ? dcZero ?? factoryZero : null;
        int w = (int)Plot.ActualWidth, h = (int)Plot.ActualHeight;
        if (w < 10 || h < 10) return;
        if (!SnapshotMode && chart==Workload.Spectrum && link is { Running:true, TraceEnabled:true } stream)
        {
            DrawStreamSpectrum(history,stream,w,h);
            return;
        }
        var scale = DrawScale(history, w, h, dcReference);
        Frequency.Text = "";
        if (history.Length == 0 || chart==Workload.Spectrum) { Dense.Source = null; Trace.Data = null; return; }
        DrawTrace(history, w, h, scale, dcReference.HasValue);
    }

    readonly TraceRaster dense = new();
    WriteableBitmap? bitmap;

    void DrawTrace(Block[] history, int w, int h, Ch1Scale scale, bool hasDcReference)
    {
        int span = (int)Math.Round(SpansUs[SpanBox.SelectedIndex] * (link?.Rate ?? Wire.Rate) / 1e6);
        double? hz = TraceFrequency.Estimate(history, link?.Rate ?? Wire.Rate,
            Math.Max(span, 32768), out var weakThreshold);
        if (hz.HasValue) Frequency.Text = "\u2248 " + TraceFrequency.Format(hz.Value);
        int? delay = null;
        if (EdgeLock.IsChecked == true)
        {
            delay = TraceEnvelope.RisingDelay(history, span, weakThreshold);
            Rate.Text += delay.HasValue ? "  ·  Locked" : "  ·  Free";
        }
        var stats = PlotWindow(history,span,w,h,delay ?? 0);
        var (count, total, min, max) = stats;
        if (SourceId == 0 && count > 0)
        {
            Readings.Text += $"     Vpp  {Ch1Scale.Format(scale.Span(max - min))}";
            if (Coupling.SelectedIndex == 1 || hasDcReference)
            {
                if (hasDcReference)
                    Readings.Text += $"     Mean  {Ch1Scale.Format(scale.Millivolts((double)total / count))}";
                Readings.Text += $"     Min  {Ch1Scale.Format(scale.Millivolts(min))}     Max  {Ch1Scale.Format(scale.Millivolts(max))}";
            }
            else Readings.Text += "     Axis relative to midscale";
            if (min == 0 || max == 255) Readings.Text += "     At rail";
        }
    }

    void ShowRaster(uint[] pixels,int w,int h)
    {
        Trace.Data = Trace2.Data = null;
        if (bitmap == null || bitmap.PixelWidth != w || bitmap.PixelHeight != h)
            bitmap = new WriteableBitmap(w,h,96,96,PixelFormats.Pbgra32,null);
        bitmap.WritePixels(new Int32Rect(0,0,w,h), pixels, w*4, 0);
        Dense.Source = bitmap;
    }

    TraceSummary PlotWindow(Block[] history, int span, int w, int h, int delay)
    {
        TraceSummary stats;
        if (span >= w)
        {
            var result = dense.Draw(history, span, w, h, delay);
            ShowRaster(result.Pixels,w,h);
            stats = result.Summary;
        }
        else
        {
            Dense.Source = null;
            var path = new StreamGeometry();
            using (var c = path.Open())
            {
                stats = TraceEnvelope.Draw(history, span, w, (x, lo, hi, first) =>
                {
                    Point a = new(x, h * Ch1Scale.HeightFraction(lo));
                    if (first) c.BeginFigure(a, false, false); else c.LineTo(a, true, false);
                    if (hi > lo) c.LineTo(new(x, h * Ch1Scale.HeightFraction(hi)), true, false);
                }, delay);
            }
            path.Freeze();
            Trace.Data = path;
        }
        return stats;
    }
}
