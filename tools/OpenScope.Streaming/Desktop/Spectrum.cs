using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Input;

namespace OpenScope.Streaming;

public partial class MainWindow
{
    readonly SnapshotSpectrum upperSpectrum=new(), lowerSpectrum=new();
    int spectrumWidth, spectrumHeight;
    double spectrumRate;
    SpectrumBand spectrumBand;

    string tuneError="";

    void CarrierKey(object sender,KeyEventArgs e)
    {
        if (testing || link==null || e.Key is not (Key.Enter or Key.Escape)) return;
        e.Handled=true;
        if (e.Key==Key.Escape)
        {
            tuneError="";
            Carrier.Text=(link.Tuning.CarrierHz/1000).ToString("0.######");
        }
        else ApplyCarrier(Tuning.CarrierHz);
    }

    void TuneFromSpectrum(object sender,MouseButtonEventArgs e)
    {
        if (testing || SnapshotMode || chart!=Workload.Spectrum || SpectrumAxis.Visibility!=Visibility.Visible ||
            link is not { Running:true, TraceEnabled:true } stream || stream.Tuning.Mode==AudioMode.Direct ||
            Trace.Data==null || spectrumRate!=stream.Rate || spectrumWidth<2) return;
        var point=e.GetPosition(Plot);
        if (point.Y>spectrumHeight) return;
        double fraction=point.X/(spectrumWidth-1);
        bool snap=(Keyboard.Modifiers & ModifierKeys.Shift)==0;
        ApplyCarrier(spectrumBand.Tune(fraction,spectrumWidth,snap ? upperSpectrum.Peaks : []));
        e.Handled=true;
    }

    void ApplyCarrier(double hz)
    {
        if (link==null) return;
        if (!link.TryTune(hz))
        {
            tuneError=link.Running
                ? $"Carrier must be 12 to {Wire.Clock/(2000.0*Requested)-12:0.###} kHz"
                : "Wait for the stream to start before tuning";
            return;
        }
        Carrier.Text=(hz/1000).ToString("0.######");
        tuneError="";
    }

    static string SpectrumLabel(SnapshotSpectrum spectrum,ScopeSnapshot record)
        => SpectrumLabel(spectrum,$"CH{record.Channel+1}"+(record.AtRail ? "   At rail" : ""));

    static string SpectrumLabel(SnapshotSpectrum spectrum,string prefix)
    {
        if (spectrum.Peaks.IsEmpty) return prefix+"   No distinct peak";
        var peak=spectrum.Peaks[0];
        return $"{prefix}   {TraceFrequency.Format(peak.Hertz)}   {peak.Dbfs:0.0} dBFS";
    }

    int BeginSpectrum(int w,int h,double rate,SpectrumBand band)
    {
        int height=Math.Max(1,h-25);
        if (SpectrumAxis.Visibility!=Visibility.Visible || spectrumWidth!=w || spectrumHeight!=height || spectrumRate!=rate || spectrumBand!=band)
            SetSpectrumAxis(w,height,rate,band);
        Zero.Visibility=Visibility.Collapsed;
        CarrierLine.Visibility=Visibility.Hidden;
        Axis.Visibility=Visibility.Hidden;
        SpectrumAxis.Visibility=Visibility.Visible;
        ZeroLine.Visibility=Visibility.Hidden;
        Dense.Source=null;
        Trace.Data=Trace2.Data=null;
        Frequency.Text="";
        return height;
    }

    void DrawStreamSpectrum(Block[] history,Link stream,int w,int h)
    {
        double rate=stream.Rate;
        var tuned=stream.Tuning;
        int zoom=SpectrumZoom.SelectedIndex switch { 1=>4, 2=>16, 3=>64, _=>1 };
        double center=tuned.Mode==AudioMode.Direct ? 0 : tuned.CarrierHz;
        bool ready=upperSpectrum.AnalyzeRecent(history,rate,out bool atRail,zoom,center);
        var band=ready ? upperSpectrum.Band : SnapshotSpectrum.StreamBand(rate,zoom,center);
        int height=BeginSpectrum(w,h,rate,band);
        Rate.Text=$"{rate/1000:0.###} kS/s    ·    8,192 samples    ·    Hann";
        if (!ready)
        {
            Readings.Text="Waiting for uninterrupted samples";
            Reference.Text="Spectrum paused";
            return;
        }
        Trace.Data=SpectrumLine(upperSpectrum,w,height);
        bool analog=Source.SelectedIndex==0;
        string prefix=analog ? (atRail ? "CH1   At rail" : "CH1") : "Test signal";
        Readings.Text=SpectrumLabel(upperSpectrum,prefix);
        if (tuned.Mode!=AudioMode.Direct)
        {
            CarrierLine.X1=CarrierLine.X2=(w-1)*band.Position(tuned.CarrierHz);
            CarrierLine.Y2=height;
            CarrierLine.Visibility=Visibility.Visible;
            Reference.Text=$"Tuned to {TraceFrequency.Format(tuned.CarrierHz)}";
            if (!upperSpectrum.Peaks.IsEmpty)
                Reference.Text+=$"    Peak offset {(upperSpectrum.Peaks[0].Hertz-tuned.CarrierHz)/1000:+0.###;-0.###;0} kHz";
        }
        else OtherPeaks();
    }

    void DrawSpectrum(ScopeSnapshot record,int w,int h)
    {
        upperSpectrum.Analyze(record);
        int height=BeginSpectrum(w,h,record.Rate,upperSpectrum.Band);
        Trace.Data=SpectrumLine(upperSpectrum,w,height);
        Rate.Text=$"{record.Rate/1e6:0.######} MS/s    ·    Hann";
        Readings.Text=SpectrumLabel(upperSpectrum,record);
        if (record.Second is { } second)
        {
            lowerSpectrum.Analyze(second);
            Trace2.Data=SpectrumLine(lowerSpectrum,w,height);
            Readings.Inlines.Add(new System.Windows.Documents.Run("       "+SpectrumLabel(lowerSpectrum,second))
                { Foreground=Trace2.Stroke });
            Reference.Text="Strongest peak per channel   ·   Full scale at 255 codes peak to peak";
        }
        else OtherPeaks();
        Footer.Text=$"FFT of {record.Samples.Length:N0} samples per channel   ·   DC removed   ·   Peaks can include harmonics and aliases.";
    }

    void OtherPeaks()
    {
        var peaks=upperSpectrum.Peaks;
        Reference.Text=peaks.Length<2 ? "Full scale at 255 codes peak to peak" : "Other peaks";
        for (int i=1;i<peaks.Length;i++)
            Reference.Text+=$"     {TraceFrequency.Format(peaks[i].Hertz)}  {peaks[i].Dbfs-peaks[0].Dbfs:0.0} dBc";
    }

    static double SpectrumY(double db,int h) => h*Math.Clamp((6-db)/96,0,1);

    static StreamGeometry SpectrumLine(SnapshotSpectrum spectrum,int w,int h)
    {
        // Keep the strongest bin per pixel so a narrow peak survives resizing.
        var data=spectrum.VisibleLevels;
        int points=Math.Min(w,data.Length);
        var path=new StreamGeometry();
        using (var c=path.Open())
        {
            for (int x=0;x<points;x++)
            {
                double db=double.NegativeInfinity;
                int end=(x+1)*data.Length/points;
                for (int k=x*data.Length/points;k<end;k++) db=Math.Max(db,data[k]);
                var point=new Point((w-1.0)*x/(points-1),SpectrumY(db,h));
                if (x==0) c.BeginFigure(point,false,false);
                else c.LineTo(point,true,false);
            }
        }
        path.Freeze();
        return path;
    }

    void SetSpectrumAxis(int w,int h,double rate,SpectrumBand band)
    {
        spectrumWidth=w;
        spectrumHeight=h;
        spectrumRate=rate;
        spectrumBand=band;
        SpectrumAxis.Children.Clear();
        var grid=new StreamGeometry();
        using (var c=grid.Open())
        {
            for (int i=0;i<=10;i++)
            {
                double x=(w-1)*i/10.0;
                c.BeginFigure(new(x,0),false,false);
                c.LineTo(new(x,h),true,false);
                if (i%2!=0) continue;
                double hz=band.FrequencyAt(i/10.0);
                var text=new TextBlock { Text=hz==0 ? "0 Hz" : TraceFrequency.Format(hz) };
                text.Measure(new Size(double.PositiveInfinity,24));
                Canvas.SetLeft(text,Math.Clamp(x-text.DesiredSize.Width/2,0,Math.Max(0,w-text.DesiredSize.Width)));
                Canvas.SetTop(text,h+5);
                SpectrumAxis.Children.Add(text);
            }
            for (int db=0;db>=-90;db-=15)
            {
                double y=SpectrumY(db,h);
                c.BeginFigure(new(0,y),false,false);
                c.LineTo(new(w,y),true,false);
                var tick=new TextBlock { Text=$"{db} dBFS", Width=83, TextAlignment=TextAlignment.Right };
                Canvas.SetLeft(tick,-96);
                Canvas.SetTop(tick,y-9);
                SpectrumAxis.Children.Add(tick);
            }
        }
        grid.Freeze();
        GridLines.Data=grid;
    }
}
