using Xunit;

namespace OpenScope.Streaming;

public class Ch1ScaleTests
{
    [Fact]
    public void ScalesFollowTheFirmwareOrder()
    {
        double[] gains = [0.4028, 0.7981, 1.9872, 3.927, 7.82, 19.92, 39.63, 78.55, 193.5, 384.2];
        Assert.Equal(gains.Length, Ch1Scale.Count);
        for (int i = 0; i < gains.Length; i++)
        {
            var scale = new Ch1Scale(i, 70);
            Assert.Equal(gains[i], scale.Millivolts(71), 6);
            Assert.Equal(gains[i] * 32, scale.Span(32), 6);
            Assert.Equal(i >= 8, Ch1Scale.RangeLabel(i).StartsWith("≈"));
            Assert.EndsWith("V/div", Ch1Scale.RangeLabel(i));
        }
        Assert.Equal("13 mV/div", Ch1Scale.RangeLabel(0));
        Assert.Equal($"≈{12.29:0.00} V/div", Ch1Scale.RangeLabel(9));
    }

    [Fact]
    public void OffCenterReferenceAndSmallSignals()
    {
        var scale = new Ch1Scale(0, 70);
        Assert.Equal("0 V", Ch1Scale.Format(scale.Millivolts(70)));
        Assert.Equal(-4.028, scale.Millivolts(60), 6);
        Assert.Equal(10.07, scale.Millivolts(85) - scale.Millivolts(60), 6);
        Assert.Equal(0.125, Ch1Scale.HeightFraction(70) - Ch1Scale.HeightFraction(102), 6);
        Assert.True(Ch1Scale.HeightFraction(255) > 0 && Ch1Scale.HeightFraction(0) < 1);
    }

    [Fact]
    public void ZeroUsesOnlyRecentContiguousData()
    {
        Block[] blocks = [new(0, [222, 222], 0, 0), new(514, [68, 70], 512, 0), new(516, [71, 71], 0, 0)];
        Assert.Null(Ch1Scale.RecentMean([]));
        Assert.Null(Ch1Scale.RecentMean(blocks, 5));
        Assert.Equal(70.0, Ch1Scale.RecentMean(blocks));
        var samples = new byte[Wire.Rate / 4 + 1];
        samples[0] = 100;
        Assert.Equal(0.0, Ch1Scale.RecentMean([new(0, samples, 0, 0)]));
    }
}
