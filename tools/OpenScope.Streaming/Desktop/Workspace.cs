using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace OpenScope.Streaming;

public partial class MainWindow
{
    sealed record Input(int Id, string Name)
    {
        public override string ToString() => Name;
    }
    static readonly Input[] Sources = [
        new(0,"Analog input"),new(1,"FPGA test"),new(2,"MCU test"),new(3,"MCU +20%"),
        new(4,"FPGA runs"),new(5,"FPGA triangle"),new(6,"Packed ramp"),
        new(7,"Scope CH1"),new(8,"Scope CH2"),new(9,"CH1 + CH2"),new(10,"CH1 250 MS/s")];
    int SourceId => (Source.SelectedItem as Input)?.Id ?? 0;
    int instrument = 2;
    MeterSession? meter;
    bool compact, changing, loading;
    CancellationTokenSource? reviewOpen;
    long recordingStart;
    volatile bool recording, underPressure;
    static readonly string Preferences = System.IO.Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "OpenScope", "appearance.txt");

    void SetupShell()
    {
        Functions.ItemsSource = MeterPoint.Functions;
        try
        {
            if (File.Exists(Preferences))
            {
                var prefs = File.ReadAllLines(Preferences);
                compact = prefs.FirstOrDefault() == "compact";
                if (int.TryParse(prefs.ElementAtOrDefault(1), out int id)) GraphTheme.SelectedIndex = Math.Clamp(id, 0, 2);
            }
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
        ApplyRail();
        Palette();
        GraphTheme.SelectionChanged += (_, _) => { Palette(); SavePreferences(); };
        SystemEvents.UserPreferenceChanged += ThemeChanged;
        Closed += (_, _) => { SystemEvents.UserPreferenceChanged -= ThemeChanged; History.Shutdown(); Review.Shutdown(); };
        Navigation.SelectionChanged += Navigate;
        Navigation.SelectedIndex = 2;
        Review.Busy = () => recording || testing;
        Review.Pressure = () => underPressure;
        Review.CanPlay = () => link == null && !testing;
        History.AttachLive(null);
    }
    void ThemeChanged(object sender, UserPreferenceChangedEventArgs e) => Dispatcher.BeginInvoke(Palette);
    void SavePreferences()
    {
        try
        {
            Directory.CreateDirectory(System.IO.Path.GetDirectoryName(Preferences)!);
            File.WriteAllLines(Preferences, [compact ? "compact" : "expanded", GraphTheme.SelectedIndex.ToString()]);
        }
        catch (Exception e) { Status.Text = e.Message; }
    }
    void ApplyRail()
    {
        Rail.Width = compact ? 54 : 190;
        Brand.Visibility = GraphTheme.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        foreach (ListBoxItem item in Navigation.Items)
            ((StackPanel)item.Content).Children[1].Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
    }
    void CollapseRail(object sender, RoutedEventArgs e) { compact = !compact; ApplyRail(); SavePreferences(); }
    void Palette()
    {
        bool systemDark =
            Registry.GetValue(@"HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize",
                "AppsUseLightTheme", 1) is 0;
        Resources["ShellBg"] = SystemParameters.HighContrast ? SystemColors.WindowBrush :
            new SolidColorBrush(systemDark ? Color.FromRgb(32, 32, 32) : Color.FromRgb(243, 245, 248));
        bool dark = GraphTheme.SelectedIndex == 2 || (GraphTheme.SelectedIndex == 0 && systemDark);
        if (SystemParameters.HighContrast) dark = SystemColors.WindowColor.R < 128;
        void Set(string key, string day, string night)
        {
            var brush = new SolidColorBrush((Color)ColorConverter.ConvertFromString("#" + (dark ? night : day)));
            brush.Freeze(); Resources[key] = brush;
        }
        Set("PlotBg", "FFFFFF", "101B26"); Set("GridInk", "DDE5ED", "2B3F51"); Set("TextInk", "42576E", "B8CCDD");
        Set("Ink", "0064AF", "FFCB69"); Set("Ink2", "833197", "62CBFF"); Set("AuxInk", "096954", "74DDC7");
        if (SystemParameters.HighContrast)
        {
            Resources["PlotBg"] = SystemColors.WindowBrush;
            Resources["TextInk"] = Resources["Ink"] = SystemColors.WindowTextBrush;
            Resources["Ink2"] = Resources["AuxInk"] = SystemColors.HotTrackBrush;
            Resources["GridInk"] = SystemColors.GrayTextBrush;
        }
        dense.Light = !dark;
        drawn = null;
        Review.Repaint(); History.Repaint();
    }

    void Navigate(object sender, SelectionChangedEventArgs e)
    {
        if (changing || Navigation.SelectedIndex < 0) return;
        int n = Navigation.SelectedIndex;
        if (n != 3 && n != instrument && (cancel != null || testing))
        {
            RequestPage(n);
            return;
        }
        DisplayPage(n);
    }

    void DisplayPage(int n, bool background = false)
    {
        if (!background)
        {
            IdlePanel.Visibility = Visibility.Collapsed;
            PageHeading.Text = ((ListBoxItem)Navigation.Items[n]).ToolTip.ToString();
            ArchivePanel.Visibility = n == 3 ? Visibility.Visible : Visibility.Collapsed;
            MeterPanel.Visibility = n == 2 ? Visibility.Visible : Visibility.Collapsed;
            LivePanel.Visibility = n is 0 or 1 or 4 ? Visibility.Visible : Visibility.Collapsed;
            Connect.Visibility = n == 3 && cancel == null ? Visibility.Collapsed : Visibility.Visible;
            Devices.Visibility = Scan.Visibility = n == 3 && cancel == null ? Visibility.Collapsed : Visibility.Visible;
            if (n == 3) return;
            Review.StopPlayback();
        }
        if (n == instrument && n != 2 && Source.Items.Count > 0) return;
        if (SourceId >= 7) scopeSource = SourceId;
        if (SourceId is >= 1 and <= 6) testSource = SourceId;
        instrument = n;
        if (n == 2 || testing) return;
        BenchOptions.Visibility = n == 4 ? Visibility.Visible : Visibility.Collapsed;
        Source.ItemsSource = Sources.Where(x => n switch { 0 => x.Id >= 7, 1 => x.Id == 0, _ => x.Id is >= 1 and <= 6 }).ToArray();
        Source.SelectedItem = Sources[n == 0 ? scopeSource : n == 4 ? testSource : 0];
        SelectSource();
    }

    async Task ConnectMeter(Port port, IMonitor device, CancellationToken token)
    {
        var client = meter = parkedMeter ?? new MeterSession(device, port.Serial);
        parkedMeter = null;
        History.AttachLive(client);
        MeterPath.Text = client.FileStatus;
        lastMode = -1; lastRevision = -1;
        try
        {
            await Task.Run(() => client.Run(token, retainRecording: true, connection: device));
            Status.Text = client.Status;
        }
        finally
        {
            if (client.Store != null) parkedMeter = client;
            MeterPath.Text = client.FileStatus;
            meter = null;
            LiveNumber.Text = "—";
            MeterNotice.Text = "Disconnected";
            RecordMeter.IsEnabled = Apply.IsEnabled = false;
            CancelCheck.Visibility = Visibility.Collapsed;
        }
    }

    int lastMode = -1;
    long lastRevision = -1;
    void UpdateShell()
    {
        bool active = meter?.Store != null || link?.Writer != null || snapshots?.Recording == true;
        bool paused = parkedMeter?.Store != null;
        if (!recording && active) recordingStart = Environment.TickCount64;
        recording = active;
        underPressure = link?.Writer?.Backlog > 256 || snapshots?.Backlog > 128 || meter?.Store?.Backlog > 256;
        if (!switching && !LivePanel.IsVisible && snapshots is { } reader)
            Status.Text = reader.Status + "    " + reader.FileStatus;
        GlobalStop.Visibility = active || paused ? Visibility.Visible : Visibility.Collapsed;
        GlobalInfo.Text = active ? $"●  Recording   {TimeSpan.FromMilliseconds(Environment.TickCount64 - recordingStart):hh\\:mm\\:ss}" :
            cancel == null ? "" : Devices.SelectedItem?.ToString();
        if (paused) GlobalInfo.Text = (active ? GlobalInfo.Text + "    ·    " : "") + "Meter log paused";
        if (!active && Navigation.SelectedIndex == 3 && link is { WriterFailed: true } failed) GlobalInfo.Text = failed.FileStatus;
        if (active)
        {
            if (link is { } l) GlobalInfo.Text += $"    ·    {l.Missing:N0} lost    {l.Writer?.QueueDrops:N0} disk drops";
            if (meter is { } client) GlobalInfo.Text += $"    ·    {client.Gaps:N0} gaps    {client.Store?.Committed:N0} saved";
            if (underPressure) GlobalInfo.Text += "    ·    Review paused";
        }
        if (switching) return;
        if (meter is not { } m) return;
        var s = m.State;
        var guard = m.Interlock;
        CancelCheck.Visibility = m.Online && guard is { Active: true, Remote: true } ? Visibility.Visible : Visibility.Collapsed;
        bool ready = m.Online && guard is not { Active: true } && s is { Ready: true } && s.Result is not (1 or 2);
        Status.Text = m.FileStatus.StartsWith("Recording stopped") ? m.FileStatus : m.Status;
        if (s != null && s.Mode != lastMode)
        {
            lastMode = s.Mode;
            Functions.SelectedIndex = s.Mode < 8 ? s.Mode : -1;
        }
        Apply.IsEnabled = m.Online && s is { Mode: < 8 } && (s.Flags & 8) == 0 && s.Result is not (1 or 2)
            && guard is not { Active: true } && (Functions.SelectedIndex < 2 || guard != null)
            && Functions.SelectedIndex >= 0 && Functions.SelectedIndex != s.Mode;
        RecordMeter.Content = active ? "Stop recording" : "Record session";
        RecordMeter.IsEnabled = active || ready;
        MeterPath.Text = m.FileStatus;
        MeterPath.ToolTip = m.FileStatus;
        MeterNotice.Text = !ready ? m.Status : MeterPoint.Function(lastMode) +
            ((s!.Flags & 4) != 0 ? "    ·    Handheld HOLD, logging stays live" : "") +
            (lastMode == 7 ? ((s.Flags & 2) != 0 ? "    ·    Fast" : "    ·    Threshold, no brief breaks") +
                ((s.Flags & 16) != 0 ? "    ·    Contact" : "    ·    Open") : "");
        if (!ready) { LiveNumber.Text = "—"; }
        if (lastRevision != m.Revision || (ready && LiveNumber.Text == "—"))
        {
            lastRevision = m.Revision;
            if (ready)
            {
                var p = m.Recent().LastOrDefault(x => x.Boot == s!.Boot && x.Generation == s.Generation && x.Mode == s.Mode &&
                    (x.Kind == MeterKind.Value || x.Gap || x.Kind == MeterKind.Function));
                LiveNumber.Text = p.Kind == MeterKind.Value && p.Sequence > 0 ? p.Label :
                    p.Kind == MeterKind.Overload ? "OL" : "—";
                if (p.Kind is MeterKind.Function or MeterKind.Switching) MeterNotice.Text = "Waiting for a fresh reading…";
            }
            History.LiveChanged();
        }
    }

    void CancelCheckClick(object sender, RoutedEventArgs e) => meter?.CancelInterlock();
    void ApplyMeter(object sender, RoutedEventArgs e)
    {
        if (meter is not { State: { } s } m || Functions.SelectedIndex < 0) return;
        byte mode = (byte)Functions.SelectedIndex;
        if (m.Interlock != null)
        {
            try { m.Select(mode, s.Generation, s.Boot); }
            catch (InvalidOperationException ex) { MeterNotice.Text = ex.Message; }
            return;
        }
        string notice = mode switch
        {
            2 or 4 => "Verify the mA input and a series connection.",
            3 or 5 => "Verify the A input and a series connection.",
            6 or 7 => "Disconnect circuit power and discharge capacitors. Check V/Ω and COM.",
            _ => "Check the V and COM inputs."
        };
        if (MessageBox.Show(this, $"Switch to {MeterPoint.Function(mode)}?\n\nDisconnect probes from the circuit before moving leads. {notice}",
            "Confirm meter wiring", MessageBoxButton.OKCancel, MessageBoxImage.Warning, MessageBoxResult.Cancel) != MessageBoxResult.OK) return;
        try { if (m == meter) m.Select(mode, s.Generation, s.Boot); }
        catch (Exception ex) { MessageBox.Show(this, ex.Message); }
    }
    async void ToggleMeterFile(object sender, RoutedEventArgs e)
    {
        if (meter is not { } m) return;
        try
        {
            if (m.Store != null) { await m.StopFile(); History.FileStopped(); return; }
            var dlg = new SaveFileDialog { Filter = "OpenScope meter session|*.osmeter", FileName = $"Meter-{DateTime.Now:yyyyMMdd-HHmmss}.osmeter" };
            if (dlg.ShowDialog(this) == true && m == meter)
            {
                m.StartFile(dlg.FileName); History.LiveChanged();
            }
        }
        catch (Exception ex) { MessageBox.Show(this, ex.Message, "Meter recording"); }
    }
    async void StopActive(object sender, RoutedEventArgs e)
    {
        if (testing) cancel?.Cancel();
        else if (meter?.Store != null) ToggleMeterFile(sender, e);
        else if (snapshots?.Recording == true) ToggleCaptures(sender, e);
        else if (link?.Writer != null) ToggleRecording(sender, e);
        else if (parkedMeter is { } paused)
        {
            parkedMeter = null;
            await paused.StopFile();
            MeterPath.Text = paused.FileStatus;
        }
    }
    async void OpenRecording(object sender, RoutedEventArgs e)
    {
        if (loading) { reviewOpen?.Cancel(); return; }
        var pick = new OpenFileDialog { Filter = "OpenScope recordings|*.osmeter;*.scope.jsonl;*.jsonl;*.u8|All files|*.*" };
        if (pick.ShowDialog(this) != true) return;
        reviewOpen = new();
        var token = reviewOpen.Token;
        loading = true;
        ((Button)sender).Content = "Cancel indexing";
        FileInfoLabel.Text = System.IO.Path.GetFileName(pick.FileName);
        ReviewStatus.Text = "Indexing…";
        try
        {
            await Review.Open(pick.FileName, token);
            ReviewStatus.Text = Review.Summary;
        }
        catch (OperationCanceledException) { ReviewStatus.Text = "Indexing cancelled."; }
        catch (Exception ex) { ReviewStatus.Text = ex.Message; }
        finally
        {
            loading = false; ((Button)sender).Content = "Open recording…";
            reviewOpen.Dispose(); reviewOpen = null;
        }
    }
}
