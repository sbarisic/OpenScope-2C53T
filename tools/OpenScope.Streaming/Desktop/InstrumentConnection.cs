using System.IO;
using System.Windows;

namespace OpenScope.Streaming;

public partial class MainWindow
{
    // One session owns the serial number. Each live page borrows the port
    // until its worker has fully stopped, including any pending file footer.
    CancellationTokenSource? activeReader;
    int? requestedPage;
    bool switching;
    MeterSession? parkedMeter;
    int scopeSource = 7, testSource = 1;

    void ChoosePage(int page)
    {
        changing = true;
        try { Navigation.SelectedIndex = page; }
        finally { changing = false; }
    }

    void ShowInstrument(int page)
    {
        bool reviewing = Navigation.SelectedIndex == 3;
        if (page < 0)
        {
            instrument = -1;
            if (!reviewing)
            {
                ChoosePage(-1);
                LivePanel.Visibility = MeterPanel.Visibility = Visibility.Collapsed;
                ArchivePanel.Visibility = Visibility.Collapsed;
                IdlePanel.Visibility = Visibility.Visible;
                PageHeading.Text = "Select instrument";
            }
            return;
        }
        // Keep the recording viewer open even if the device changes in the background.
        if (!reviewing) ChoosePage(page);
        DisplayPage(page, background: reviewing);
    }

    void RequestPage(int page)
    {
        int prior = ArchivePanel.Visibility == Visibility.Visible ? 3 : instrument;
        var currentReader = activeReader;
        if (switching || testing || activeReader == null || requestedPage != null)
        {
            ChoosePage(prior);
            Status.Text = testing ? "Finish the benchmark before changing instruments." : "Waiting for the current switch…";
            return;
        }
        if ((link?.Writer != null || snapshots?.Recording == true) &&
            MessageBox.Show(this, "Changing instrument will finish the current capture. Save and switch?",
                "Finish capture", MessageBoxButton.OKCancel, MessageBoxImage.Question, MessageBoxResult.Cancel) != MessageBoxResult.OK)
        {
            ChoosePage(prior);
            return;
        }
        if (activeReader != currentReader || switching || cancel == null || cancel.IsCancellationRequested)
        {
            ShowInstrument(instrument);
            return;
        }
        requestedPage = page;
        switching = true;
        Status.Text = "Switching instrument…";
        activeReader.Cancel();
    }

    bool ConfirmReturn(byte function)
    {
        if (function <= 1) return true;
        if (function >= 8)
        {
            Status.Text = "Select a supported function on the handheld.";
            return false;
        }
        return MessageBox.Show(this, $"Return to {MeterPoint.Function(function)}?\n\nDisconnect the leads from the circuit and check the meter jacks first.",
            "Confirm meter wiring", MessageBoxButton.OKCancel, MessageBoxImage.Warning, MessageBoxResult.Cancel) == MessageBoxResult.OK;
    }

    // Only observation is retried. Never replay a switch after USB loss. The
    // stream image returns through Settings, so wait for that specific state
    // before applying a pending meter/scope destination once.
    async Task<InstrumentState> SwitchInstrument(IMonitor device, Instrument? expected, Instrument target, CancellationToken token)
    {
        bool leaving = false, sent = false;
        long deadline = Environment.TickCount64 + 14000;
        while (true)
        {
            token.ThrowIfCancellationRequested();
            try
            {
                using var io = await Task.Run(device.Open, token);
                await Task.Delay(device.SettleMs, token);
                var state = await Task.Run(() => InstrumentState.Read(io), token);
                if (state.Mode == target) return state;
                if (!sent && !state.Pending)
                {
                    if (leaving && state.Mode == Instrument.Streaming)
                    {
                        if (Environment.TickCount64 > deadline) return state;
                        await Task.Delay(250, token);
                        continue;
                    }
                    if (leaving ? state.Mode != Instrument.Settings : expected.HasValue && state.Mode != expected) return state;
                    if (target == Instrument.Meter && state.Mode != Instrument.Streaming && !ConfirmReturn(state.Function)) return state;
                    token.ThrowIfCancellationRequested();
                    leaving = state.Mode == Instrument.Streaming;
                    sent = !leaving;
                    Status.Text = leaving || target == Instrument.Streaming ? "Switching FPGA image…" : "Waiting for the handheld…";
                    await Task.Run(() => state.Request(io, target), token);
                    await Task.Delay(leaving || target == Instrument.Streaming ? 950 : 160, token);
                    if (!leaving && target != Instrument.Streaming)
                        return await Task.Run(() => InstrumentState.Read(io), token);
                }
                else if (!state.Pending) return state;
            }
            catch (Exception e) when ((leaving || sent) && e is IOException or TimeoutException or UnauthorizedAccessException or InvalidOperationException)
            {
                Status.Text = "Waiting for USB to return…";
            }
            if (Environment.TickCount64 >= deadline) throw new IOException("Handheld did not confirm the requested instrument.");
            await Task.Delay(250, token);
        }
    }

    async Task<InstrumentState?> WaitForInstrument(IMonitor device, CancellationToken token)
    {
        while (!token.IsCancellationRequested)
        {
            try
            {
                using var io = await Task.Run(device.Open, token);
                await Task.Delay(device.SettleMs, token);
                while (!token.IsCancellationRequested)
                {
                    var current = await Task.Run(() => InstrumentState.Read(io), token);
                    if (current.Page >= 0) return current;
                    Status.Text = current.Mode == Instrument.Settings ? "Handheld in Settings" : "Signal generator active";
                    await Task.Delay(320, token);
                }
            }
            catch (Exception e) when (e is IOException or TimeoutException or UnauthorizedAccessException or InvalidOperationException)
            {
                Status.Text = "Waiting for the same scope…";
                await Task.Delay(550, token);
            }
        }
        return null;
    }

    async Task RunConnected(Port port, IMonitor device, CancellationToken token)
    {
        int page = instrument;
        try
        {
            while (!token.IsCancellationRequested)
            {
                switching = false;
                ShowInstrument(page);
                using var reader = CancellationTokenSource.CreateLinkedTokenSource(token);
                activeReader = reader;
                var ct = reader.Token;
                InstrumentState? changed = null;
                try
                {
                    if (page < 0) changed = await WaitForInstrument(device, ct);
                    else
                    {
                        var follow = new FollowingMonitor(device, InstrumentState.FromPage(page));
                        if (page == 2) await ConnectMeter(port, follow, ct);
                        else if (page == 0) await ConnectSnapshots(follow, ct);
                        else
                        {
                            if (!CheckTuning()) break;
                            await ConnectStream(port, follow, ct);
                            if (streamExit) changed = new InstrumentState(Instrument.Settings, 255, false);
                        }
                        changed = follow.Changed ?? changed;
                    }
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
                finally { activeReader = null; }
                if (token.IsCancellationRequested) break;
                if (requestedPage is int next)
                {
                    requestedPage = null;
                    var target = InstrumentState.FromPage(next);
                    Instrument? expected = page < 0 ? null : InstrumentState.FromPage(page);
                    try
                    {
                        var state = await SwitchInstrument(device, expected, target, token);
                        page = state.Mode == target ? next : state.Page;
                    }
                    catch (Exception ex) when (ex is IOException or InvalidOperationException or UnauthorizedAccessException or TimeoutException or NotSupportedException or InvalidDataException)
                    {
                        Status.Text = ex.Message;
                        if (ex is NotSupportedException) MessageBox.Show(this, ex.Message, "Instrument switch");
                        page = -1;
                    }
                }
                else if (changed.HasValue) page = changed.Value.Page;
                else break;
            }
        }
        finally
        {
            if (parkedMeter != null)
            {
                await parkedMeter.StopFile();
                MeterPath.Text = parkedMeter.FileStatus;
                parkedMeter = null;
            }
            History.Freeze();
            requestedPage = null;
            switching = false;
        }
    }

    bool streamExit;
    async Task ConnectStream(Port port, IMonitor device, CancellationToken token)
    {
        streamExit = false;
        link = NewLink(port, false, device);
        tuneError = "";
        Detector.IsEnabled = Benchmark.IsEnabled = Rates.IsEnabled = PlanDisk.IsEnabled = false;
        Ranges.IsEnabled = Coupling.IsEnabled = Source.IsEnabled = false;
        try
        {
            await Task.Run(() => link.Run(token));
            Status.Text = link.Status;
            streamExit = link.ExitedOnDevice;
        }
        finally
        {
            Footer.Text = link.FileStatus;
            tuneError = "";
            Detector.IsEnabled = Benchmark.IsEnabled = Rates.IsEnabled = PlanDisk.IsEnabled = true;
            link = null;
            Record.Content = "Record raw";
            Record.IsEnabled = false;
            Hint.Text = "Stopped";
            Ranges.IsEnabled = Coupling.IsEnabled = Source.IsEnabled = true;
        }
    }
}
