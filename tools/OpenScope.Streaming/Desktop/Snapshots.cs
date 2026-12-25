using System.Windows;

namespace OpenScope.Streaming;

public partial class MainWindow
{
    const int FirstSnapshot = 7;
    bool SnapshotMode => Source.SelectedIndex >= FirstSnapshot;
    SnapshotReader? snapshots;
    ScopeSnapshot? drawn;
    int drawnWidth, drawnHeight, drawnZoom;

    void SelectSource()
    {
        bool scope = SnapshotMode;
        TuningControls.Visibility = Source.SelectedIndex is 0 or 1 ? Visibility.Visible : Visibility.Collapsed;
        StreamingOptions.Visibility = StreamingControls.Visibility =
            RangeGroup.Visibility = CouplingGroup.Visibility =
                scope ? Visibility.Collapsed : Visibility.Visible;
        CaptureControls.Visibility = SnapshotOptions.Visibility = scope ? Visibility.Visible : Visibility.Collapsed;
        drawn = null;
        Draw([]);
        Stats.Text = "";
        Stats.ToolTip = Footer.ToolTip = null;
        Footer.Text = "";
        if (scope)
        {
            bool fast=Source.SelectedIndex-FirstSnapshot==SnapshotReader.FastCh1;
            for (int i=1;i<=5;i++)
                ((System.Windows.Controls.ComboBoxItem)SnapshotZoom.Items[i]).Content =
                    $"{1<<i}x  /  {(fast ? 2048 : 1024)>>i} samples";
            Advice.Text = fast
                ? "Choose Oscilloscope, CH1 only, Normal acquisition and a fast timebase (256 ns/div or faster). Saved captures contain both raw ADC lanes."
                : "Choose Oscilloscope on the device. Enable the selected channels and use Normal acquisition. Set the range, timebase and trigger there.";
            DrawSnapshot();
        }
        else
        {
            Preview();
            Hint.Text = "Select USB Streaming on the scope to connect.";
        }
    }

    async void ToggleCaptures(object sender, RoutedEventArgs e)
    {
        if (snapshots is not { } reader) return;
        if (reader.Recording)
        {
            await reader.CloseFile("Saved");
            return;
        }
        int connection=reader.Connection;
        var dialog=new Microsoft.Win32.SaveFileDialog
        {
            Filter="Independent scope captures|*.jsonl",
            FileName=$"Scope-{DateTime.Now:yyyyMMdd-HHmmss}.scope.jsonl"
        };
        if (dialog.ShowDialog(this)!=true || reader!=snapshots) return;
        if (!reader.Record(dialog.FileName,connection))
            reader.LastFile="Capture connection changed. Start recording again when ready.";
    }

    async Task ConnectSnapshots(Port port)
    {
        cancel = new();
        var reader = snapshots = new SnapshotReader(new WindowsMonitor(port),Source.SelectedIndex-FirstSnapshot);
        Scan.IsEnabled = Devices.IsEnabled = Source.IsEnabled = false;
        Connect.Content = "Disconnect";
        var token = cancel.Token;
        work = Task.Run(() => reader.Run(token));
        try { await work; Status.Text = "Disconnected"; }
        catch (Exception ex) { Status.Text = ex.Message; }
        finally
        {
            CaptureFile.Text = reader.FileStatus;
            snapshots = null;
            cancel.Dispose();
            cancel = null;
            Connect.Content = "Connect";
            Connect.IsEnabled = Scan.IsEnabled = Devices.IsEnabled = Source.IsEnabled = true;
            DrawSnapshot();
        }
    }

    void DrawSnapshot()
    {
        var reader=snapshots;
        var frame=reader?.Latest;
        bool recording=reader?.Recording==true;
        RecordCaptures.Content=recording ? "Stop recording" : "Record captures";
        RecordCaptures.IsEnabled=recording || reader?.CanRecord==true;
        if (reader!=null)
        {
            Status.Text=reader.Status;
            CaptureFile.Text=reader.FileStatus;
        }
        if (frame==null || reader==null)
        {
            if (drawn!=null) Draw([]);
            drawn=null;
            Readings.Text=(Source.SelectedIndex-FirstSnapshot) switch
            {
                SnapshotReader.Pair => "CH1 + CH2    Paired snapshots",
                SnapshotReader.FastCh1 => "CH1    Interleaved snapshots",
                var channel => $"CH{channel+1}    Scope snapshots"
            };
            Rate.Text=""; Reference.Text=""; Frequency.Text=""; Stats.Text="";
            Footer.Text="For continuous recording and playback, select Analog input in USB Streaming mode.";
            Hint.Text="Waiting for an instrument capture";
            return;
        }
        long age=Math.Max(0,Environment.TickCount64-Interlocked.Read(ref reader.Updated));
        int records=reader.RecordsPerSecond;
        Stats.Text=$"{records:N0} records/s   {records*frame.Samples.Length/1000.0:N1} kS/s per channel received   Total {reader.Unique:N0}   Skipped {Interlocked.Read(ref reader.Skipped):N0}   Invalid {reader.Invalid:N0}";
        Hint.Text=age<500 ? "Independent records" : $"Last capture {age/1000.0:0.0} s ago";
        int w=(int)Plot.ActualWidth, h=(int)Plot.ActualHeight;
        int zoom=Math.Max(SnapshotZoom.SelectedIndex,0);
        if (w<10 || h<10 || (frame==drawn && drawnWidth==w && drawnHeight==h && drawnZoom==zoom)) return;
        drawn=frame; drawnWidth=w; drawnHeight=h; drawnZoom=zoom;
        bool spectrum=zoom==7;
        if (spectrum && SnapshotSpectrum.Supports(frame) &&
            (frame.Second==null || (frame.Second.Rate==frame.Rate && SnapshotSpectrum.Supports(frame.Second))))
        {
            DrawSpectrum(frame,w,h);
            return;
        }
        if (spectrum) zoom=0;
        int n=frame.Samples.Length;
        Block[] history=[new(0,frame.Samples,0,0)];
        bool volts=frame.MillivoltsPerCode>0;
        double mean=(double)frame.Samples.Sum(x=>(int)x)/n;
        var scale=new Ch1Scale(0,volts ? mean : 127.5) { ReportedGain=frame.MillivoltsPerCode };
        bool folding=zoom==6;
        double? hz=TraceFrequency.Estimate(history,frame.Rate);
        CycleFold? cycle=folding ? CycleFold.Fit(frame,hz) : null;
        int span=folding ? n : Math.Min(n,(frame.RawLanes==null ? 1024 : 2048)>>zoom);
        if (cycle is { } fit) hz=fit.Step*frame.Rate;
        Footer.Text=folding ? cycle.HasValue
            ? $"One cycle folded on CH{frame.Channel+1} · Measured points from one capture. Empty spaces have no samples. Aliases can look stable."
            : $"No stable CH{frame.Channel+1} reference · Showing the full time record. Folding needs at least 16 cycles and a verified sample rate."
            : $"Capture ID {frame.Id} · {n} usable samples per channel. Skipped counts missed records. There is dead time even when zero were skipped.";
        if (spectrum) Footer.Text="FFT needs an ordered capture with a verified sample rate. Showing the full time record.";
        Rate.Text=frame.Rate==0 ? "Timebase unverified" :
            $"{frame.Rate/1e6:0.######} MS/s    ·    {TimeLabel(span/(double)frame.Rate/10)}/div";
        if (cycle.HasValue)
        {
            Rate.Text=$"{frame.Rate/1e6:0.######} MS/s    ·    {TimeLabel(0.1/hz!.Value)}/div";
            ShowRaster(dense.Fold(frame,cycle.Value,w,h),w,h);
        }
        else ShowRaster(dense.Snapshot(frame,span,w,h),w,h);
        if (frame.Second is { } lower)
        {
            var secondScale=new Ch1Scale(0,lower.MillivoltsPerCode>0 ? lower.Samples.Average(x=>(double)x) : 127.5)
            { ReportedGain=lower.MillivoltsPerCode };
            DrawAxis(scale,volts,w,h,secondScale);
            double? hz2=TraceFrequency.Estimate([new(0,lower.Samples,0,0)],lower.Rate);
            Readings.Text=$"CH1 top    {Label(frame,hz)}          CH2 bottom    {Label(lower,hz2)}";
            Reference.Text="Per-channel mean at BNC (1×)    ·    Same capture ID";
            Frequency.Text="";
            return;
        }
        DrawAxis(scale,volts,w,h);
        int min=frame.Samples.Min(), max=frame.Samples.Max();
        string label=frame.Provisional ? "Approx. Vpp" : "Vpp";
        Readings.Text=frame.RawLanes!=null ? "CH1    Interleaved snapshots" : $"CH{frame.Channel+1}    Scope snapshots";
        if (volts) Readings.Text+=$"     {label}  {Ch1Scale.Format(scale.Span(max-min))}";
        if (frame.AtRail) Readings.Text+="    At rail";
        Reference.Text=volts ? "Relative to record mean at BNC (1\u00d7)" : "Relative scale";
        Frequency.Text=hz.HasValue ? "\u2248 " + TraceFrequency.Format(hz.Value) : "";
    }

    static string Label(ScopeSnapshot record, double? hz)
    {
        var data=record.Samples;
        int lo=data.Min(),hi=data.Max();
        var vpp=Ch1Scale.Format((hi-lo)*record.MillivoltsPerCode);
        string label=record.MillivoltsPerCode<=0 ? "Relative" :
            (record.Provisional ? "Approx. Vpp " : "Vpp ")+vpp;
        if (hz.HasValue) label+="   ≈ "+TraceFrequency.Format(hz.Value);
        if (record.AtRail) label+="   At rail";
        return label;
    }

    static string TimeLabel(double s) => s switch
    {
        <1e-6 => $"{s*1e9:0.##} ns",
        <1e-3 => $"{s*1e6:0.##} \u00b5s",
        <1 => $"{s*1e3:0.##} ms",
        _ => $"{s:0.##} s"
    };
}
