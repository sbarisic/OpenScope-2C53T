using System.Windows.Controls;
using System.Windows;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;

namespace OpenScope.Streaming;

public partial class MainWindow : Window
{
    [STAThread]
    public static void Main() => new Application().Run(new MainWindow());

    readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromMilliseconds(33) };
    Link? link;
    CancellationTokenSource? cancel;
    Task? work;
    bool exiting;
    public MainWindow()
    {
        InitializeComponent();
        Rates.Items.Add("Auto");
        for (int d = 50; d >= 12; d--) Rates.Items.Add($"{Wire.Clock / (1000.0*d):0.###} kS/s");
        Rates.SelectedIndex = 0;
        Ranges.ItemsSource = Enumerable.Range(0, Ch1Scale.Count).Select(Ch1Scale.RangeLabel);
        Ranges.SelectedIndex = 8;
        Ranges.SelectionChanged += (_, _) => Draw([]);
        Coupling.SelectionChanged += (_, _) => Draw([]);
        Source.SelectionChanged += (_, _) => Draw([]);
        Loaded += Refresh;
        timer.Tick += (_, _) => Tick();
        timer.Start();
        Closing += async (_, e) =>
        {
            if (work is not { IsCompleted: false }) return;
            e.Cancel = true;
            if (exiting) return;
            exiting = true;
            cancel?.Cancel();
            await work;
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
        cancel = new();
        link = NewLink(port, false);
        Benchmark.IsEnabled = Rates.IsEnabled = PlanDisk.IsEnabled = false;
        Scan.IsEnabled = Devices.IsEnabled = Ranges.IsEnabled = Coupling.IsEnabled = Source.IsEnabled = false;
        Connect.Content = "Disconnect";
        var token = cancel.Token;
        work = Task.Run(() => link.Run(token));
        try { await work; Status.Text = token.IsCancellationRequested ? "Disconnected" : link.Status; }
        catch (Exception ex) { Status.Text = ex.Message; }
        finally
        {
            Footer.Text = link.FileStatus;
            Benchmark.IsEnabled = Rates.IsEnabled = PlanDisk.IsEnabled = true;
            cancel.Dispose();
            cancel = null;
            link = null;
            Record.Content = "Record raw";
            Record.IsEnabled = false;
            Connect.Content = "Connect";
            Hint.Text = "Stopped";
            Connect.IsEnabled = Scan.IsEnabled = Devices.IsEnabled = Ranges.IsEnabled = Coupling.IsEnabled = Source.IsEnabled = true;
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

    void Tick()
    {
        Level.Text = $"{Volume.Value:P0}";
        var l = link;
        if (l == null) { Draw([]); if (!testing) Preview(); return; }
        l.AudioEnabled = Listen.IsChecked == true;
        l.TraceEnabled = ShowTrace.IsChecked == true;
        if (!testing) ShowQualification(l);
        Status.Text = l.Status;
        l.Volume = !testing && Listen.IsChecked == true ? (float)Volume.Value : 0;
        Record.IsEnabled = !testing && l.Running && Source.SelectedIndex != 3;
        Record.Content = l.Writer == null ? "Record raw" : "Stop recording";
        Stats.Text = $"Samples {l.Received:N0}    Lost {l.Missing:N0}    Invalid {l.Bad + l.PatternErrors:N0}    Audio underruns {l.Monitor?.Underruns ?? 0}    Disk loss {l.DiskLoss + (l.Writer?.QueueDrops ?? 0)}";
        Footer.Text = string.Join("    ", new[] { l.AudioError, l.FileStatus }.Where(s => s.Length > 0));
        Hint.Text = l.Running ? $"Live  ·  {l.Throughput:N0} samples/s received" : "Waiting for stream";
        Block[] data;
        uint session;
        double? factoryZero;
        long snapshotStamp;
        lock (l.Gate)
        {
            data = l.Running ? l.Trace.ToArray() : [];
            session = l.Session;
            factoryZero = l.FactoryZero;
            snapshotStamp = l.LatestTrace;
        }
        Draw(data, session, factoryZero);
        if (testing && l.Running && l.TraceEnabled && data.Length != 0)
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
        bool analog = Source.SelectedIndex == 0, ac = Coupling.SelectedIndex == 1;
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

    // Keep ticks anchored to zero even with an asymmetric input span.
    // The full converter range stays visible, including both clipping rails.
    void DrawAxis(Ch1Scale scale, bool analog, int w, int h)
    {
        int visible = 0;
        var grid = new StreamGeometry();
        using (var c = grid.Open())
        {
            for (int i = 0; i <= 10; i++)
            {
                c.BeginFigure(new(w * i / 10.0, 0), false, false);
                c.LineTo(new(w * i / 10.0, h), true, false);
            }
            for (int div = -8; div <= 8; div++)
            {
                double y = h * Ch1Scale.HeightFraction(scale.Zero + div * 32);
                if (y < 0 || y > h) continue;
                c.BeginFigure(new(0, y), false, false);
                c.LineTo(new(w, y), true, false);
                if (div % 2 != 0) continue;
                if (visible == Axis.Children.Count)
                    Axis.Children.Add(new TextBlock { Width = 83, TextAlignment = TextAlignment.Right });
                var tick = (TextBlock)Axis.Children[visible++];
                tick.Visibility = Visibility.Visible;
                tick.Text = analog ? Ch1Scale.Format(scale.Span(div * 32)) : $"{50 + div * 12.5:0}%";
                Canvas.SetTop(tick, Math.Clamp(y - 9, 0, Math.Max(0, h - 18)));
            }
        }
        for (int i = visible; i < Axis.Children.Count; i++) Axis.Children[i].Visibility = Visibility.Hidden;
        grid.Freeze();
        GridLines.Data = grid;
    }

    void Draw(Block[] history, uint session = 0, double? factoryZero = null)
    {
        if (session != referenceSession || history.Length == 0)
        {
            referenceSession = session;
            dcZero = null;
        }
        double? dcReference = history.Length > 0 ? dcZero ?? factoryZero : null;
        int w = (int)Plot.ActualWidth, h = (int)Plot.ActualHeight;
        if (w < 10 || h < 10) return;
        var scale = DrawScale(history, w, h, dcReference);
        if (history.Length == 0) { Trace.Data = null; return; }
        DrawTrace(history, w, h, scale, dcReference.HasValue);
    }

    void DrawTrace(Block[] history, int w, int h, Ch1Scale scale, bool hasDcReference)
    {
        int span = (int)Math.Round(new[] { 2, 20, 100, 250 }[SpanBox.SelectedIndex] * (link?.Rate ?? Wire.Rate) / 1000);
        long begin = (long)history[^1].End - span;
        int min = 255, max = 0, count = 0;
        long total = 0;
        var path = new StreamGeometry();
        using (var c = path.Open())
        {
            bool first = true;
            int x = -1, lo = 255, hi = 0;
            double Y(int b) => h * Ch1Scale.HeightFraction(b);
            void Emit()
            {
                if (x < 0) return;
                Point a = new(x, Y(lo));
                if (first) c.BeginFigure(a, false, false); else c.LineTo(a, true, false);
                if (hi > lo) c.LineTo(new(x, Y(hi)), true, false);
                first = false;
            }
            foreach (var b in history)
            {
                if ((long)b.End <= begin) continue;
                if (b.Gap > 0) { Emit(); x = -1; first = true; }
                long rel = (long)b.First - begin;
                for (int i = (int)Math.Max(0, -rel); i < b.Samples.Length; i++)
                {
                    int col = (int)((rel + i) * w / span);
                    if (col != x) { Emit(); x = col; lo = 255; hi = 0; }
                    int v = b.Samples[i];
                    lo = Math.Min(lo, v); hi = Math.Max(hi, v);
                    min = Math.Min(min, v); max = Math.Max(max, v);
                    total += v; count++;
                }
            }
            Emit();
        }
        if (Source.SelectedIndex == 0 && count > 0)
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
        path.Freeze();
        Trace.Data = path;
    }
}
