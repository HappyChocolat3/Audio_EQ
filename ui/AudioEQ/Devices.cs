// Playback devices: list (registry), default device + change notifications
// (Core Audio COM), profile files, and running aeq.exe elevated.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace AudioEQ;

public sealed class DeviceInfo
{
    public string Guid { get; init; } = "";
    public string Name { get; init; } = "";
    public int State { get; init; }
    public bool Attached { get; init; }
    public bool IsDefault { get; set; }

    public bool Active => State == 1;
    public string Glyph => Name.Contains("Headphone", StringComparison.OrdinalIgnoreCase) ||
                           Name.Contains("Słuchawk", StringComparison.OrdinalIgnoreCase) ||
                           Name.Contains("Headset", StringComparison.OrdinalIgnoreCase)
        ? "\uE7F6" : "\uE7F5";
    public string Status =>
        (IsDefault ? "Domyślne · " : "") +
        (State switch { 1 => "aktywne", 8 => "odłączone", 2 => "wyłączone", _ => "niedostępne" }) +
        (Attached ? "" : " · Audio_EQ nieaktywny");
}

public static class Devices
{
    private const string RenderKey = @"SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\Render";
    private const string FxFmtid = "{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}";
    private static readonly string[] OurClsids =
    {
        "{1CCAD4F9-AE12-4E25-848A-C709FD588C89}",
        "{D8F47E72-3E4B-4479-9792-009CFAC49A56}",
        "{FBA3D6B7-496D-49B8-85A8-66411B28A05C}",
    };

    public static string DataDir =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "Audio_EQ");
    public static string DevicesDir => Path.Combine(DataDir, "devices");
    public static string PresetsDir => Path.Combine(DataDir, "presets");
    public static string AutoEqDir => Path.Combine(PresetsDir, "autoeq");
    public static string ProfilePath(string guid) => Path.Combine(DevicesDir, guid.ToLowerInvariant() + ".txt");
    public static string DefaultProfilePath => Path.Combine(DataDir, "default.txt");

    public static List<DeviceInfo> List()
    {
        var result = new List<DeviceInfo>();
        string? defaultGuid = DefaultDeviceGuid();
        try
        {
            using var hklm = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
            using var render = hklm.OpenSubKey(RenderKey);
            if (render == null) return result;
            foreach (var sub in render.GetSubKeyNames())
            {
                using var ep = render.OpenSubKey(sub);
                if (ep == null) continue;
                int state = ep.GetValue("DeviceState") is int s ? s : 0;
                if (state != 1 && state != 8) continue; // active or unplugged only
                string name = ReadName(ep) ?? sub;
                bool attached = false;
                using (var fx = ep.OpenSubKey("FxProperties"))
                {
                    if (fx != null)
                        foreach (var pid in new[] { 1, 2, 7, 13, 14, 15 })
                        {
                            var v = fx.GetValue($"{FxFmtid},{pid}");
                            IEnumerable<string> vals = v switch
                            {
                                string str => new[] { str },
                                string[] arr => arr,
                                _ => Array.Empty<string>(),
                            };
                            if (vals.Any(x => OurClsids.Contains(x, StringComparer.OrdinalIgnoreCase))) attached = true;
                        }
                }
                result.Add(new DeviceInfo
                {
                    Guid = sub.ToLowerInvariant(),
                    Name = name,
                    State = state,
                    Attached = attached,
                    IsDefault = defaultGuid != null && string.Equals(sub, defaultGuid, StringComparison.OrdinalIgnoreCase),
                });
            }
        }
        catch (Exception ex) when (ex is System.Security.SecurityException or UnauthorizedAccessException or IOException)
        {
        }
        // Test/demo mode (CI screenshots): a fake device so the whole UI is visible.
        if (Environment.GetEnvironmentVariable("AEQ_DEMO_DEVICE") is { Length: > 0 } demo)
            result.Add(new DeviceInfo { Guid = "{00000000-0000-0000-0000-00000000demo}", Name = demo, State = 1, Attached = true, IsDefault = true });
        return result
            .OrderByDescending(d => d.IsDefault)
            .ThenByDescending(d => d.Active)
            .ThenBy(d => d.Name, StringComparer.CurrentCultureIgnoreCase)
            .ToList();
    }

    private static string? ReadName(RegistryKey ep)
    {
        using var props = ep.OpenSubKey("Properties");
        if (props == null) return null;
        var desc = props.GetValue("{a45c254e-df1c-4efd-8020-67d146a850e0},2") as string;
        var iface = props.GetValue("{b3f8fa53-0004-438e-9003-51a46e139bfc},6") as string;
        if (string.IsNullOrEmpty(desc)) return iface;
        return string.IsNullOrEmpty(iface) ? desc : $"{desc} ({iface})";
    }

    // ---------------------------------------------------------------- profiles

    public static AeqProfile LoadProfile(string guid)
    {
        var p = Native.Default();
        foreach (var path in new[] { ProfilePath(guid), DefaultProfilePath })
        {
            try
            {
                if (File.Exists(path) && Native.Parse(File.ReadAllText(path), ref p)) return p;
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
        return p;
    }

    /// Atomic write (temp + rename) so the APO never reads half a file.
    public static void SaveProfile(string guid, AeqProfile p) => WriteAtomic(ProfilePath(guid), Native.Write(p));

    public static void WriteAtomic(string path, string text)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var tmp = path + ".tmp";
        File.WriteAllText(tmp, text, new System.Text.UTF8Encoding(false));
        File.Move(tmp, path, overwrite: true);
    }

    // ------------------------------------------------------------ aeq.exe

    public static string? AeqExe()
    {
        foreach (var c in new[]
                 {
                     Path.Combine(AppContext.BaseDirectory, "aeq.exe"),
                     Path.Combine(AppContext.BaseDirectory, "..", "aeq.exe"),
                     Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "Audio_EQ", "aeq.exe"),
                 })
            if (File.Exists(c)) return Path.GetFullPath(c);
        return null;
    }

    /// Runs aeq.exe with a UAC prompt. Returns the exit code, or null if cancelled / not found.
    public static int? RunElevated(string arguments)
    {
        var exe = AeqExe();
        if (exe == null) return null;
        try
        {
            var psi = new ProcessStartInfo(exe, arguments)
            {
                UseShellExecute = true,
                Verb = "runas",
                WindowStyle = ProcessWindowStyle.Hidden,
            };
            using var proc = Process.Start(psi);
            if (proc == null) return null;
            proc.WaitForExit();
            return proc.ExitCode;
        }
        catch (System.ComponentModel.Win32Exception)
        {
            return null; // user said no to UAC
        }
    }

    // ------------------------------------------------- default device (COM)

    public static string? DefaultDeviceGuid()
    {
        try
        {
            var en = (IMMDeviceEnumerator)new MMDeviceEnumeratorComObject();
            try
            {
                if (en.GetDefaultAudioEndpoint(0 /*eRender*/, 1 /*eMultimedia*/, out var dev) != 0 || dev == null)
                    return null;
                dev.GetId(out var id);
                Marshal.ReleaseComObject(dev);
                // "{0.0.0.00000000}.{guid}"
                int dot = id.LastIndexOf('.');
                return dot >= 0 ? id[(dot + 1)..].ToLowerInvariant() : null;
            }
            finally
            {
                Marshal.ReleaseComObject(en);
            }
        }
        catch (COMException)
        {
            return null;
        }
    }

    private static IMMDeviceEnumerator? _notifyEnumerator;
    private static NotificationClient? _notifyClient;

    /// Calls `changed` (on a COM thread) when devices appear/disappear or the default changes.
    public static void Watch(Action changed)
    {
        try
        {
            _notifyEnumerator = (IMMDeviceEnumerator)new MMDeviceEnumeratorComObject();
            _notifyClient = new NotificationClient(changed);
            _notifyEnumerator.RegisterEndpointNotificationCallback(_notifyClient);
        }
        catch (COMException)
        {
        }
    }

    [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
    private class MMDeviceEnumeratorComObject
    {
    }

    [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IMMDeviceEnumerator
    {
        [PreserveSig] int EnumAudioEndpoints(int dataFlow, int stateMask, out IntPtr devices);
        [PreserveSig] int GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
        [PreserveSig] int GetDevice([MarshalAs(UnmanagedType.LPWStr)] string id, out IMMDevice device);
        [PreserveSig] int RegisterEndpointNotificationCallback(IMMNotificationClient client);
        [PreserveSig] int UnregisterEndpointNotificationCallback(IMMNotificationClient client);
    }

    [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IMMDevice
    {
        [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr activationParams, out IntPtr iface);
        [PreserveSig] int OpenPropertyStore(int access, out IntPtr properties);
        [PreserveSig] int GetId([MarshalAs(UnmanagedType.LPWStr)] out string id);
        [PreserveSig] int GetState(out int state);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PropertyKey
    {
        public Guid fmtid;
        public int pid;
    }

    [ComImport, Guid("7991EEC9-7E89-4D85-8390-6C703CEC60C0"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IMMNotificationClient
    {
        void OnDeviceStateChanged([MarshalAs(UnmanagedType.LPWStr)] string deviceId, int newState);
        void OnDeviceAdded([MarshalAs(UnmanagedType.LPWStr)] string deviceId);
        void OnDeviceRemoved([MarshalAs(UnmanagedType.LPWStr)] string deviceId);
        void OnDefaultDeviceChanged(int flow, int role, [MarshalAs(UnmanagedType.LPWStr)] string? defaultDeviceId);
        void OnPropertyValueChanged([MarshalAs(UnmanagedType.LPWStr)] string deviceId, PropertyKey key);
    }

    [ComVisible(true)]
    private sealed class NotificationClient : IMMNotificationClient
    {
        private readonly Action _changed;
        public NotificationClient(Action changed) => _changed = changed;
        public void OnDeviceStateChanged(string deviceId, int newState) => _changed();
        public void OnDeviceAdded(string deviceId) => _changed();
        public void OnDeviceRemoved(string deviceId) => _changed();
        public void OnDefaultDeviceChanged(int flow, int role, string? defaultDeviceId)
        {
            if (flow == 0 && role == 1) _changed();
        }
        public void OnPropertyValueChanged(string deviceId, PropertyKey key) { }
    }

    // ------------------------------------------------------- start with Windows

    private const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";

    public static bool StartWithWindows
    {
        get
        {
            using var k = Registry.CurrentUser.OpenSubKey(RunKey);
            return k?.GetValue("AudioEQ") != null;
        }
        set
        {
            using var k = Registry.CurrentUser.CreateSubKey(RunKey);
            if (value) k.SetValue("AudioEQ", $"\"{Environment.ProcessPath}\" --tray");
            else k.DeleteValue("AudioEQ", false);
        }
    }
}
