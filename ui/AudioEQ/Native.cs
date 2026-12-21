// P/Invoke bindings to aeq_capi.dll (core/include/aeq/capi.h).
// The struct layout must match AeqProfile exactly; checked at startup.
using System;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Text;

namespace AudioEQ;

[StructLayout(LayoutKind.Sequential)]
public struct AeqFilter
{
    public int Type;     // 0 PK, 1 LS, 2 HS, 3 LP, 4 HP, 5 notch, 6 BP, 7 AP
    public int Enabled;
    public double Freq;
    public double GainDb;
    public double Q;
}

[StructLayout(LayoutKind.Sequential)]
public unsafe struct AeqProfile
{
    public const int NameLen = 128;
    public const int MaxFilters = 32;

    public fixed byte NameBytes[NameLen];
    public int Bypass;
    public int NumFilters;
    public double PreampDb;
    public fixed double GraphicDb[10];
    public double BassBoostDb;
    public double BassBoostFreq;
    public double SmartBassDb;
    public double SmartBassFreq;
    public double BassHarmonics;
    public double ClarityDb;
    public double StereoWidth;
    public double Crossfeed;
    public int Environment;
    public int LoudnessEq;
    public double ReverbRoomSize;
    public double ReverbDamping;
    public double ReverbWet;
    public double ReverbWidth;
    public double LoudnessTargetDb;
    public double LoudnessMaxGainDb;
    public int Limiter;
    public int Reserved0;
    public double LimiterCeilingDb;
    public double OutputDb;
    public fixed byte FilterBytes[MaxFilters * 32];

    public string Name
    {
        get
        {
            fixed (byte* p = NameBytes)
            {
                int n = 0;
                while (n < NameLen && p[n] != 0) n++;
                return Encoding.UTF8.GetString(p, n);
            }
        }
        set
        {
            var bytes = Encoding.UTF8.GetBytes(value ?? "");
            int n = Math.Min(bytes.Length, NameLen - 1);
            // Don't cut a multi-byte UTF-8 sequence in half.
            while (n > 0 && n < bytes.Length && (bytes[n] & 0xC0) == 0x80) n--;
            fixed (byte* p = NameBytes)
            {
                for (int i = 0; i < NameLen; i++) p[i] = i < n ? bytes[i] : (byte)0;
            }
        }
    }

    public double GetGraphic(int i)
    {
        fixed (double* p = GraphicDb) return p[i];
    }

    public void SetGraphic(int i, double v)
    {
        fixed (double* p = GraphicDb) p[i] = v;
    }

    public AeqFilter GetFilter(int i)
    {
        fixed (byte* p = FilterBytes) return ((AeqFilter*)p)[i];
    }

    public void SetFilter(int i, AeqFilter f)
    {
        fixed (byte* p = FilterBytes) ((AeqFilter*)p)[i] = f;
    }
}

public static class Native
{
    private const string Dll = "aeq_capi.dll";

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int aeq_api_version();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int aeq_profile_size();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern void aeq_profile_default(ref AeqProfile p);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int aeq_profile_parse(byte[] utf8z, ref AeqProfile p);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int aeq_profile_write(ref AeqProfile p, byte[]? buf, int cap);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern void aeq_profile_response(ref AeqProfile p, double fs, double[] freqs, double[] outDb, int n);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern double aeq_suggested_preamp(ref AeqProfile p);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int aeq_preset_count();

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern int aeq_preset_get(int index, out AeqProfile p);

    [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
    private static extern void aeq_profile_set_environment(ref AeqProfile p, int env);

    public const int ApiVersion = 1;

    /// Throws if the DLL is missing or doesn't match this build.
    public static void Verify()
    {
        if (aeq_api_version() != ApiVersion)
            throw new InvalidOperationException("aeq_capi.dll version mismatch");
        int native = aeq_profile_size();
        int managed = Unsafe.SizeOf<AeqProfile>();
        if (native != managed)
            throw new InvalidOperationException($"AeqProfile layout mismatch (native {native}, managed {managed})");
    }

    public static AeqProfile Default()
    {
        var p = new AeqProfile();
        aeq_profile_default(ref p);
        return p;
    }

    private static byte[] Z(string s)
    {
        var b = Encoding.UTF8.GetBytes(s);
        Array.Resize(ref b, b.Length + 1);
        return b;
    }

    /// Parse `text` on top of `p`. Returns false if the text had nothing usable.
    public static bool Parse(string text, ref AeqProfile p) => aeq_profile_parse(Z(text), ref p) != 0;

    public static string Write(AeqProfile p)
    {
        int n = aeq_profile_write(ref p, null, 0);
        var buf = new byte[n + 1];
        aeq_profile_write(ref p, buf, buf.Length);
        return Encoding.UTF8.GetString(buf, 0, n);
    }

    public static double[] Response(AeqProfile p, double[] freqs, double fs = 48000)
    {
        var o = new double[freqs.Length];
        aeq_profile_response(ref p, fs, freqs, o, freqs.Length);
        return o;
    }

    public static double SuggestedPreamp(AeqProfile p) => aeq_suggested_preamp(ref p);

    public static AeqProfile[] Presets()
    {
        int n = aeq_preset_count();
        var list = new AeqProfile[n];
        for (int i = 0; i < n; i++) aeq_preset_get(i, out list[i]);
        return list;
    }

    public static void SetEnvironment(ref AeqProfile p, int env) => aeq_profile_set_environment(ref p, env);
}
