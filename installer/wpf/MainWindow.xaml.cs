using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace Bloodline;

public sealed class Preferences
{
    public string GamePath { get; set; } = "";
    public bool OfflineConfirmed { get; set; }
    public bool Shortcut { get; set; } = true;
}

public sealed class Installation
{
    public string State { get; set; } = "Unknown";
    public bool Managed { get; set; }
    public bool Missing { get; set; }
    public bool Conflict { get; set; }
    public int FeatureMask { get; set; } = 2;
}

internal static class Package
{
    internal static readonly string Root = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "S3-Bloodline-Manager");
    internal static string Settings => Path.Combine(Root, "settings.json");
    internal static string Recovery => Path.Combine(Root, "recovery");
    internal static string LegacyManagerExe => Path.Combine(Root, "0.1.4", "S3-Bloodline-Manager.exe");
    internal static string ManagerExe => Path.Combine(Root, "0.1.4-ui2", "S3-Bloodline-Manager.exe");
    internal static string ShortcutPath => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "S3 - Bloodline.lnk");

    internal static void PlainPath(string path)
    {
        for (string? p = Path.GetFullPath(path); !string.IsNullOrEmpty(p); p = Path.GetDirectoryName(p))
        {
            if ((File.Exists(p) || Directory.Exists(p)) &&
                (File.GetAttributes(p) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("Reparse point refused: " + p);
        }
    }

    private static string Hash(Stream stream) => Convert.ToHexString(SHA256.HashData(stream));
    private static string HashFile(string path)
    {
        PlainPath(path);
        using var s = File.OpenRead(path);
        return Hash(s);
    }

    internal static string Prepare()
    {
        PlainPath(Root);
        Directory.CreateDirectory(Root);
        using var embedded = Assembly.GetExecutingAssembly().GetManifestResourceStream("Bloodline.Payload.zip")
            ?? throw new InvalidOperationException("Embedded payload is missing.");
        using var data = new MemoryStream();
        embedded.CopyTo(data);
        data.Position = 0;
        var id = Hash(data);
        var target = Path.Combine(Root, "payload-" + id);
        PlainPath(target);
        data.Position = 0;
        using var zip = new ZipArchive(data, ZipArchiveMode.Read, true);
        var entries = new Dictionary<string, ZipArchiveEntry>(StringComparer.OrdinalIgnoreCase);
        foreach (var e in zip.Entries)
        {
            if (string.IsNullOrEmpty(e.Name)) continue;
            var rel = e.FullName.Replace('/', Path.DirectorySeparatorChar);
            var candidate = Path.GetFullPath(Path.Combine(target, rel));
            if (!candidate.StartsWith(target + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                throw new IOException("Unsafe payload path.");
            if (!entries.TryAdd(Path.GetRelativePath(target, candidate), e))
                throw new IOException("Duplicate payload file.");
        }
        foreach (var required in new[] {"Manage-Mod.ps1", "install.ps1", "uninstall.ps1",
                     @"scripts\Detect-Environment.ps1", @"scripts\Set-S3Mode.ps1",
                     @"bin\Release\S3.dll", @"bin\Release\gta6-mod-sdk.dll", @"runtime\victory.exe"})
            if (!entries.ContainsKey(required)) throw new IOException("Payload file missing: " + required);

        void Verify(string root)
        {
            PlainPath(root);
            foreach (var pair in entries)
            {
                var file = Path.Combine(root, pair.Key);
                using var expected = pair.Value.Open();
                if (!File.Exists(file) || HashFile(file) != Hash(expected))
                    throw new IOException("Cached package was changed or is incomplete: " + pair.Key +
                                          ". Rename the cached package folder and reopen the manager.");
            }
        }
        if (Directory.Exists(target)) { Verify(target); return target; }

        var staging = Path.Combine(Root, "staging-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(staging);
        // Keep failed staging folders for inspection rather than deleting user data.
        foreach (var pair in entries)
        {
            var file = Path.Combine(staging, pair.Key);
            PlainPath(file);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            using var input = pair.Value.Open();
            using var output = new FileStream(file, FileMode.CreateNew, FileAccess.Write);
            input.CopyTo(output);
        }
        Verify(staging);
        Directory.Move(staging, target);
        return target;
    }

    internal static Preferences LoadSettings()
    {
        PlainPath(Settings);
        if (!File.Exists(Settings)) return new Preferences();
        return JsonSerializer.Deserialize<Preferences>(File.ReadAllText(Settings)) ?? new Preferences();
    }

    internal static void SaveSettings(Preferences settings)
    {
        PlainPath(Settings);
        var tmp = Path.Combine(Root, "settings-" + Guid.NewGuid().ToString("N") + ".tmp");
        try
        {
            File.WriteAllText(tmp, JsonSerializer.Serialize(settings));
            File.Move(tmp, Settings, true);
        }
        finally { if (File.Exists(tmp)) File.Delete(tmp); }
    }

    internal static void CreateShortcut()
    {
        var current = Environment.ProcessPath ?? throw new IOException("Executable path unavailable.");
        PlainPath(ManagerExe);
        Directory.CreateDirectory(Path.GetDirectoryName(ManagerExe)!);
        if (!string.Equals(Path.GetFullPath(current), ManagerExe, StringComparison.OrdinalIgnoreCase))
        {
            if (File.Exists(ManagerExe) && HashFile(ManagerExe) != HashFile(current))
                throw new IOException("A different manager already exists at " + ManagerExe + ". Review it before replacing.");
            if (!File.Exists(ManagerExe)) File.Copy(current, ManagerExe);
        }
        WithShortcut(true);
    }

    internal static void RemoveShortcut() => WithShortcut(false);
    private static void WithShortcut(bool create)
    {
        PlainPath(ShortcutPath);
        var exists = File.Exists(ShortcutPath);
        if (!exists && !create) return;
        var t = Type.GetTypeFromProgID("WScript.Shell") ?? throw new InvalidOperationException("Windows shortcut service unavailable.");
        dynamic shell = Activator.CreateInstance(t)!;
        dynamic link = shell.CreateShortcut(ShortcutPath);
        try
        {
            if (exists &&
                !string.Equals((string)link.TargetPath, ManagerExe, StringComparison.OrdinalIgnoreCase) &&
                !string.Equals((string)link.TargetPath, LegacyManagerExe, StringComparison.OrdinalIgnoreCase))
                throw new IOException("Existing desktop shortcut belongs to another installation. Left untouched.");
            if (create)
            {
                link.TargetPath = ManagerExe;
                link.Arguments = "--launch";
                link.WorkingDirectory = Path.GetDirectoryName(ManagerExe);
                link.Description = "S3 Bloodline offline Story Mode manager";
                link.Save();
            }
            else File.Delete(ShortcutPath);
        }
        finally
        {
            Marshal.FinalReleaseComObject(link);
            Marshal.FinalReleaseComObject(shell);
        }
    }
}

public partial class MainWindow : Window
{
    private Mutex? _mutex;
    private bool _ownsMutex, _busy, _ready, _gameOk;
    private string _package = "", _details = "";
    private Installation _installation = new();
    private Preferences _preferences = new();
    private CheckBox[] Groups => new[] { Player, WorldClock, Wallet, GodMode, Ammo, Wanted, Weapons };
    private int Mask => Groups.Select((x, i) => x.IsChecked == true ? 1 << i : 0).Sum();

    public MainWindow() => InitializeComponent();

    [DllImport("dwmapi.dll", PreserveSig = true)]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attribute, ref int value, int size);

    protected override void OnSourceInitialized(EventArgs e)
    {
        base.OnSourceInitialized(e);
        // Keep native window controls and request a dark caption where Windows supports it.
        int dark = 1;
        var hwnd = new System.Windows.Interop.WindowInteropHelper(this).Handle;
        if (DwmSetWindowAttribute(hwnd, 20, ref dark, sizeof(int)) != 0)
            DwmSetWindowAttribute(hwnd, 19, ref dark, sizeof(int));
    }

    private async void OnLoaded(object sender, RoutedEventArgs e)
    {
        _mutex = new Mutex(false, "Local\\S3-Bloodline-Manager-Operations");
        try { _ownsMutex = _mutex.WaitOne(0); }
        catch (AbandonedMutexException) { _ownsMutex = true; }
        if (!_ownsMutex)
        {
            MessageBox.Show(this, "Bloodline Manager is already open.", Title);
            Close(); return;
        }
        SetBusy(true, "Preparing and verifying embedded package…");
        try
        {
            _package = await Task.Run(Package.Prepare);
            _preferences = Package.LoadSettings();
            GamePath.Text = _preferences.GamePath;
            Offline.IsChecked = _preferences.OfflineConfirmed;
            Shortcut.IsChecked = _preferences.Shortcut;
            await Refresh();
            _ready = true;
            CheckGame();
            Status.Text = "Ready. No changes are made until you choose an action.";
        }
        catch (Exception ex) { Fail(ex); }
        finally { SetBusy(false); }
        if (_ready && Environment.GetCommandLineArgs().Contains("--launch") &&
            _preferences.OfflineConfirmed && _gameOk && _installation.Managed &&
            !_installation.Conflict && !_installation.Missing)
            await LaunchGame();
    }

    private void OnClosing(object? sender, CancelEventArgs e)
    {
        if (_busy)
        {
            e.Cancel = true;
            MessageBox.Show(this, "An operation is running. Please do not interrupt it.", Title);
            return;
        }
        if (_ownsMutex) { _mutex?.ReleaseMutex(); _ownsMutex = false; }
        _mutex?.Dispose();
    }

    private void SetBusy(bool busy, string? message = null)
    {
        _busy = busy;
        Controls.IsEnabled = _ready && !busy;
        Progress.IsIndeterminate = busy;
        Progress.Visibility = busy ? Visibility.Visible : Visibility.Collapsed;
        if (message != null) Status.Text = message;
        UpdateButtons();
    }
    private void UpdateButtons()
    {
        if (Launch == null) return;
        var open = _ready && !_busy;
        var safe = open && !_installation.Conflict;
        var game = _gameOk && Offline.IsChecked == true;
        Install.IsEnabled = safe && !_installation.Managed && game;
        Update.IsEnabled = safe && _installation.Managed && !_installation.Missing && game;
        Repair.IsEnabled = safe && _installation.Managed;
        Uninstall.IsEnabled = safe && _installation.Managed && !_installation.Missing;
        Reset.IsEnabled = safe && _installation.Managed && !_installation.Missing;
        Apply.IsEnabled = Reset.IsEnabled;
        Launch.IsEnabled = safe && _installation.Managed && !_installation.Missing && game;
    }
    private void OnOptionsChanged(object sender, RoutedEventArgs e) { if (_ready) UpdateButtons(); }
    private void OnPathChanged(object sender, TextChangedEventArgs e) { if (_ready) CheckGame(); }
    private void OnBrowse(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog { Filter = "Game executable (*.exe)|*.exe", CheckFileExists = true, Multiselect = false };
        if (dialog.ShowDialog(this) == true) GamePath.Text = dialog.FileName;
    }
    private void OnDragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }
    private void OnDrop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] files && files.Length == 1) GamePath.Text = files[0];
        e.Handled = true;
    }

    private void CheckGame()
    {
        _gameOk = false;
        string message;
        try
        {
            var p = GamePath.Text.Trim().Trim('"');
            if (p.Length == 0) throw new IOException("Select your game executable.");
            if (!Path.GetExtension(p).Equals(".exe", StringComparison.OrdinalIgnoreCase)) throw new IOException("Select an EXE file.");
            using var fs = File.Open(p, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            using var br = new BinaryReader(fs);
            if (fs.Length < 64 || br.ReadUInt16() != 0x5A4D) throw new IOException("Invalid DOS/PE header.");
            fs.Position = 0x3c;
            var pe = br.ReadInt32();
            if (pe < 64 || pe > fs.Length - 88) throw new IOException("Invalid PE offset.");
            fs.Position = pe;
            if (br.ReadUInt32() != 0x4550 || br.ReadUInt16() != 0x8664) throw new IOException("Not an AMD64 PE image.");
            fs.Position = pe + 8;
            var stamp = br.ReadUInt32();
            fs.Position = pe + 20;
            var optionalSize = br.ReadUInt16();
            if (optionalSize < 64 || pe + 24L + optionalSize > fs.Length) throw new IOException("Truncated optional header.");
            fs.Position = pe + 24;
            if (br.ReadUInt16() != 0x20b) throw new IOException("Not a PE32+ executable.");
            fs.Position = pe + 80;
            var size = br.ReadUInt32();
            if (stamp != 0x6AF783D4 || size != 0x0B06D000)
                throw new IOException($"Unsupported PE header: timestamp {stamp:X8}, image size {size:X8}.");
            _gameOk = true;
            message = "Header matches supported build — runtime and feature checks still required.";
        }
        catch (Exception ex) { message = ex.Message; }
        GameStatus.Text = message;
        GameStatus.Foreground = new SolidColorBrush(_gameOk ? Color.FromRgb(62, 210, 135) : Color.FromRgb(255, 158, 120));
        UpdateButtons();
    }

    private async Task<string> Backend(string action, int mask)
    {
        var psi = new ProcessStartInfo
        {
            FileName = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), @"WindowsPowerShell\v1.0\powershell.exe"),
            WorkingDirectory = _package,
            UseShellExecute = false, CreateNoWindow = true,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        foreach (var a in new[] {"-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "RemoteSigned",
                     "-File", Path.Combine(_package, "Manage-Mod.ps1"), "-Action", action,
                     "-PackageRoot", _package, "-RecoveryRoot", Package.Recovery, "-FeatureMask", mask.ToString()})
            psi.ArgumentList.Add(a);
        using var process = Process.Start(psi) ?? throw new IOException("Could not start installation backend.");
        var stdout = process.StandardOutput.ReadToEndAsync();
        var stderr = process.StandardError.ReadToEndAsync();
        await process.WaitForExitAsync();
        var output = await stdout;
        var error = await stderr;
        _details = action + Environment.NewLine + output + Environment.NewLine + error;
        if (process.ExitCode != 0)
            throw new IOException(string.IsNullOrWhiteSpace(error) ? output.Trim() : error.Trim());
        return output;
    }
    private async Task Refresh()
    {
        var raw = await Backend("Inspect", 2);
        _installation = JsonSerializer.Deserialize<Installation>(raw) ?? throw new IOException("Invalid installation status.");
        InstallStatus.Text = _installation.State;
        InstallStatus.Foreground = new SolidColorBrush(_installation.Conflict ? Color.FromRgb(255, 158, 120) : Color.FromRgb(245, 245, 245));
        for (int i = 0; i < Groups.Length; i++) Groups[i].IsChecked = (_installation.FeatureMask & (1 << i)) != 0;
        UpdateButtons();
    }
    private void SavePreferences()
    {
        _preferences.GamePath = GamePath.Text.Trim().Trim('"');
        _preferences.OfflineConfirmed = Offline.IsChecked == true;
        _preferences.Shortcut = Shortcut.IsChecked == true;
        Package.SaveSettings(_preferences);
    }
    private void Fail(Exception ex)
    {
        _details += Environment.NewLine + ex;
        Status.Text = "Operation stopped. " + ex.Message.Split(new[] {'\r','\n'}, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
        Status.Foreground = new SolidColorBrush(Color.FromRgb(255, 158, 120));
    }
    private void Success(string text)
    {
        Status.Text = text;
        Status.Foreground = new SolidColorBrush(Color.FromRgb(62, 210, 135));
    }
    private async Task Execute(string action)
    {
        if (_busy) return;
        var selectedMask = Mask;
        if (action is "Install" or "Update") { CheckGame(); if (!_gameOk || Offline.IsChecked != true) return; }
        if (action == "Uninstall" && MessageBox.Show(this, "Remove the managed S3 DLLs and restore any verified original DLL backups? Game files and other mods will be preserved.", Title, MessageBoxButton.YesNo, MessageBoxImage.Question) != MessageBoxResult.Yes) return;
        SetBusy(true, action + " — checking files and saving recovery snapshot…");
        try
        {
            // Validate/extract again before using scripts, in case the cache changed.
            _package = await Task.Run(Package.Prepare);
            await Backend(action, selectedMask);
            var operationDetails = _details;
            await Refresh();
            _details = operationDetails;
            string note = "";
            try
            {
                if (action is "Install" or "Update")
                {
                    SavePreferences();
                    if (Shortcut.IsChecked == true) Package.CreateShortcut();
                    else Package.RemoveShortcut();
                }
                else if (action == "Uninstall") Package.RemoveShortcut();
            }
            catch (Exception ex) { note = " Shortcut/preferences need attention: " + ex.Message; _details += Environment.NewLine + ex; }
            Success(action + " completed." + note);
        }
        catch (Exception ex)
        {
            Fail(ex);
            var error = _details;
            try { await Refresh(); } catch { }
            _details = error;
        }
        finally { SetBusy(false); }
    }
    private async void OnInstall(object sender, RoutedEventArgs e) => await Execute("Install");
    private async void OnUpdate(object sender, RoutedEventArgs e) => await Execute("Update");
    private async void OnRepair(object sender, RoutedEventArgs e) => await Execute("Repair");
    private async void OnUninstall(object sender, RoutedEventArgs e) => await Execute("Uninstall");
    private async void OnReset(object sender, RoutedEventArgs e) => await Execute("Reset");
    private async void OnApply(object sender, RoutedEventArgs e) => await Execute("Configure");
    private async void OnLaunch(object sender, RoutedEventArgs e) => await LaunchGame();
    private async Task LaunchGame()
    {
        if (_busy) return;
        CheckGame();
        if (!_gameOk || Offline.IsChecked != true) return;
        SetBusy(true, "Verifying installed DLLs and runtime…");
        try
        {
            _package = await Task.Run(Package.Prepare);
            await Backend("Verify", 0);
            SavePreferences();
            var psi = new ProcessStartInfo
            {
                FileName = Path.Combine(_package, "runtime", "victory.exe"),
                WorkingDirectory = _package, UseShellExecute = false
            };
            foreach (var arg in new[] {"play", _preferences.GamePath, "--dlss", "off", "--no-framegen-ready",
                         "--set", "S3_SANDBAR_NATIVE=1", "--set", "S3_NATIVE_CPU_ONLY=0",
                         "--set", "VICTORY_DLSS=0", "--set", "VICTORY_FRAMEGEN=0",
                         "--set", "VICTORY_FSR_FRAMEGEN=0", "--set", "VICTORY_PC_FSR=0",
                         "--set", "VICTORY_KEEP_OLD_SHADERS=1"})
                psi.ArgumentList.Add(arg);
            using var process = Process.Start(psi) ?? throw new IOException("Runtime did not start.");
            Success("Runtime launched. Press Ctrl+Shift+M in game. Compatibility is checked at runtime.");
        }
        catch (Exception ex) { Fail(ex); }
        finally { SetBusy(false); }
    }
    private void OnCopyDetails(object sender, RoutedEventArgs e)
    {
        try { Clipboard.SetText(string.IsNullOrEmpty(_details) ? Status.Text : _details); }
        catch (Exception ex) { Fail(ex); }
    }
}
