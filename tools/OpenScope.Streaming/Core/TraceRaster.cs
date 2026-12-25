namespace OpenScope.Streaming;

// A dense trace already has an exact vertical interval for every pixel.
// Rasterize those intervals directly, avoiding WPF stroke tessellation of
// thousands of overlapping line segments on each refresh.
public sealed class TraceRaster
{
    public bool Light { get; set; }
    uint Tint(uint a,bool secondary) => secondary
        ? (a<<24)|(131*a/255<<16)|(49*a/255<<8)|(151*a/255)
        : (a<<24)|(100*a/255<<8)|(175*a/255);

    uint[] pixels = [];
    int width, height;

    public (uint[] Pixels, TraceSummary Summary) Draw(Block[] history, int span, int w, int h, int delay)
    {
        Clear(w,h);
        return (pixels,Envelope(history,span,w,h,delay));
    }

    void Clear(int w,int h)
    {
        if (w<=0 || h<=0) throw new ArgumentOutOfRangeException();
        if (width != w || height != h)
        {
            width = w;
            height = h;
            pixels = new uint[checked(w * h)];
        }
        else Array.Clear(pixels);
    }

    TraceSummary Envelope(Block[] history,int span,int w,int h,int delay)
    {
        int last = -1;
        double top = 0, bottom = 0, previousTop = 0, previousBottom = 0;
        var stats = TraceEnvelope.Draw(history, span, w, (x,lo,hi,first) =>
        {
            double nextTop = h * Ch1Scale.HeightFraction(hi);
            double nextBottom = h * Ch1Scale.HeightFraction(lo);
            double a = nextTop, b = nextBottom;
            if (last >= 0)
            {
                // Extend disjoint columns only to the halfway point. A
                // gap can start inside a pixel and must never be bridged.
                if (!first && x == last+1)
                {
                    if (previousBottom < a)
                    {
                        a = (previousBottom + a) / 2;
                        bottom = Math.Max(bottom,a);
                    }
                    else if (b < previousTop)
                    {
                        b = (previousTop + b) / 2;
                        top = Math.Min(top,b);
                    }
                }
                Column(last, top, bottom);
            }
            last = x;
            previousTop = nextTop;
            previousBottom = nextBottom;
            top = a;
            bottom = b;
        }, delay);
        if (last >= 0) Column(last, top, bottom);
        return stats;
    }

    // Each burst contains at most 1024 points. Draw every segment
    // directly into the shared bitmap, including at large zoom levels.
    // Thousands of steep WPF vector strokes dominate the render time
    // on rapidly alternating data, especially with both traces enabled.
    public uint[] Snapshot(ScopeSnapshot record, int span, int w, int h)
    {
        Clear(w,h);
        void Plot(byte[] data,int top,int bottom,bool blue)
        {
            if (top==bottom) return;
            int first=(data.Length-span)/2;
            double dx=(double)w/span, dy=bottom-top;
            double y=top+dy*Ch1Scale.HeightFraction(data[first]);
            for (int i=1;i<span;i++)
            {
                double next=top+dy*Ch1Scale.HeightFraction(data[first+i]);
                double x=(i-1)*dx, delta=next-y;
                bool steep=Math.Abs(delta)>dx;
                int steps=(int)Math.Ceiling(steep ? Math.Abs(delta) : dx);
                double sx=dx/steps, sy=delta/steps;
                for (int k=0;k<=steps;k++)
                {
                    double px=x+sx*k, py=y+sy*k;
                    int col=(int)px, row=(int)py;
                    double part=steep ? px-col : py-row;
                    int at=row*w+col;
                    Paint(at,1.125-part,blue);
                    if (steep ? col+1<w : row+1<bottom)
                        Paint(at+(steep ? 1 : w),part+0.125,blue);
                }
                y=next;
            }
        }
        if (span<2 || span>record.Samples.Length || record.Second is { } second && second.Samples.Length<span)
            throw new ArgumentOutOfRangeException(nameof(span));
        Plot(record.Samples,0,record.Second==null ? h : h/2,false);
        if (record.Second is { } lower) Plot(lower.Samples,h/2,h,true);
        return pixels;
    }

    void Paint(int at,double intensity,bool blue)
    {
        uint a=(uint)(Math.Min(1,intensity)*255+0.5);
        uint color=Light ? Tint(a,blue) : blue ? (a<<24)|(98*a/255<<16)|(203*a/255<<8)|a
                        : (a<<24)|(a<<16)|(203*a/255<<8)|(105*a/255);
        pixels[at]=Math.Max(pixels[at],color);
    }

    // Use identical sample phases for a pair. Empty phase intervals
    // stay empty, even when the signal and sample clocks are coherent.
    public uint[] Fold(ScopeSnapshot record, CycleFold fold, int w,int h)
    {
        Clear(w,h);
        void Plot(byte[] data,int top,int bottom,bool blue)
        {
            for (int i=0;i<data.Length;i++)
            {
                double x=fold.Position(i)*(w-1);
                double y=top+Ch1Scale.HeightFraction(data[i])*(bottom-top-1);
                for (int py=Math.Max(top,(int)y-1);py<=Math.Min(bottom-1,(int)y+2);py++)
                for (int px=Math.Max(0,(int)x-1);px<=Math.Min(w-1,(int)x+2);px++)
                {
                    double distance=(px-x)*(px-x)+(py-y)*(py-y);
                    if (distance>=4) continue;
                    Paint(py*w+px,(4-distance)*0.4,blue);
                }
            }
        }
        Plot(record.Samples,0,record.Second==null ? h : h/2,false);
        if (record.Second is { } lower) Plot(lower.Samples,h/2,h,true);
        return pixels;
    }

    void Column(int x, double top, double bottom)
    {
        double a = Math.Max(0,top-0.75), b = Math.Min(height,bottom+0.75);
        int start = (int)a, end = (int)b;
        Edge(x+start*width, Math.Min(b,start+1)-a);
        for (int i = x+(start+1)*width; i < end*width; i+=width)
            pixels[i]=Light?0xFF0064AF:0xFFFFCB69;
        if (end < height && end > start) Edge(x+end*width,b-end);
    }

    void Edge(int index, double fraction)
    {
        uint a = (uint)(255*fraction+0.5);
        uint color = Light ? Tint(a,false) : (a<<24) | (a<<16) | (203*a/255<<8) | (105*a/255);
        pixels[index] = Math.Max(pixels[index],color);
    }
}
