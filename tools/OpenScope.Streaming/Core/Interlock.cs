using static System.Buffers.Binary.BinaryPrimitives;
using System.Globalization;

namespace OpenScope.Streaming;

public enum GuardPhase : byte { Idle, DC, AC, Confirm, Blocked, Retry, Applying, Recovery, Fault }
public enum GuardReason : byte { None, Voltage, Overload, Invalid, Stale, Loss, Timeout, Cancelled, Unverified, Routing, ChecksEnabled, ChecksDisabled }

public sealed record GuardEvent(uint Tick, uint Request, uint Epoch, int Microvolts,
    GuardPhase Phase, GuardReason Reason, byte Target, byte Measured)
{
    public string Name => Target switch
    {
        8 => "Diode",
        9 => "Capacitance",
        10 => "Temperature",
        _ => MeterPoint.Function(Target)
    };
    public bool Valid => Phase <= GuardPhase.Fault && (Reason <= GuardReason.Routing || (Phase == GuardPhase.Idle && Reason is GuardReason.ChecksEnabled or GuardReason.ChecksDisabled)) && Target <= 10 && (Measured < 2 || Measured == 255);
    public string Voltage => Measured == 255 ? "" :
        (Microvolts / 1e6).ToString("0.000###", CultureInfo.InvariantCulture) + " V " + (Measured == 1 ? "AC" : "DC");
    public string Label
    {
        get
        {
            string action = Phase switch
            {
                GuardPhase.DC => "Checking DC",
                GuardPhase.AC => "Checking AC",
                GuardPhase.Confirm => "Confirm on handheld",
                GuardPhase.Blocked when Reason == GuardReason.Unverified => "Blocked · awaiting bench validation",
                GuardPhase.Blocked => "Blocked · " + Reason,
                GuardPhase.Retry => "Press OK on handheld to retry",
                GuardPhase.Applying => "Switching",
                GuardPhase.Recovery => "Returning to voltage · " + Reason,
                GuardPhase.Fault => "Meter unavailable",
                _ => Reason == GuardReason.None ? "Confirmed" : "Ended · " + Reason
            };
            if (Reason is GuardReason.ChecksEnabled or GuardReason.ChecksDisabled) return Reason == GuardReason.ChecksEnabled ? "Voltage checks on" : "Voltage checks off";
            return Name + " · " + action + (Voltage.Length == 0 ? "" : " · " + Voltage);
        }
    }
}

public sealed record GuardBatch(GuardEvent State, uint Next, uint Lost, byte DC, byte AC,
    bool Verified, bool Remote, GuardEvent[] Events, bool Enabled = true, bool ConfigFault = false)
{
    public bool Active => State.Phase != GuardPhase.Idle;
    public static GuardBatch Read(Stream io, uint? cursor = null, GuardEvent? cancel = null, uint intent = 0)
    {
        if (intent != 0 && (cancel != null || !cursor.HasValue)) throw new ArgumentException("Expected a poll with one intent.");
        if (cancel != null && !cursor.HasValue) throw new ArgumentException("Cancellation requires the event cursor.");
        Span<byte> p = stackalloc byte[13];
        p[0] = 1;
        if (cursor.HasValue) WriteUInt32LittleEndian(p[1..], cursor.Value);
        if (intent != 0) WriteUInt32LittleEndian(p[5..], intent);
        if (cancel != null)
        {
            WriteUInt32LittleEndian(p[5..], cancel.Request);
            WriteUInt32LittleEndian(p[9..], cancel.Epoch);
        }
        var data = InstrumentState.Exchange(io, 0x2f, p[..(cancel != null ? 13 : intent != 0 ? 9 : cursor.HasValue ? 5 : 1)], 0x99);
        return Parse(data, cursor);
    }
    public static GuardBatch Parse(ReadOnlySpan<byte> p, uint? cursor = null)
    {
        if (p.Length < 36 || p[0] is not (1 or 2) || p[25] > 6 || p.Length != 36 + p[25] * 20 || (p[0] == 1 ? p[28] > 1 : p[28] is not (0 or 1 or 2 or 3 or 6)) || p[31] > 1 ||
           p[26] is 0 or > 100 || p[27] is 0 or > 100 || p[26] % 10 != 0 || p[27] % 10 != 0) throw new InvalidDataException("Invalid interlock packet");
        uint first = ReadUInt32LittleEndian(p[4..]), lost = ReadUInt32LittleEndian(p[8..]);
        if (cursor.HasValue && unchecked(cursor.Value + lost) != first) throw new InvalidDataException("Interlock cursor mismatch");
        var state = new GuardEvent(ReadUInt32LittleEndian(p[32..]), ReadUInt32LittleEndian(p[16..]), ReadUInt32LittleEndian(p[12..]),
            ReadInt32LittleEndian(p[20..]), (GuardPhase)p[1], (GuardReason)p[2], p[3], p[24]);
        if (!state.Valid) throw new InvalidDataException("Invalid interlock state");
        GuardEvent[] entries = new GuardEvent[p[25]];
        for (int i = 0; i < entries.Length; i++)
        {
            var v = p[(36 + i * 20)..];
            entries[i] = new(ReadUInt32LittleEndian(v), ReadUInt32LittleEndian(v[4..]), ReadUInt32LittleEndian(v[8..]),
                ReadInt32LittleEndian(v[12..]), (GuardPhase)v[16], (GuardReason)v[17], v[18], v[19]);
            if (!entries[i].Valid) throw new InvalidDataException("Invalid interlock event");
        }
        return new(state, unchecked(first + p[25]), lost, p[26], p[27], (p[28] & 1) != 0, p[31] != 0, entries, p[0]==1 || (p[28]&2)!=0, (p[28]&4)!=0);
    }
}
