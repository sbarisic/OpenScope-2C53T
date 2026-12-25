using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;

namespace OpenScope.Streaming;

public readonly record struct Sample(double X, double Y);
public sealed class ReviewPlot : FrameworkElement
{
    public Action<double, double>? ZoomAt;
    public Action<double>? Move;
    public Action<string>? Message;
    public double Start, End = 1, Min, Max = 1;
    public string YUnit = "", Empty = "Waiting for readings";
    public Func<double, string> DeltaLabel = x => x.ToString("G5");
    public Func<double, string> XLabel = x => x.ToString("G5");
    public List<Sample> Data = [];
    public List<double> Markers = [];
    public bool Steps;
    Point? drag;
    Sample? cursorA, cursorB;
    const double L = 87, T = 16;
    double WidthPx => Math.Max(1, ActualWidth - L - 22);
    double HeightPx => Math.Max(1, ActualHeight - T - 36);
    double Fraction(double x) => Math.Clamp((x - L) / WidthPx, 0, 1);
    public ReviewPlot()
    {
        MouseWheel += (_, e) => { ZoomAt?.Invoke(e.Delta > 0 ? .5 : 2, Fraction(e.GetPosition(this).X)); e.Handled = true; };
        MouseLeftButtonDown += (_, e) => { Focus(); drag = e.GetPosition(this); CaptureMouse(); };
        MouseLeftButtonUp += (_, e) =>
        {
            if (drag is not Point a) return;
            var at = e.GetPosition(this);
            drag = null; ReleaseMouseCapture();
            if (Math.Abs(a.X - at.X) > 4) { Move?.Invoke((a.X - at.X) / WidthPx); return; }
            var x = Start + Fraction(at.X) * (End - Start);
            if (!Data.Any(t => double.IsFinite(t.Y))) return;
            var p = Data.Where(s => double.IsFinite(s.Y)).MinBy(s => Math.Abs(s.X - x));
            if (cursorA == null || cursorB != null)
            {
                cursorA = p; cursorB = null;
                Message?.Invoke($"A   {XLabel(p.X)}    {p.Y:G6} {YUnit}     ·     Click to place B");
            }
            else
            {
                cursorB = p;
                Message?.Invoke($"A   {XLabel(cursorA.Value.X)}     B   {XLabel(p.X)}     ΔX   {DeltaLabel(Math.Abs(p.X - cursorA.Value.X))}     ΔY   {p.Y - cursorA.Value.Y:G6} {YUnit}");
            }
            InvalidateVisual();
        };
        LostMouseCapture += (_, _) => drag = null;
        KeyDown += (_, e) =>
        {
            switch (e.Key)
            {
                case Key.Left: Move?.Invoke(-.2); break;
                case Key.Right: Move?.Invoke(.2); break;
                case Key.Add: case Key.OemPlus: ZoomAt?.Invoke(.5, .5); break;
                case Key.Subtract: case Key.OemMinus: ZoomAt?.Invoke(2, .5); break;
                default: return;
            }
            e.Handled = true;
        };
    }
    public void Reset() { cursorA = cursorB = null; InvalidateVisual(); }
    protected override void OnRender(DrawingContext dc)
    {
        base.OnRender(dc);
        if (ActualWidth < 145 || ActualHeight < 75 || End <= Start || Max <= Min) return;
        Brush Brush(string key) => TryFindResource(key) as Brush ?? Brushes.Gray;
        var grid = new Pen(Brush("GridInk"), 1);
        var ink = Brush("TextInk");
        dc.DrawRectangle(Brush("PlotBg"), null, new Rect(RenderSize));
        var face = new Typeface("Segoe UI");
        void Label(string s, double x, double y, double align = 0)
        {
            var label = new FormattedText(s, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight, face, 12, ink, VisualTreeHelper.GetDpi(this).PixelsPerDip);
            dc.DrawText(label, new Point(Math.Clamp(x - align * label.Width, 0, Math.Max(0, ActualWidth - label.Width)), y));
        }
        double W = WidthPx, H = HeightPx;
        int n = Math.Clamp((int)(H / 39), 2, 6);
        for (int i = 0; i <= n; ++i)
        {
            double y = T + i * H / n;
            dc.DrawLine(grid, new(L, y), new(L + W, y));
            string label = Steps ? (i == 0 ? "Contact" : i == n ? "Open" : "") : $"{Max - (Max - Min) * i / n:G5} {YUnit}";
            Label(label, L - 10, y - 9, 1);
        }
        int columns = Math.Clamp((int)(W / 114), 2, 8);
        for (int i = 0; i <= columns; ++i)
        {
            double x = L + W * i / columns;
            dc.DrawLine(grid, new(x, T), new(x, T + H));
            Label(XLabel(Start + (End - Start) * i / columns), x, T + H + 9, .5);
        }
        if (Data.Count == 0) { Label(Empty, L + W / 2, T + H / 2 - 9, .5); return; }
        double X(double x) => L + (x - Start) * W / (End - Start);
        double Y(double y) => T + (Max - y) * H / (Max - Min);
        dc.PushClip(new RectangleGeometry(new Rect(L - 2, T - 2, W + 4, H + 4)));
        var path = new StreamGeometry();
        using (var g = path.Open())
        {
            double prior = double.NaN;
            foreach (var p in Data)
            {
                if (!double.IsFinite(p.Y)) { prior = double.NaN; continue; }
                var at = new Point(X(p.X), Y(p.Y));
                if (double.IsNaN(prior))
                {
                    g.BeginFigure(at, false, false);
                    g.LineTo(new(at.X + 1, at.Y), true, false);
                }
                else
                {
                    if (Steps) g.LineTo(new(at.X, Y(prior)), true, false);
                    g.LineTo(at, true, false);
                }
                prior = p.Y;
            }
        }
        dc.DrawGeometry(null, new Pen(Brush("Ink"), 1.55), path);
        var marker = new Pen(Brush("Ink2"), 1.5) { DashStyle = DashStyles.Dash };
        foreach (double p in Markers) dc.DrawLine(marker, new(X(p), T), new(X(p), T + H));
        foreach (var c in new[] { cursorA, cursorB }) if (c is Sample s)
        {
            dc.DrawLine(new Pen(Brush("AuxInk"), 1), new(X(s.X), T), new(X(s.X), T + H));
            dc.DrawEllipse(Brush("AuxInk"), null, new(X(s.X), Y(s.Y)), 4, 4);
        }
        dc.Pop();
    }
}
