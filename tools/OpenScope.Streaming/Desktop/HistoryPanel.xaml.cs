using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Microsoft.Win32;
using NAudio.Wave;

namespace OpenScope.Streaming;

public partial class HistoryPanel : UserControl
{
    MeterSession? live;
    MeterArchive? archive;
    RecordingReview? wave;
    ScopeSnapshot? frame;
    MeterSegment? segment;
    long origin, left, width = 60000, total, first;
    bool updating, follow, reading, dirty;
    int capture;
    long lastRefresh, lastSegment;
    CancellationTokenSource? seek, playback;
    public Func<bool> Busy = () => false, CanPlay = () => true, Pressure = () => false;

    // Called only on background reader threads. The serial owner never waits on the viewer.
    void YieldToWriter(CancellationToken token)
    {
        if (Busy() && token.WaitHandle.WaitOne(10)) token.ThrowIfCancellationRequested();
        while (Pressure())
        {
            if (token.WaitHandle.WaitOne(80)) token.ThrowIfCancellationRequested();
        }
    }
    public string Summary { get; private set; } = "";
    const string Help = "Wheel to zoom   ·   Drag to pan   ·   Click twice to measure";
    readonly System.Windows.Threading.DispatcherTimer refresh = new() { Interval = TimeSpan.FromMilliseconds(200) };

    public HistoryPanel()
    {
        InitializeComponent();
        Graph.Move = d => PanTo(left + (long)(d * width));
        Graph.ZoomAt = Zoom;
        Graph.Message = s => Information.Text = s;
        refresh.Tick += (_, _) =>
        {
            if (dirty && IsVisible && !reading && Environment.TickCount64 - lastRefresh >= (Busy() ? 650 : 280)) Load();
        };
        refresh.Start();
        Reset();
    }
    public void Shutdown() { refresh.Stop(); seek?.Cancel(); StopPlayback(); }
    public void Repaint() => Graph.InvalidateVisual();
    public void Freeze()
    {
        live = null; Follow.Visibility = Visibility.Collapsed;
        seek?.Cancel(); dirty = false;
        if (archive == null) { Reset(); Graph.Empty = "Connect a meter to begin"; }
    }
    public void FileStopped()
    {
        // The saved session is still available in Recordings. Return to the live cache.
        if (live is { } source) { AttachLive(source); dirty = true; }
    }
    public void LiveChanged()
    {
        if (follow || live?.Store?.Path != archive?.Path || live?.Segment != lastSegment) dirty = true;
    }
    void Reset()
    {
        StopPlayback(); seek?.Cancel(); dirty = false;
        live = null; archive = null; wave = null; frame = null; segment = null;
        updating = true;
        Segments.ItemsSource = null;
        Channel.SelectedIndex = 0;
        Events.ItemsSource = null;
        Fft.IsChecked = false;
        Pan.Value = 0;
        updating = false;
        Records.Visibility = Fft.Visibility = Play.Visibility = Segments.Visibility = Follow.Visibility =
            Export.Visibility = Events.Visibility = Visibility.Collapsed;
        SummaryLine.Text = Position.Text = Information.Text = "";
        Graph.Data = []; Graph.Markers = []; Graph.Start = 0; Graph.End = 60; Graph.Min = 0; Graph.Max = 1;
        Graph.Empty = "Open a saved recording to inspect it";
        Graph.XLabel = x => $"{x:G4} s"; Graph.YUnit = ""; Graph.Steps = false; Graph.Reset();
        first = total = left = origin = capture = 0;
        width = 60000;
    }
    public void AttachLive(MeterSession? session)
    {
        Reset(); live = session; follow = true;
        Follow.Visibility = Segments.Visibility = Export.Visibility = Visibility.Visible;
        Export.IsEnabled = false;
        Graph.Empty = "Connect a meter to begin";
        Information.Text = Help;
    }
    public async Task Open(string path, CancellationToken cancel)
    {
        Reset();
        if (System.IO.Path.GetExtension(path).Equals(".osmeter", StringComparison.OrdinalIgnoreCase))
        {
            var a = await Task.Run(() => new MeterArchive(path), cancel);
            var list = await Task.Run(a.Segments, cancel);
            cancel.ThrowIfCancellationRequested();
            if (list.Length == 0) throw new InvalidDataException("This recording has no segments.");
            archive = a; origin = a.Start;
            follow = false;
            Summary = $"{a.Serial}   ·   {a.Utc.AddMilliseconds(a.Start).LocalDateTime:g}   ·   {list.Length} {(list.Length == 1 ? "segment" : "segments")}" +
                (a.Complete ? "" : "   ·   Incomplete session");
            Segments.Visibility = Export.Visibility = Visibility.Visible; Export.IsEnabled = true;
            Segments.ItemsSource = list; Segments.SelectedIndex = 0;
        }
        else
        {
            var r = await Task.Run(() => new RecordingReview(path, cancel, () =>
            {
                YieldToWriter(cancel);
            }), cancel);
            cancel.ThrowIfCancellationRequested();
            wave = r;
            Fft.Visibility = Visibility.Visible;
            Summary = (r.Scope ? $"{r.Count:N0} separate captures" : $"{r.Length / r.Rate:N3} s   ·   {r.Rate:N1} S/s   ·   {r.Gaps} gaps") + "   " + r.Warning;
            if (r.Scope)
            {
                Records.Visibility = Visibility.Visible;
                Capture(0);
            }
            else
            {
                Play.Visibility = Visibility.Visible;
                total = r.Length;
                width = (long)Math.Min(r.Length, Math.Max(8192, r.Rate / 10));
                Load();
            }
        }
    }

    async void Load()
    {
        if (updating) return;
        if (reading) { dirty = true; return; }
        dirty = false; reading = true;
        seek?.Dispose(); seek = new();
        var token = seek.Token;
        try
        {
            if (live is { } source)
            {
                var store = source.Store;
                if (store != null && store.Path != archive?.Path)
                {
                    archive = new MeterArchive(store.Path);
                    origin = store.StartMs; follow = true;
                    Export.IsEnabled = true;
                }
                var recent = source.Recent();
                var id = follow ? source.Segment : segment?.Id ?? source.Segment;
                if (archive != null && store == null) { FileStopped(); return; }
                if (archive != null)
                {
                    var a = archive;
                    var list = await Task.Run(a.Segments, token);
                    token.ThrowIfCancellationRequested();
                    updating = true;
                    if (Segments.IsDropDownOpen) { dirty = true; return; }
                    Segments.ItemsSource = list;
                    lastSegment = list.LastOrDefault()?.Id ?? 0;
                    segment = list.FirstOrDefault(x => x.Id == id) ?? list.LastOrDefault();
                    Segments.SelectedItem = segment;
                    updating = false;
                }
                else
                {
                    var slice = recent.Where(p => p.Segment == id && p.Mode < 8 && p.Kind != MeterKind.Switching).ToArray();
                    if (slice.Length == 0) return;
                    segment = new(id, slice[^1].Mode, slice[0].Ms, slice[^1].Ms);
                }
                if (segment == null) { dirty = true; return; }
                first = segment.Start;
                total = Math.Max(1, segment.End - first);
                if (follow) left = Math.Max(first, first + total - width);
            }
            if (segment == null && wave == null) return;
            long len = Math.Max(1, Math.Min(width, total));
            left = Math.Clamp(left, first, first + total - len);
            long start = left, end = start + len;
            if (wave is { } r)
            {
                if (r.Scope)
                {
                    if (frame != null) ShowScope(frame, start, len);
                }
                else
                {
                    bool fft = Fft.IsChecked == true;
                    var samples = await Task.Run(() => StreamView(r, start, len, fft, token), token);
                    token.ThrowIfCancellationRequested();
                    if (fft) ShowSpectrum(samples.spectrum!);
                    else
                    {
                        Plot(samples.points, start, end, x => $"{x / r.Rate:0.######} s", r.Gain > 0 ? "mV" : "code");
                        SummaryLine.Text = r.Gain <= 0 ? "Digital test pattern" : r.Zero.HasValue ? "CH1 · Factory zero" : "CH1 · Relative to window mean";
                    }
                }
            }
            else if (segment is { } m)
            {
                var a = archive;
                var view = a != null ? await Task.Run(() => a.View(m.Id, start, end, token, () => YieldToWriter(token)), token) :
                    MeterArchive.Summarize(live!.Recent().Where(x => x.Segment == m.Id), start, end);
                token.ThrowIfCancellationRequested();
                ShowMeter(m, view, start, end);
            }
            updating = true;
            Pan.Value = total == len ? 0 : (double)(start - first) / (total - len);
            Pan.IsEnabled = total > len;
            Position.Text = wave == null ? $"{(start - origin) / 1000d:0.###} – {(end - origin) / 1000d:0.###} s" + (live == null ? "" : follow ? "   ·   Live" : "   ·   History") :
                $"{start:N0} – {end - 1:N0} samples";
            updating = false;
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { Information.Text = ex.Message; Graph.Data = []; Graph.Reset(); }
        finally { reading = false; updating = false; lastRefresh = Environment.TickCount64; }
    }

    void Plot(List<Sample> data, double from, double to, Func<double, string> label, string unit, bool steps = false)
    {
        Graph.Start = from; Graph.End = Math.Max(from + 1e-9, to); Graph.XLabel = label; Graph.DeltaLabel = label; Graph.YUnit = unit;
        Graph.Data = data; Graph.Steps = steps; Graph.Markers = [];
        Graph.Empty = "No samples in this interval";
        var ys = data.Where(s => double.IsFinite(s.Y)).Select(s => s.Y).ToArray();
        double min = ys.Length == 0 ? 0 : ys.Min(), max = ys.Length == 0 ? 1 : ys.Max();
        double pad = max > min ? (max - min) * .12 : Math.Max(.001, Math.Abs(max) * .005);
        Graph.Min = steps ? 0 : min - pad;
        Graph.Max = steps ? 1 : max + pad;
        Graph.Reset();
        Information.Text = Help;
    }
    sealed record EventRow(long Time, string Text) { public override string ToString() => Text; }
    void ShowMeter(MeterSegment m, MeterView v, long start, long end)
    {
        List<Sample> data = [];
        bool contact = m.Mode == 7;
        if (contact) data.Add(new(start, v.ClosedAtStart is bool closed ? (closed ? 1 : 0) : double.NaN));
        foreach (var p in v.Points)
        {
            if (contact && p.Kind is MeterKind.Contact or MeterKind.Open)
                data.Add(new(p.Ms, p.Kind == MeterKind.Contact ? 1 : 0));
            else if (p.Gap && !(contact && p.Kind is MeterKind.Overload or MeterKind.Invalid))
            {
                if (contact) data.Add(new(p.Ms, data[^1].Y));
                data.Add(new(p.Ms, double.NaN));
            }
            else if (!contact && p.Kind == MeterKind.Value) data.Add(new(p.Ms, p.Normalized));
        }
        if (contact) data.Add(new(end, data[^1].Y));
        var unit = MeterPoint.BaseUnit(m.Mode);
        Plot(data, start, end, x => $"{(x - origin) / 1000d:0.###} s", contact ? "" : unit, contact);
        Graph.DeltaLabel = x => $"{x / 1000d:0.###} s";
        Graph.Markers = v.Events.Where(x => x.Kind is MeterKind.Break or MeterKind.Hold or MeterKind.Resume or MeterKind.Interlock)
            .Select(x => (double)x.Ms).ToList();
        string stats = v.Count > 0 ? $"Min  {v.Min:G6} {unit}      Avg  {v.Avg:G6} {unit}      Max  {v.Max:G6} {unit}" : "No numeric readings";
        SummaryLine.Text = contact ? $"Continuity     ·     {v.Breaks:N0} brief breaks in view" : $"{stats}       ·       {v.Count:N0} readings";
        Events.ItemsSource = v.Events.Select(x => new EventRow(x.Ms, $"{(x.Ms - origin) / 1000d,11:F3} s    {x.Label}")).ToArray();
        Events.Visibility = v.Events.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        if (v.Events.Length == 1000) Information.Text = "Latest 1,000 visible events · zoom in to inspect an earlier interval";
    }
    void ShowScope(ScopeSnapshot record, long start, long len)
    {
        if (Fft.IsChecked == true)
        {
            var fft = new SnapshotSpectrum(); fft.Analyze(record); ShowSpectrum(fft); return;
        }
        var a = record.Samples;
        double mean = a.Average(b => (double)b);
        double gain = record.MillivoltsPerCode;
        var data = new List<Sample>();
        for (int i = (int)start; i < start + len; i++) data.Add(new(i, gain > 0 ? (a[i] - mean) * gain : a[i]));
        Plot(data, start, start + len - 1, x => record.Ordered && record.Rate > 0 ? $"{x * 1e6 / record.Rate:G5} µs" : $"{x:0}", gain > 0 ? "mV" : "code");
        SummaryLine.Text = $"Capture {capture + 1:N0} of {wave!.Count:N0}    ·    +{wave.ArrivalUs(capture) / 1e6:0.######} s    ·    CH{record.Channel + 1}     " +
            (record.Ordered && record.Rate > 0 ? $"{record.Rate / 1e6:G5} MS/s" : "Timing unknown") +
            (gain > 0 ? "    ·    Relative to mean" : "") + (record.Provisional ? "    ·    Provisional" : "") + (record.AtRail ? "    ·    At rail" : "");
    }
    void ShowSpectrum(SnapshotSpectrum fft)
    {
        var levels = fft.Levels;
        List<Sample> points = [];
        for (int i = 0; i < levels.Length; i++) points.Add(new(i * fft.BinHz, Math.Max(-150, levels[i])));
        Plot(points, 0, (levels.Length - 1) * fft.BinHz, x => $"{x:G5} Hz", "dBFS");
        SummaryLine.Text = "FFT    " + string.Join("      ", fft.Peaks.ToArray().Take(3).Select(x => $"{x.Hertz:G6} Hz   {x.Dbfs:F1} dBFS"));
    }
    (List<Sample> points, SnapshotSpectrum? spectrum) StreamView(RecordingReview r, long start, long len, bool fft, CancellationToken cancel)
    {
        if (fft)
        {
            var f = new SnapshotSpectrum();
            var blocks = r.Window(start, SnapshotSpectrum.StreamSamples).ToArray();
            if (blocks.Length != 1 || !f.AnalyzeRecent(blocks, r.Rate, out _))
                throw new InvalidDataException("FFT needs 8,192 uninterrupted samples from this position.");
            return ([], f);
        }
        var result = new List<Sample>();
        double count = 0, sum = 0;
        long bucket = -1, step = Math.Max(1, len / 1300), next = start;
        byte min = 255, max = 0;
        long lo = 0, hi = 0;
        void Emit()
        {
            if (bucket < 0) return;
            result.Add(lo <= hi ? new(lo, min) : new(hi, max));
            if (lo != hi) result.Add(lo <= hi ? new(hi, max) : new(lo, min));
            bucket = -1;
        }
        for (long at = start; at < start + len;)
        {
            cancel.ThrowIfCancellationRequested();
            int size = (int)Math.Min(1024 * 1024, start + len - at);
            foreach (var b in r.Window(at, size))
            {
                if ((long)b.First != next) { Emit(); result.Add(new(next, double.NaN)); }
                next = (long)b.First;
                foreach (byte v in b.Samples)
                {
                    var column = (next - start) / step;
                    if (column != bucket) { Emit(); bucket = column; min = max = v; lo = hi = next; }
                    if (v < min) { min = v; lo = next; }
                    if (v > max) { max = v; hi = next; }
                    ++next; sum += v; ++count;
                }
            }
            at += size;
            YieldToWriter(cancel);
        }
        Emit();
        if (r.Gain > 0 && count > 0)
        {
            double zero = r.Zero ?? sum / count;
            for (int i = 0; i < result.Count; i++) result[i] = new(result[i].X, (result[i].Y - zero) * r.Gain);
        }
        return (result, null);
    }

    void ChooseSegment(object sender, SelectionChangedEventArgs e)
    {
        if (updating || Segments.SelectedItem is not MeterSegment m) return;
        segment = m; first = m.Start; total = Math.Max(1, m.End - m.Start);
        Fit(sender, e);
    }
    void Capture(int i)
    {
        if (wave?.Scope != true) return;
        try
        {
            capture = Math.Clamp(i, 0, wave.Count - 1);
            RecordId.Text = (capture + 1).ToString();
            frame = wave.Capture(capture);
            Channel.IsEnabled = frame.Second != null;
            if (Channel.SelectedIndex == 1 && frame.Second != null) frame = frame.Second;
            else if (Channel.SelectedIndex == 1) { updating = true; Channel.SelectedIndex = 0; updating = false; }
            Fft.IsEnabled = SnapshotSpectrum.Supports(frame);
            if (!Fft.IsEnabled) Fft.IsChecked = false;
            total = width = frame.Samples.Length; left = first = 0;
            Load();
        }
        catch (Exception ex) { Information.Text = ex.Message; }
    }
    void ChannelChanged(object sender, SelectionChangedEventArgs e) { if (!updating) Capture(capture); }
    void Previous(object sender, RoutedEventArgs e) => Capture(capture - 1);
    void Next(object sender, RoutedEventArgs e) => Capture(capture + 1);
    void JumpRecord(object sender, KeyEventArgs e) { if (e.Key == Key.Enter && int.TryParse(RecordId.Text, out int n)) Capture(n - 1); }
    void FFTChanged(object sender, RoutedEventArgs e)
    {
        if (wave?.Scope == false && Fft.IsChecked == true) width = SnapshotSpectrum.StreamSamples;
        seek?.Cancel();
        Load();
    }
    void Zoom(double factor, double anchor)
    {
        if (total < 2) return;
        Fft.IsChecked = false;
        long old = Math.Min(total, width);
        width = Math.Clamp((long)(old * factor), Math.Min(total, wave == null ? 500 : 8), total);
        PanTo(left + (long)((old - width) * anchor));
    }
    void Fit(object sender, RoutedEventArgs e) { Fft.IsChecked = false; width = total; PanTo(first); }
    void ZoomIn(object sender, RoutedEventArgs e) => Zoom(.5, .5);
    void ZoomOut(object sender, RoutedEventArgs e) => Zoom(2, .5);
    void Scroll(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!updating && total > width) PanTo(first + (long)((total - width) * e.NewValue));
    }
    void PanTo(long t)
    {
        StopPlayback(); follow = false;
        left = Math.Clamp(t, first, first + Math.Max(0, total - width));
        seek?.Cancel(); dirty = true;
        if (!reading) Load();
    }
    void FollowNow(object sender, RoutedEventArgs e)
    {
        follow = true; width = 60000; seek?.Cancel(); dirty = true;
        if (!reading) Load();
    }
    void JumpEvent(object sender, SelectionChangedEventArgs e)
    {
        if (Events.SelectedItem is not EventRow item) return;
        width = Math.Min(width, 10000);
        PanTo(item.Time - width / 2);
    }
    async void ExportCsv(object sender, RoutedEventArgs e)
    {
        if (archive is not { } a || segment == null) return;
        long id = segment.Id, from = left, to = left + width;
        var choice = MessageBox.Show("Export only the visible interval?\n\nYes — current view\nNo — entire session", "Export CSV", MessageBoxButton.YesNoCancel);
        if (choice == MessageBoxResult.Cancel) return;
        var picker = new SaveFileDialog { Filter = "CSV|*.csv", FileName = "Measurements.csv" };
        if (picker.ShowDialog() != true) return;
        Export.IsEnabled = false;
        try
        {
            await Task.Run(() => { if (choice == MessageBoxResult.Yes) a.Export(picker.FileName, id, from, to); else a.Export(picker.FileName); });
            Information.Text = "Exported " + picker.FileName;
        }
        catch (Exception ex) { Information.Text = ex.Message; }
        finally { Export.IsEnabled = true; }
    }
    public void StopPlayback() => playback?.Cancel();
    async void PlayAudio(object sender, RoutedEventArgs e)
    {
        if (playback != null) { StopPlayback(); return; }
        if (!CanPlay()) { Information.Text = "Live streaming owns the audio output. Disconnect it to play a file."; return; }
        if (wave is not { Scope: false } r) return;
        long start = left;
        playback = new();
        var token = playback.Token;
        Play.Content = "Stop audio";
        try
        {
            await Task.Run(() =>
            {
                using var output = new WasapiOut(NAudio.CoreAudioApi.AudioClientShareMode.Shared, true, 60);
                var queue = new BufferedWaveProvider(WaveFormat.CreateIeeeFloatWaveFormat(AudioMonitor.OutputRate, 1))
                {
                    BufferDuration = TimeSpan.FromSeconds(1)
                };
                output.Init(queue);
                foreach (var block in r.Playback(start, token))
                {
                    while (queue.BufferedDuration.TotalSeconds > .35)
                    {
                        if (output.PlaybackState == PlaybackState.Stopped) throw new IOException("Audio endpoint stopped");
                        if (token.WaitHandle.WaitOne(12)) token.ThrowIfCancellationRequested();
                    }
                    var bytes = new byte[block.Length * 4]; Buffer.BlockCopy(block, 0, bytes, 0, bytes.Length);
                    queue.AddSamples(bytes, 0, bytes.Length);
                    if (queue.BufferedDuration.TotalSeconds > .15 && output.PlaybackState == PlaybackState.Stopped) output.Play();
                }
                if (output.PlaybackState == PlaybackState.Stopped) output.Play();
                while (output.PlaybackState == PlaybackState.Playing && queue.BufferedBytes > 0 && !token.WaitHandle.WaitOne(20)) { }
                token.WaitHandle.WaitOne(70);
                output.Stop();
            }, token);
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { Information.Text = ex.Message; }
        finally { playback.Dispose(); playback = null; Play.Content = "Play from here"; }
    }
}
