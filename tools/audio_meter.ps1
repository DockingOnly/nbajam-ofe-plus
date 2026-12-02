# Measures what the default playback device is playing (WASAPI loopback) and prints its peak
# level in dBFS per time bucket. Without -Game it hears everything the PC plays (music, chat), so
# use -Game to hear only the running nbajam.exe (process loopback, Windows 10 2004 or newer).
#   tools\audio_meter.ps1 -Launch            # 1.5 s of baseline, start the game, listen 9 s
#   tools\audio_meter.ps1 -Game -Seconds 60  # just the game, e.g. during a match
#   tools\audio_meter.ps1 -Game -Seconds 60 -Wav x.wav   # also save it (32-bit float, 23 MB a minute)
# Each line: bucket start, peak dBFS, then "clip N" when N samples sat at full scale (|x| >= 0.999),
# which is what the output stage's clamp leaves when a mix goes over. With -Game, the WAV skips
# stretches where the game plays nothing at all, so it can be shorter than the run.
param([double]$Baseline = 1.5, [double]$Seconds = 9, [int]$BucketMs = 200, [switch]$Launch,
      [switch]$Game, [string]$Wav = '',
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
[ComImport, Guid("72A22D78-CDE4-431D-B8CC-843A71199B6D"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IActivateAudioInterfaceAsyncOperation {
  int GetActivateResult(out int hr, [MarshalAs(UnmanagedType.IUnknown)] out object o);
}
[ComImport, Guid("41D949AB-9862-444A-80F6-C261334DA5EB"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IActivateAudioInterfaceCompletionHandler {
  void ActivateCompleted(IActivateAudioInterfaceAsyncOperation op);
}
class ActivateDone : IActivateAudioInterfaceCompletionHandler {
  public readonly ManualResetEvent Done = new ManualResetEvent(false);
  public object Client;
  public int Hr;
  public void ActivateCompleted(IActivateAudioInterfaceAsyncOperation op) {
    int hr; object o;
    Hr = op.GetActivateResult(out hr, out o);
    if (Hr == 0) Hr = hr;
    Client = o;
    Done.Set();
  }
}
static class ProcessLoopback {
  [DllImport("Mmdevapi.dll", ExactSpelling = true, PreserveSig = true)]
  static extern int ActivateAudioInterfaceAsync([MarshalAs(UnmanagedType.LPWStr)] string path,
      ref Guid iid, IntPtr activationParams, IActivateAudioInterfaceCompletionHandler handler,
      out IActivateAudioInterfaceAsyncOperation op);
  // Audio of process pid and its children only (AUDIOCLIENT_PROCESS_LOOPBACK_MODE_INCLUDE...).
  public static IAudioClient Activate(int pid) {
    IntPtr p = Marshal.AllocHGlobal(12);   // AUDIOCLIENT_ACTIVATION_PARAMS
    IntPtr pv = Marshal.AllocHGlobal(24);  // PROPVARIANT, VT_BLOB
    try {
      Marshal.WriteInt32(p, 0, 1);  // AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK
      Marshal.WriteInt32(p, 4, pid);
      Marshal.WriteInt32(p, 8, 0);  // include the process tree
      for (int i = 0; i < 24; i += 4) Marshal.WriteInt32(pv, i, 0);
      Marshal.WriteInt16(pv, 0, 65);  // VT_BLOB
      Marshal.WriteInt32(pv, 8, 12);
      Marshal.WriteIntPtr(pv, 16, p);
      var done = new ActivateDone();
      Guid iid = typeof(IAudioClient).GUID;
      IActivateAudioInterfaceAsyncOperation op;
      Marshal.ThrowExceptionForHR(ActivateAudioInterfaceAsync("VAD\\Process_Loopback", ref iid, pv,
                                                              done, out op));
      if (!done.Done.WaitOne(5000)) throw new TimeoutException("process loopback activation");
      Marshal.ThrowExceptionForHR(done.Hr);
      return (IAudioClient)done.Client;
    } finally {
      Marshal.FreeHGlobal(pv);
      Marshal.FreeHGlobal(p);
    }
  }
}

public class LoopbackMeter {
  public int BucketMs = 200;
  public string Format = "";
  public System.IO.Stream Wav;  // samples go here when set; WriteWavHeader frames them
  public int Channels, Rate;
  public int ProcessId;  // nonzero: hear only this process
  long wavBytes;
  readonly Dictionary<long, float> peaks = new Dictionary<long, float>();
  readonly Dictionary<long, int> clips = new Dictionary<long, int>();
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
      int c; clips.TryGetValue(b, out c);
      double db = p > 0 ? 20 * Math.Log10(p) : -120;
      int bar = (int)Math.Max(0, (db + 60) / 2);
      sb.AppendFormat("{0,6} ms {1,7:F1} dB {2,-30}{3}\n", b * BucketMs, db, new string('#', bar),
                      c > 0 ? " clip " + c : "");
    }
    return sb.ToString();
  }
  public void WriteWavHeader() {
    var w = new System.IO.BinaryWriter(Wav);
    Wav.Position = 0;
    w.Write(0x46464952); w.Write((int)(36 + wavBytes)); w.Write(0x45564157);  // RIFF size WAVE
    w.Write(0x20746D66); w.Write(16); w.Write((short)3); w.Write((short)Channels);  // fmt, float
    w.Write(Rate); w.Write(Rate * Channels * 4); w.Write((short)(Channels * 4)); w.Write((short)32);
    w.Write(0x61746164); w.Write((int)wavBytes);  // data
    w.Flush();
  }
  void Loop(ManualResetEvent ready) {
    IAudioClient client;
    IntPtr fmt;
    object o;
    // Loopback; with a process, event-driven, as process loopback requires.
    int streamFlags = 0x00020000;
    if (ProcessId != 0) {
      client = ProcessLoopback.Activate(ProcessId);
      // Process loopback has no mix format of its own; ask for float stereo at 48 kHz.
      fmt = Marshal.AllocHGlobal(18);
      Marshal.WriteInt16(fmt, 0, 3);  // WAVE_FORMAT_IEEE_FLOAT
      Marshal.WriteInt16(fmt, 2, 2);
      Marshal.WriteInt32(fmt, 4, 48000);
      Marshal.WriteInt32(fmt, 8, 48000 * 8);
      Marshal.WriteInt16(fmt, 12, 8);
      Marshal.WriteInt16(fmt, 14, 32);
      Marshal.WriteInt16(fmt, 16, 0);
      streamFlags |= 0x00040000;  // AUDCLNT_STREAMFLAGS_EVENTCALLBACK
    } else {
      var en = (IMMDeviceEnumerator)new MMDeviceEnumeratorCo();
      IMMDevice dev; Marshal.ThrowExceptionForHR(en.GetDefaultAudioEndpoint(0, 1, out dev));
      Guid iidClient = typeof(IAudioClient).GUID;
      Marshal.ThrowExceptionForHR(dev.Activate(ref iidClient, 1, IntPtr.Zero, out o));
      client = (IAudioClient)o;
      Marshal.ThrowExceptionForHR(client.GetMixFormat(out fmt));
    }
    int channels = Marshal.ReadInt16(fmt, 2);
    int rate = Marshal.ReadInt32(fmt, 4);
    int bits = Marshal.ReadInt16(fmt, 14);
    Channels = channels; Rate = rate;
    if (Wav != null) Wav.Position = 44;
    Format = channels + " ch " + rate + " Hz " + bits + "-bit" +
             (ProcessId != 0 ? ", process " + ProcessId + " only" : ", everything the PC plays");
    Marshal.ThrowExceptionForHR(client.Initialize(0, streamFlags, 2000000, 0, fmt, IntPtr.Zero));
    var wake = new AutoResetEvent(false);
    if (ProcessId != 0) {
      Marshal.ThrowExceptionForHR(client.SetEventHandle(wake.SafeWaitHandle.DangerousGetHandle()));
    }
    Guid iidCap = typeof(IAudioCaptureClient).GUID;
    Marshal.ThrowExceptionForHR(client.GetService(ref iidCap, out o));
    var cap = (IAudioCaptureClient)o;
    Marshal.ThrowExceptionForHR(client.Start());
    sw.Start();
    ready.Set();
    var buf = new float[0];
    var bytes = new byte[0];
    while (run) {
      if (ProcessId != 0) wake.WaitOne(50); else Thread.Sleep(5);
      uint n;
      while (cap.GetNextPacketSize(out n) == 0 && n > 0) {
        IntPtr data; uint frames, flags; ulong a, b;
        Marshal.ThrowExceptionForHR(cap.GetBuffer(out data, out frames, out flags, out a, out b));
        float peak = 0;
        int clipped = 0;
        int count = (int)frames * channels;
        if (bits == 32) {
          if (buf.Length < count) buf = new float[count];
          if ((flags & 2) == 0) {
            Marshal.Copy(data, buf, 0, count);
            for (int i = 0; i < count; i++) {
              float v = Math.Abs(buf[i]);
              if (v > peak) peak = v;
              if (v >= 0.999f) clipped++;
            }
          } else {
            Array.Clear(buf, 0, count);  // silent packet
          }
          if (Wav != null) {
            if (bytes.Length < count * 4) bytes = new byte[count * 4];
            Buffer.BlockCopy(buf, 0, bytes, 0, count * 4);
            Wav.Write(bytes, 0, count * 4);
            wavBytes += count * 4;
          }
        }
        cap.ReleaseBuffer(frames);
        long bucket = sw.ElapsedMilliseconds / BucketMs;
        float cur; peaks.TryGetValue(bucket, out cur);
        if (peak > cur) peaks[bucket] = peak;
        if (clipped > 0) { int c; clips.TryGetValue(bucket, out c); clips[bucket] = c + clipped; }
      }
    }
    client.Stop();
  }
}
'@

$m = New-Object LoopbackMeter
$m.BucketMs = $BucketMs
if ($Wav) {
  $wavPath = [System.IO.Path]::GetFullPath($Wav, (Get-Location).Path)
  $m.Wav = [System.IO.File]::Create($wavPath)
}
$exePath = (Resolve-Path $Exe).Path
if ($Game) {
  # The process has to exist before its audio can be captured, so -Launch starts it first.
  if ($Launch) {
    $proc = Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath) -PassThru
    "launched"
  } else {
    $proc = Get-Process nbajam -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $proc) { throw "nbajam.exe isn't running (add -Launch to start it)" }
  }
  $m.ProcessId = $proc.Id
}
$m.Start()
"format: $($m.Format)"
if (-not $Game) {
  Start-Sleep -Milliseconds ([int]($Baseline * 1000))
  if ($Launch) {
    "launch at $($m.ElapsedMs) ms"
    Start-Process -FilePath $exePath -WorkingDirectory (Split-Path $exePath) | Out-Null
  }
}
Start-Sleep -Milliseconds ([int]($Seconds * 1000))
$m.Stop()
if ($m.Wav) {
  $m.WriteWavHeader()
  $m.Wav.Dispose()
  "saved $wavPath"
}
$m.Report()
