using Microsoft.Data.Sqlite;
using System.Globalization;
using System.Threading.Channels;

namespace OpenScope.Streaming;

// The file is the full history. Live UI caches only the last few minutes.
public sealed class MeterStore
{
    readonly Channel<MeterPoint> queue = Channel.CreateBounded<MeterPoint>(2048);
    public string Path { get; }
    public long StartMs { get; }
    public volatile string? Error;
    readonly Task writer;
    public long Committed;
    public int Backlog => queue.Reader.Count;
    internal ValueTask ReplayAsync(MeterPoint p) => queue.Writer.WriteAsync(p);
    public bool Write(MeterPoint p)
    {
        if (queue.Writer.TryWrite(p)) return true;
        Error ??= "Recording queue full. File is incomplete.";
        queue.Writer.TryComplete();
        return false;
    }
    public Task Finish() { queue.Writer.TryComplete(); return writer; }

    internal static SqliteConnection Open(string path, bool write = false)
    {
        var db = new SqliteConnection(new SqliteConnectionStringBuilder
        {
            DataSource = path,
            Mode = write ? SqliteOpenMode.ReadWrite : SqliteOpenMode.ReadOnly,
            Pooling = false,
            DefaultTimeout = 2
        }.ToString());
        try
        {
            db.Open();
            using var cmd = db.CreateCommand();
            cmd.CommandText = "PRAGMA trusted_schema=OFF;";
            cmd.ExecuteNonQuery();
            return db;
        }
        catch { db.Dispose(); throw; }
    }

    public MeterStore(string path, string serial, DateTimeOffset utc, long startMs)
    {
        Path = path; StartMs = startMs;
        using (File.Open(path, FileMode.CreateNew, FileAccess.Write, FileShare.None)) { }
        using (var db = Open(path, true))
        {
            using var c = db.CreateCommand();
            c.CommandText = """
              PRAGMA application_id=1330851156;
              PRAGMA user_version=2;
              CREATE TABLE guard_event(log_id INTEGER PRIMARY KEY,request INTEGER,epoch INTEGER,
                phase INTEGER,reason INTEGER,target INTEGER,measured INTEGER,microvolts INTEGER);
              CREATE TABLE session(serial TEXT, utc TEXT, start INTEGER, closed INTEGER);
              INSERT INTO session VALUES($serial,$utc,$start,0);
              CREATE TABLE log(ms INTEGER,seq INTEGER,segment INTEGER,mode INTEGER,kind INTEGER,
                detail INTEGER,unit INTEGER,places INTEGER,tick INTEGER,boot INTEGER,generation INTEGER);
              CREATE INDEX by_segment ON log(segment,ms);
              CREATE INDEX by_time ON log(ms);
              CREATE INDEX markers ON log(segment,ms) WHERE kind<>0;
              CREATE TABLE segments(id INTEGER PRIMARY KEY,mode INTEGER,first INTEGER,last INTEGER);
              CREATE TRIGGER boundaries AFTER INSERT ON log WHEN new.mode<8 AND new.kind IN (0,1,4,7,8,9,19) BEGIN
                INSERT INTO segments VALUES(new.segment,new.mode,new.ms,new.ms)
                ON CONFLICT(id) DO UPDATE SET first=min(first,new.ms),last=max(last,new.ms);
              END;
              CREATE TRIGGER events AFTER INSERT ON log WHEN new.kind NOT IN (0,1,4,7,8,9,19) BEGIN
                UPDATE segments SET last=max(last,new.ms) WHERE id=new.segment;
              END;
              """;
            c.Parameters.AddWithValue("$serial", serial);
            c.Parameters.AddWithValue("$utc", utc.ToUniversalTime().ToString("O"));
            c.Parameters.AddWithValue("$start", startMs);
            c.ExecuteNonQuery();
        }
        writer = Task.Run(WriteBatches);
    }

    async Task WriteBatches()
    {
        try
        {
            using var db = Open(Path, true);
            using var save = db.CreateCommand();
            save.CommandText = "INSERT INTO log VALUES($a,$b,$c,$d,$e,$f,$g,$h,$i,$j,$k)";
            for (char i = 'a'; i <= 'k'; i++) save.Parameters.Add("$" + i, SqliteType.Integer);
            save.Prepare();
            using var guard = db.CreateCommand();
            guard.CommandText = "INSERT INTO guard_event VALUES(last_insert_rowid(),$req,$epoch,$phase,$reason,$target,$mode,$uv)";
            foreach (var name in new[] { "$req", "$epoch", "$phase", "$reason", "$target", "$mode", "$uv" })
                guard.Parameters.Add(name, SqliteType.Integer);
            guard.Prepare();
            var v = save.Parameters;
            while (await queue.Reader.WaitToReadAsync())
            {
                if (!queue.Reader.Completion.IsCompleted && queue.Reader.Count < 128) await Task.Delay(150);
                using var tx = db.BeginTransaction();
                save.Transaction = guard.Transaction = tx;
                int count = 0;
                while (count < 512 && queue.Reader.TryRead(out var p))
                {
                    v[0].Value = p.Ms; v[1].Value = p.Sequence; v[2].Value = p.Segment;
                    v[3].Value = p.Mode; v[4].Value = (int)p.Kind; v[5].Value = p.Detail;
                    v[6].Value = p.Unit; v[7].Value = p.Places; v[8].Value = (long)p.Tick;
                    v[9].Value = (long)p.Boot; v[10].Value = (long)p.Generation;
                    save.ExecuteNonQuery();
                    if (p.Guard is { } e)
                    {
                        var a = guard.Parameters;
                        a[0].Value = (long)e.Request;
                        a[1].Value = (long)e.Epoch;
                        a[2].Value = (int)e.Phase;
                        a[3].Value = (int)e.Reason;
                        a[4].Value = e.Target;
                        a[5].Value = e.Measured;
                        a[6].Value = e.Microvolts;
                        guard.ExecuteNonQuery();
                    }
                    ++count;
                }
                tx.Commit();
                Interlocked.Add(ref Committed, count);
            }
            if (Error == null)
            {
                using var end = db.CreateCommand();
                end.CommandText = "UPDATE session SET closed=1";
                end.ExecuteNonQuery();
            }
        }
        catch (Exception e) { Error = "Recording stopped · " + e.Message; queue.Writer.TryComplete(); }
    }
}

public record MeterSegment(long Id, byte Mode, long Start, long End)
{
    public override string ToString() => $"#{Id}   {MeterPoint.Function(Mode)}   ·   {TimeSpan.FromMilliseconds(End - Start):g}";
}
public record MeterView(MeterPoint[] Points, MeterPoint[] Events, long Count, double Min, double Avg, double Max,
    long Breaks, bool? ClosedAtStart);

public sealed class MeterArchive
{
    public string Path { get; }
    public DateTimeOffset Utc { get; }
    public long Start { get; }
    public string Serial { get; }
    public bool Complete { get; }

    readonly bool hasInterlocks;
    public MeterArchive(string path)
    {
        Path = path;
        using var db = MeterStore.Open(path);
        using var cmd = db.CreateCommand();
        cmd.CommandText = "SELECT * FROM pragma_application_id(),pragma_user_version()";
        using (var info = cmd.ExecuteReader())
        {
            if (!info.Read() || info.GetInt32(0) != 1330851156 || info.GetInt32(1) is not (1 or 2))
                throw new InvalidDataException("Unknown meter recording version.");
            hasInterlocks = info.GetInt32(1) == 2;
        }
        cmd.CommandText = "SELECT serial,utc,start,closed FROM session LIMIT 1";
        using var data = cmd.ExecuteReader();
        if (!data.Read()) throw new InvalidDataException("Missing session");
        Serial = data.GetString(0);
        Utc = DateTimeOffset.Parse(data.GetString(1), CultureInfo.InvariantCulture);
        Start = data.GetInt64(2);
        Complete = data.GetBoolean(3);
    }

    public MeterSegment[] Segments()
    {
        using var db = MeterStore.Open(Path);
        using var c = db.CreateCommand();
        c.CommandText = "SELECT id,mode,first,last FROM segments ORDER BY id";
        using var rows = c.ExecuteReader();
        List<MeterSegment> result = [];
        while (rows.Read())
        {
            long start = rows.GetInt64(2), end = rows.GetInt64(3);
            byte mode = rows.GetByte(1);
            if (mode >= 8 || start < Start || end < start || end > TimeSpan.MaxValue.TotalMilliseconds)
                throw new InvalidDataException("Invalid segment boundaries.");
            result.Add(new(rows.GetInt64(0), mode, start, end));
        }
        return result.ToArray();
    }
    static MeterPoint Point(SqliteDataReader r)
    {
        var p = new MeterPoint(r.GetInt64(0), r.GetInt64(1), r.GetInt64(2), r.GetByte(3), (MeterKind)r.GetByte(4),
            r.GetInt32(5), r.GetByte(6), r.GetByte(7), checked((uint)r.GetInt64(8)), checked((uint)r.GetInt64(9)),
            checked((uint)r.GetInt64(10)));
        if (p.Unit > 7 || p.Places > 6 || p.Kind > MeterKind.Interlock || p.Ms < 0 || p.Ms > TimeSpan.MaxValue.TotalMilliseconds)
            throw new InvalidDataException("Invalid meter row.");
        if (p.Kind == MeterKind.Interlock)
        {
            if (r.FieldCount < 19 || r.IsDBNull(12)) throw new InvalidDataException("Missing interlock data");
            var e = new GuardEvent(p.Tick, checked((uint)r.GetInt64(12)), checked((uint)r.GetInt64(13)), r.GetInt32(18),
                (GuardPhase)r.GetByte(14), (GuardReason)r.GetByte(15), r.GetByte(16), r.GetByte(17));
            if (!e.Valid) throw new InvalidDataException("Invalid interlock data");
            p = p with { Guard = e };
        }
        return p;
    }

    public IEnumerable<MeterPoint> Read(long id, long left, long right, CancellationToken cancel = default, bool events = false, Action? throttle = null)
    {
        using var db = MeterStore.Open(Path);
        using var cmd = db.CreateCommand();
        // Release the read lock between pages so a long export cannot block live commits.
        cmd.CommandText = "SELECT max(rowid) FROM log";
        if (cmd.ExecuteScalar() is not long ceiling) yield break;
        cmd.CommandText = (hasInterlocks
            ? "SELECT log.*,log.rowid,g.request,g.epoch,g.phase,g.reason,g.target,g.measured,g.microvolts FROM log LEFT JOIN guard_event g ON log.rowid=g.log_id "
            : "SELECT *,rowid FROM log ") +
            "WHERE ms BETWEEN $a AND $b AND (ms,log.rowid)>($a,$id) AND log.rowid<=$max" +
            (id < 0 ? "" : " AND segment=$s") + (events ? " AND kind<>0" : "") + " ORDER BY ms,log.rowid LIMIT 4096";
        cmd.Parameters.AddWithValue("$a", left);
        cmd.Parameters.AddWithValue("$b", right);
        if (id >= 0) cmd.Parameters.AddWithValue("$s", id);
        cmd.Parameters.AddWithValue("$max", ceiling);
        var key = cmd.Parameters.AddWithValue("$id", 0L);
        List<MeterPoint> page = new(4096);
        do
        {
            throttle?.Invoke();
            page.Clear();
            long last = 0;
            using (var rows = cmd.ExecuteReader())
            {
                while (rows.Read())
                {
                    cancel.ThrowIfCancellationRequested();
                    page.Add(Point(rows)); last = rows.GetInt64(11);
                }
            }
            if (page.Count == 0) yield break;
            cmd.Parameters["$a"].Value = page[^1].Ms;
            key.Value = last;
            foreach (var p in page) yield return p;
        } while (page.Count == 4096);
    }

    public MeterView View(long id, long left, long right, CancellationToken cancel = default, Action? throttle = null)
    {
        using var db = MeterStore.Open(Path);
        using var cmd = db.CreateCommand();
        cmd.CommandText = "SELECT kind FROM log WHERE segment=$s AND ms<$a AND kind<>0 AND kind IN (6,7,8,10,11,12,13,14,15,16,17,18,21) ORDER BY ms DESC,rowid DESC LIMIT 1";
        cmd.Parameters.AddWithValue("$s", id);
        cmd.Parameters.AddWithValue("$a", left);
        bool? closed = (MeterKind)Convert.ToInt32(cmd.ExecuteScalar()) switch
        {
            MeterKind.Contact => true,
            MeterKind.Disconnect or MeterKind.Overwrite or MeterKind.Unconfirmed or MeterKind.Switching or MeterKind.Interlock => null,
            _ => false
        };
        return Summarize(Read(id, left, right, cancel, throttle: throttle), left, right, closed);
    }

    public static MeterView Summarize(IEnumerable<MeterPoint> source, long left, long right, bool? closed = false)
    {
        List<MeterPoint> data = [];
        Queue<MeterPoint> markers = new();
        double min = double.PositiveInfinity, max = double.NegativeInfinity, mean = 0;
        long count = 0, breaks = 0, bucket = -1, width = Math.Max(1, (right - left) / 1400);
        long boundaryColumn = -1;
        int columnStart = 0;
        MeterPoint lo = default, hi = default;
        void Flush()
        {
            if (bucket < 0) return;
            data.Add(lo.Ms <= hi.Ms ? lo : hi);
            if (lo != hi) data.Add(lo.Ms <= hi.Ms ? hi : lo);
            bucket = -1;
        }
        foreach (var p in source)
        {
            if (p.Ms < left || p.Ms > right) continue;
            if (p.Kind != MeterKind.Value)
            {
                if (p.Kind == MeterKind.Break) ++breaks;
                if (markers.Count >= 1000) markers.Dequeue();
                markers.Enqueue(p);
                if (p.Gap || p.Kind is MeterKind.Contact or MeterKind.Open or MeterKind.Break)
                {
                    Flush();
                    long boundary = (p.Ms - left) / width;
                    if (boundary != boundaryColumn) { boundaryColumn = boundary; columnStart = data.Count; }
                    // Bound very dense toggles. Keep edges and final state, and
                    // break the line when the interval is too dense to resolve.
                    if (data.Count - columnStart < 8) data.Add(p);
                    else
                    {
                        data.RemoveRange(columnStart + 6, data.Count - columnStart - 6);
                        data.Add(p with { Kind = MeterKind.Invalid });
                        data.Add(p);
                    }
                }
                continue;
            }
            double x = p.Normalized;
            min = Math.Min(min, x); max = Math.Max(max, x); mean += (x - mean) / ++count;
            long col = (p.Ms - left) / width;
            if (col != bucket) { Flush(); bucket = col; lo = hi = p; }
            if (x < lo.Normalized) lo = p;
            if (x > hi.Normalized) hi = p;
        }
        Flush();
        return new(data.ToArray(), markers.Reverse().ToArray(), count, min, mean, max, breaks, closed);
    }

    public void Export(string output, long segment = -1, long from = 0, long to = long.MaxValue, CancellationToken token = default)
    {
        using var file = new StreamWriter(new FileStream(output, FileMode.CreateNew, FileAccess.Write, FileShare.None), new System.Text.UTF8Encoding(true));
        file.WriteLine("utc,elapsed_ms,segment,function,kind,filtered_value,unit,detail,sequence,device_tick,boot,generation,request,epoch,phase,reason,target,voltage_type,detected_uV");
        foreach (var p in Read(segment, from, to, token))
        {
            var numeric = p.Kind == MeterKind.Value;
            string value = numeric ? p.Value.ToString("F" + p.Places, CultureInfo.InvariantCulture) : "";
            string extra = p.Guard is { } e ? FormattableString.Invariant($"{e.Request},{e.Epoch},{e.Phase},{e.Reason},{e.Name},{(e.Measured == 0 ? "DC" : e.Measured == 1 ? "AC" : "")},{(e.Measured == 255 ? "" : e.Microvolts.ToString(CultureInfo.InvariantCulture))}") : ",,,,,,";
            file.WriteLine(FormattableString.Invariant($"{Utc.AddMilliseconds(p.Ms):O},{p.Ms - Start},{p.Segment},{MeterPoint.Function(p.Mode)},{p.Kind},{value},{(numeric ? MeterPoint.Units[p.Unit] : "")},{(numeric ? "" : p.Detail.ToString(CultureInfo.InvariantCulture))},{p.Sequence},{p.Tick},{p.Boot},{p.Generation},{extra}"));
        }
    }
}
