using System.Diagnostics;
using System.Runtime.InteropServices;

namespace NbaJamLauncher;

/// <summary>Ends the game when the launcher that started it with --play ends. RecompLauncher's
/// Close Game ends the program it started, which is this launcher, not the game; Windows ends
/// every process in a job once the job's last handle is closed, as it is when this process ends,
/// however it ends.</summary>
sealed class GameJob : IDisposable
{
    readonly IntPtr _job;

    GameJob(IntPtr job) => _job = job;

    /// <summary>Null when Windows won't make the job: the game then runs as it did before.</summary>
    public static GameJob? Tie(Process game)
    {
        IntPtr job = CreateJobObjectW(IntPtr.Zero, null);
        if (job == IntPtr.Zero) return null;
        var info = new JOBOBJECT_EXTENDED_LIMIT_INFORMATION();
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        uint size = (uint)Marshal.SizeOf<JOBOBJECT_EXTENDED_LIMIT_INFORMATION>();
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, ref info, size)
            || !AssignProcessToJobObject(job, game.Handle))
        {
            CloseHandle(job);
            return null;
        }
        return new GameJob(job);
    }

    public void Dispose() => CloseHandle(_job);

    /// <summary>Another nbajam.exe in the job, started by the one that just ended: switching
    /// editions in the game restarts it (src/nbajam_mods.h), and that copy is in this job too.
    /// Null when there is none.</summary>
    public Process? NextGame()
    {
        // Room for a few ids; the job holds the game and whatever it started.
        int[] buffer = new int[2 + 64 * (IntPtr.Size / sizeof(int))];
        var handle = GCHandle.Alloc(buffer, GCHandleType.Pinned);
        try
        {
            if (!QueryInformationJobObject(_job, JobObjectBasicProcessIdList, handle.AddrOfPinnedObject(), (uint)(buffer.Length * sizeof(int)), IntPtr.Zero))
                return null;
            // JOBOBJECT_BASIC_PROCESS_ID_LIST: two DWORD counts, then ULONG_PTR ids.
            int count = buffer[1];
            IntPtr ids = handle.AddrOfPinnedObject() + 2 * sizeof(int);
            for (int i = 0; i < count; i++)
            {
                int pid = (int)Marshal.ReadIntPtr(ids, i * IntPtr.Size);
                try
                {
                    var process = Process.GetProcessById(pid);
                    if (string.Equals(process.ProcessName, "nbajam", StringComparison.OrdinalIgnoreCase)) return process;
                    process.Dispose();
                }
                catch (ArgumentException) { }  // already ended
            }
            return null;
        }
        finally { handle.Free(); }
    }

    const int JobObjectBasicProcessIdList = 3;
    const int JobObjectExtendedLimitInformation = 9;
    const uint JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x2000;

    [StructLayout(LayoutKind.Sequential)]
    struct JOBOBJECT_BASIC_LIMIT_INFORMATION
    {
        public long PerProcessUserTimeLimit;
        public long PerJobUserTimeLimit;
        public uint LimitFlags;
        public UIntPtr MinimumWorkingSetSize;
        public UIntPtr MaximumWorkingSetSize;
        public uint ActiveProcessLimit;
        public UIntPtr Affinity;
        public uint PriorityClass;
        public uint SchedulingClass;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct IO_COUNTERS
    {
        public ulong ReadOperationCount, WriteOperationCount, OtherOperationCount;
        public ulong ReadTransferCount, WriteTransferCount, OtherTransferCount;
    }

    [StructLayout(LayoutKind.Sequential)]
    struct JOBOBJECT_EXTENDED_LIMIT_INFORMATION
    {
        public JOBOBJECT_BASIC_LIMIT_INFORMATION BasicLimitInformation;
        public IO_COUNTERS IoInfo;
        public UIntPtr ProcessMemoryLimit;
        public UIntPtr JobMemoryLimit;
        public UIntPtr PeakProcessMemoryUsed;
        public UIntPtr PeakJobMemoryUsed;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr CreateJobObjectW(IntPtr attributes, string? name);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool SetInformationJobObject(IntPtr job, int infoClass, ref JOBOBJECT_EXTENDED_LIMIT_INFORMATION info, uint size);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool QueryInformationJobObject(IntPtr job, int infoClass, IntPtr info, uint size, IntPtr returnLength);

    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool CloseHandle(IntPtr handle);
}
