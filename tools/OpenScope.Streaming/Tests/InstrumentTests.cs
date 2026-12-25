using Xunit;

namespace OpenScope.Streaming;

public sealed class InstrumentTests
{
    sealed class Serial(params byte[][] replies) : MemoryStream(replies.SelectMany(x => x).ToArray())
    {
        public List<byte[]> Requests { get; } = [];
        public override void Write(byte[] data, int pos, int count) => Requests.Add(data[pos..(pos + count)]);
    }

    static byte[] Caps(byte state) => Wire.Wrap(Wire.Capabilities, [1, state, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]);

    [Theory]
    [InlineData(0, 0)]
    [InlineData(1, 2)]
    [InlineData(2, -1)]
    [InlineData(3, -1)]
    public void ObserveWithoutSelecting(byte mode, int page)
    {
        using var io = new Serial(Caps(0), Wire.Wrap(0x98, [mode, 6, 0]));
        var state = InstrumentState.Read(io);
        Assert.Equal(page, state.Page);
        Assert.Equal(6, state.Function);
        Assert.Equal(Wire.Wrap(Wire.Caps, [1]), io.Requests[0]);
        Assert.Equal(Wire.Wrap(0x2e, []), io.Requests[1]);
        Assert.Equal(2, io.Requests.Count);
        if (page >= 0) Assert.Equal(state.Mode, InstrumentState.FromPage(page));
    }

    [Fact]
    public void StreamExitDoesNotExpectReply()
    {
        using var io = new Serial(Caps(1));
        var state = InstrumentState.Read(io);
        Assert.Equal(1, state.Page);
        Assert.Equal(state.Mode, InstrumentState.FromPage(4));
        state.Request(io, Instrument.Streaming);
        Assert.Single(io.Requests);
        state.Request(io, Instrument.Meter);
        Assert.Equal(Wire.Wrap(0x34, "FWC1"u8), io.Requests[1]);
    }

    [Fact]
    public void SelectionMustMatchObservedSourceFunctionAndPendingAck()
    {
        using var io = new Serial(Wire.Wrap(0x98, [1, 7, 0]), Wire.Wrap(0x98, [1, 7, 1]), Wire.Wrap(0x98, [1, 6, 1]));
        var state = InstrumentState.Read(io, false);
        state.Request(io, Instrument.Scope);
        Assert.Equal(Wire.Wrap(0x2e, [1, 7, 0]), io.Requests[1]);
        Assert.Throws<InvalidDataException>(() => state.Request(io, Instrument.Streaming));
        Assert.Throws<ArgumentOutOfRangeException>(() => state.Request(io, Instrument.Generator));
        Assert.Throws<ArgumentOutOfRangeException>(() => InstrumentState.FromPage(3));
        Assert.Throws<InvalidOperationException>(() => (state with { Pending = true }).Request(io, Instrument.Scope));
        Assert.Equal(3, io.Requests.Count);
    }

    [Fact]
    public void LegacyFirmwareIsReadOnly()
    {
        var status = new byte[17];
        status[0] = status[1] = 1;
        using var io = new Serial(Caps(0), Wire.Wrap(0x82, [1]), Wire.Wrap(0x85, status));
        var state = InstrumentState.Read(io);
        Assert.Equal(Instrument.Meter, state.Mode);
        Assert.Throws<NotSupportedException>(() => state.Request(io, Instrument.Scope));
        Assert.Equal(Wire.Wrap(8, []), io.Requests.Last());
    }

    [Fact]
    public void CorruptOrIncompleteRepliesDoNotSelectAnInstrument()
    {
        var bad = Wire.Wrap(0x98, [0, 0, 0]);
        bad[^1] ^= 1;
        Assert.Throws<InvalidDataException>(() => InstrumentState.Read(new Serial(bad), false));
        Assert.Throws<EndOfStreamException>(() => InstrumentState.Read(new Serial(bad[..^2]), false));
        Assert.Throws<InvalidDataException>(() => InstrumentState.Read(new Serial(Wire.Wrap(0x98, [4, 0, 0])), false));
        Assert.Throws<IOException>(() => InstrumentState.Read(new Serial(Caps(4))));
    }
}
