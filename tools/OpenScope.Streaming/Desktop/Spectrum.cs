using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace OpenScope.Streaming;

public partial class MainWindow
{
    readonly SnapshotSpectrum upperSpectrum=new(), lowerSpectrum=new();
    int spectrumWidth, spectrumHeight;
    uint spectrumRate;

    static string SpectrumLabel(SnapshotSpectrum spectrum,ScopeSnapshot record)
    {
        string prefix=$"CH{record.Channel+1}"+(record.AtRail ? "   At rail" : "");
        if (spectrum.Peaks.IsEmpty) return prefix+"   No distinct peak";
        var peak=spectrum.Peaks[0];
        return $"{prefix}   {TraceFrequency.Format(peak.Hertz)}   {peak.Dbfs:0.0} dBFS";
    }

    void DrawSpectrum(ScopeSnapshot record,int w,int h)
    {
        int height=Math.Max(1,h-25);
        if (SpectrumAxis.Visibility!=Visibility.Visible || spectrumWidth!=w || spectrumHeight!=height || spectrumRate!=record.Rate)
            SetSpectrumAxis(w,height,record.Rate);
        Axis.Visibility=Visibility.Hidden;
        SpectrumAxis.Visibility=Visibility.Visible;
        ZeroLine.Visibility=Visibility.Hidden;
        Dense.Source=null;
        upperSpectrum.Analyze(record);
        Trace.Data=SpectrumLine(upperSpectrum,w,height);
        Trace2.Data=null;
        Rate.Text=$"{record.Rate/1e6:0.######} MS/s    ·    Hann";
        Readings.Text=SpectrumLabel(upperSpectrum,record);
        Frequency.Text="";
        if (record.Second is { } second)
        {
            lowerSpectrum.Analyze(second);
            Trace2.Data=SpectrumLine(lowerSpectrum,w,height);
            Readings.Inlines.Add(new System.Windows.Documents.Run("       "+SpectrumLabel(lowerSpectrum,second))
                { Foreground=Trace2.Stroke });
            Reference.Text="Strongest peak per channel   ·   Full scale at 255 codes peak to peak";
        }
        else
        {
            Reference.Text="Other peaks";
            var peaks=upperSpectrum.Peaks;
            if (peaks.Length<2) Reference.Text="Full scale at 255 codes peak to peak";
            for (int i=1;i<peaks.Length;i++)
                Reference.Text+=$"     {TraceFrequency.Format(peaks[i].Hertz)}  {peaks[i].Dbfs-peaks[0].Dbfs:0.0} dBc";
        }
        Footer.Text=$"FFT of {record.Samples.Length:N0} samples per channel   ·   DC removed   ·   Peaks can include harmonics and aliases.";
    }

    static double SpectrumY(double db,int h) => h*Math.Clamp((6-db)/96,0,1);

    static StreamGeometry SpectrumLine(SnapshotSpectrum spectrum,int w,int h)
    {
        // Keep the strongest bin per pixel so a narrow peak survives resizing.
        var data=spectrum.Levels;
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

    void SetSpectrumAxis(int w,int h,uint rate)
    {
        spectrumWidth=w;
        spectrumHeight=h;
        spectrumRate=rate;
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
                var text=new TextBlock { Text=i==0 ? "0 Hz" : TraceFrequency.Format(rate*(i/20.0)) };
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
