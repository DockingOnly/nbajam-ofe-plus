# Measures what the default playback device is playing (WASAPI loopback) and prints its peak
# level in dBFS per time bucket. Close other audio first: it hears everything the PC plays.
#   tools\audio_meter.ps1 -Launch            # 1.5 s of baseline, start the game, listen 9 s
#   tools\audio_meter.ps1 -Seconds 60        # just listen, e.g. during a match
param([double]$Baseline = 1.5, [double]$Seconds = 9, [int]$BucketMs = 200, [switch]$Launch,
      [string]$Exe = (Join-Path $PSScriptRoot '..\out\build\win-amd64-release\nbajam.exe'))
Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;

[ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMMDeviceEnumerator {
  int EnumAudioEndpoints(int flow, int mask, out IntPtr devices);
  int GetDefaultAudioEndpoint(int flow, int role, out IMMDevice device);
}
[ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IMMDevice {
  int Activate(ref Guid iid, int ctx, IntPtr p, [MarshalAs(UnmanagedType.IUnknown)] out object o);
}
[ComImport, Guid("1CB9AD4C-DBFA-4c32-B178-C2F568A703B2"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IAudioClient {
  int Initialize(int share, int flags, long dur, long period, IntPtr fmt, IntPtr session);
  int GetBufferSize(out uint n);
  int GetStreamLatency(out long l);
  int GetCurrentPadding(out uint n);
  int IsFormatSupported(int share, IntPtr fmt, out IntPtr closest);
  int GetMixFormat(out IntPtr fmt);
  int GetDevicePeriod(out long d, out long m);
  int Start();
  int Stop();
  int Reset();
  int SetEventHandle(IntPtr h);
  int GetService(ref Guid iid, [MarshalAs(UnmanagedType.IUnknown)] out object o);
}
[ComImport, Guid("C8ADBD64-E71E-48a0-A4DE-185C395CD317"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IAudioCaptureClient {
  int GetBuffer(out IntPtr data, out uint frames, out uint flags, out ulong devPos, out ulong qpc);
  int ReleaseBuffer(uint frames);
  int GetNextPacketSize(out uint n);
}
[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class MMDeviceEnumeratorCo {}

public class LoopbackMeter {
  public int BucketMs = 200;
  public string Format = "";
  readonly Dictionary<long, float> peaks = new Dictionary<long, float>();
  readonly Stopwatch sw = new Stopwatch();
  volatile bool run;
  Thread thread;
  public void Start() {
    run = true;
    var ready = new ManualResetEvent(false);
    Exception err = null;
    thread = new Thread(() => { try { Loop(ready); } catch (Exception e) { err = e; ready.Set(); } });
    thread.SetApartmentState(ApartmentState.MTA);
    thread.Start();
    ready.WaitOne();
    if (err != null) throw err;
  }
  public long ElapsedMs { get { return sw.ElapsedMilliseconds; } }
  public void Stop() { run = false; thread.Join(); }
  public string Report() {
    var sb = new System.Text.StringBuilder();
    long last = sw.ElapsedMilliseconds / BucketMs;
    for (long b = 0; b <= last; b++) {
      float p; peaks.TryGetValue(b, out p);
      double db = p > 0 ? 20 * Math.Log10(p) : -120;
      int bar = (int)Math.Max(0, (db + 60) / 2);
      sb.AppendFormat("{0,6} ms {1,7:F1} dB {2}\n", b * BucketMs, db, new string('#', bar));
    }
    return sb.ToString();
  }
  void Loop(ManualResetEvent ready) {
    var en = (IMMDeviceEnumerator)new MMDeviceEnumeratorCo();
    IMMDevice dev; Marshal.ThrowExceptionForHR(en.GetDefaultAudioEndpoint(0, 1, out dev));
    Guid iidClient = typeof(IAudioClient).GUID; object o;
    Marshal.ThrowExceptionForHR(dev.Activate(ref iidClient, 1, IntPtr.Zero, out o));
    var client = (IAudioClient)o;
    IntPtr fmt; Marshal.ThrowExceptionForHR(client.GetMixFormat(out fmt));
    int channels = Marshal.ReadInt16(fmt, 2);
    int rate = Marshal.ReadInt32(fmt, 4);
    int bits = Marshal.ReadInt16(fmt, 14);
    Format = channels + " ch " + rate + " Hz " + bits + "-bit";
    Marshal.ThrowExceptionForHR(client.Initialize(0, 0x00020000, 2000000, 0, fmt, IntPtr.Zero));
    Guid iidCap = typeof(IAudioCaptureClient).GUID;
    Marshal.ThrowExceptionForHR(client.GetService(ref iidCap, out o));
    var cap = (IAudioCaptureClient)o;
    Marshal.ThrowExceptionForHR(client.Start());
    sw.Start();
    ready.Set();
    var buf = new float[0];
    while (run) {
      Thread.Sleep(5);
      uint n;
      while (cap.GetNextPacketSize(out n) == 0 && n > 0) {
        IntPtr data; uint frames, flags; ulong a, b;
        Marshal.ThrowExceptionForHR(cap.GetBuffer(out data, out frames, out flags, out a, out b));
        float peak = 0;
        if ((flags & 2) == 0 && bits == 32) {
          int count = (int)frames * channels;
          if (buf.Length < count) buf = new float[count];
          Marshal.Copy(data, buf, 0, count);
          for (int i = 0; i < count; i++) { float v = Math.Abs(buf[i]); if (v > peak) peak = v; }
        }
        cap.ReleaseBuffer(frames);
        long bucket = sw.ElapsedMilliseconds / BucketMs;
        float cur; peaks.TryGetValue(bucket, out cur);
        if (peak > cur) peaks[bucket] = peak;
      }
    }
    client.Stop();
  }
}
'@

$m = New-Object LoopbackMeter
$m.BucketMs = $BucketMs
$m.Start()
"format: $($m.Format)"
Start-Sleep -Milliseconds ([int]($Baseline * 1000))
if ($Launch) {
  $exePath = (Resolve-Path $Exe).Path
  "launch at $($m.ElapsedMs) ms"
  Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath) | Out-Null
}
Start-Sleep -Milliseconds ([int]($Seconds * 1000))
$m.Stop()
$m.Report()
