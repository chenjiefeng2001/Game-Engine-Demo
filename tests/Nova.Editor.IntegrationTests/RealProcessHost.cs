using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace Nova.Editor.IntegrationTests;

/// <summary>
/// M1 real-process isolation primitives.
///
/// Every editor process started by a real-process gate is assigned to a Windows
/// Job Object with <c>JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE</c>, so the whole tree
/// (the editor plus any child it spawns) dies with the test host even when the
/// host is killed hard. Before a launch, orphaned editors that still reference
/// the same isolated project root are terminated so a leaked process from a
/// previous run can never own the foreground, the layout file or the bridge.
/// </summary>
internal static class RealProcessHost
{
    private const uint JobObjectLimitKillOnJobClose = 0x2000;
    private const int JobObjectExtendedLimitInformationClass = 9;

    private const uint ProcessQueryLimitedInformation = 0x1000;
    private const uint ProcessVmRead = 0x0010;

    private const int ProcessCommandLineInformation = 60;

    private const uint WmClose = 0x0010;

    /// <summary>
    /// Starts the editor with the given isolated arguments inside a new job
    /// object. The returned lease owns the job handle: dispose it (or let the
    /// test host exit) and every process in the tree is destroyed.
    /// </summary>
    internal static ProcessLaunch Launch(
        string appPath,
        IEnumerable<string> arguments,
        string? projectRoot = null,
        IReadOnlyDictionary<string, string>? environment = null)
    {
        if (!OperatingSystem.IsWindows())
            throw new PlatformNotSupportedException("real-process gates require Windows");

        if (projectRoot is not null)
            KillOrphansForProject(projectRoot, appPath);

        var startInfo = new ProcessStartInfo(appPath)
        {
            UseShellExecute = false,
            WorkingDirectory = Path.GetDirectoryName(appPath)!,
        };
        foreach (var argument in arguments)
            startInfo.ArgumentList.Add(argument);
        if (environment is not null)
        {
            foreach (var pair in environment)
                startInfo.Environment[pair.Key] = pair.Value;
        }

        var job = JobObject.Create();
        Process? process = null;
        try
        {
            process = Process.Start(startInfo)
                      ?? throw new InvalidOperationException(
                          $"Could not start the editor process: {appPath}");
            job.Assign(process);

            // The editor is the only visible child today, but a nested shell or
            // crash-reporter must never outlive the gate either.
            return new ProcessLaunch(process, job);
        }
        catch
        {
            if (process is not null)
            {
                try { process.Kill(entireProcessTree: true); } catch { }
                try { process.Dispose(); } catch { }
            }
            job.Dispose();
            throw;
        }
    }

    /// <summary>
    /// Terminates editors whose command line still names <paramref name="projectRoot"/>.
    /// Command lines are read through <c>ProcessCommandLineInformation</c> so a
    /// developer's unrelated instance is never touched.
    /// </summary>
    internal static void KillOrphansForProject(string projectRoot, string appPath)
    {
        if (!OperatingSystem.IsWindows())
            return;

        var normalizedRoot = Path.GetFullPath(projectRoot)
            .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        var normalizedApp = Path.GetFullPath(appPath);
        var selfId = Environment.ProcessId;

        foreach (var candidate in Process.GetProcesses())
        {
            try
            {
                if (candidate.Id == selfId)
                    continue;

                var fileName = SafeMainModuleFileName(candidate);
                if (fileName is null ||
                    !string.Equals(
                        Path.GetFullPath(fileName),
                        normalizedApp,
                        StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }

                var commandLine = TryReadCommandLine(candidate.Id);
                if (commandLine is null ||
                    !commandLine.Contains(normalizedRoot, StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }

                candidate.Kill(entireProcessTree: true);
                candidate.WaitForExit(5000);
            }
            catch (Exception ex) when (ex is InvalidOperationException
                or System.ComponentModel.Win32Exception
                or NotSupportedException)
            {
                // A process that exited between enumeration and inspection is
                // not an orphan; nothing to do.
            }
            finally
            {
                candidate.Dispose();
            }
        }
    }

    /// <summary>
    /// Per-test environment so two gates can never share user state: the
    /// roaming/local app-data roots, temp dir and crash folder all live under
    /// the test's own directory. Anything the editor writes outside its
    /// <c>--project-root</c> therefore dies with the test.
    /// </summary>
    internal static IReadOnlyDictionary<string, string> CreateIsolatedEnvironment(
        string root)
    {
        var user = Path.Combine(root, ".user");
        var local = Path.Combine(user, "local");
        var roaming = Path.Combine(user, "roaming");
        var temp = Path.Combine(user, "temp");
        Directory.CreateDirectory(local);
        Directory.CreateDirectory(roaming);
        Directory.CreateDirectory(temp);

        return new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["LOCALAPPDATA"] = local,
            ["APPDATA"] = roaming,
            ["TEMP"] = temp,
            ["TMP"] = temp,
        };
    }

    /// <summary>Posts WM_CLOSE and waits for a clean exit; returns the exit code.</summary>
    internal static async Task<int> CloseGracefullyAsync(
        Process process,
        IntPtr mainWindow,
        TimeSpan exitTimeout)
    {
        if (!PostMessage(mainWindow, WmClose, IntPtr.Zero, IntPtr.Zero))
            throw new AssertFailedException(
                "WM_CLOSE could not be posted to the main editor window.");

        using var cancellation = new CancellationTokenSource(exitTimeout);
        try
        {
            await process.WaitForExitAsync(cancellation.Token);
        }
        catch (OperationCanceledException)
        {
            throw new AssertFailedException(
                $"The editor process did not exit within {exitTimeout.TotalSeconds:0}s.");
        }

        return process.ExitCode;
    }

    private static string? SafeMainModuleFileName(Process process)
    {
        try
        {
            return process.MainModule?.FileName;
        }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception
            or InvalidOperationException
            or NotSupportedException)
        {
            return null;
        }
    }

    /// <summary>
    /// Reads another process's command line without WMI or a shell:
    /// <c>NtQueryInformationProcess(ProcessCommandLineInformation)</c> returns a
    /// UNICODE_STRING whose Buffer lives in the target address space, so the
    /// text itself is copied out with <c>ReadProcessMemory</c>.
    /// </summary>
    private static string? TryReadCommandLine(int processId)
    {
        var handle = OpenProcess(
            ProcessQueryLimitedInformation | ProcessVmRead, false, processId);
        if (handle == IntPtr.Zero)
            return null;

        try
        {
            var buffer = new byte[4096];
            var status = NtQueryInformationProcess(
                handle, ProcessCommandLineInformation, buffer, buffer.Length, out _);
            if (status != 0)
                return null;

            // UNICODE_STRING { USHORT Length; USHORT MaximumLength; PWSTR Buffer; }
            var length = BitConverter.ToUInt16(buffer, 0);
            var remote = BitConverter.ToInt64(buffer, 8);
            if (length == 0 || remote == 0 || length > 2048)
                return null;

            var text = new byte[length];
            if (!ReadProcessMemory(handle, remote, text, length, out var read) ||
                read != length)
                return null;

            return Encoding.Unicode.GetString(text);
        }
        catch (Exception ex) when (ex is System.ComponentModel.Win32Exception
            or InvalidOperationException)
        {
            return null;
        }
        finally
        {
            CloseHandle(handle);
        }
    }

    private static void CloseHandle(IntPtr handle) => CloseHandleCore(handle);

    internal sealed class ProcessLaunch : IDisposable
    {
        private readonly JobObject _job;
        private bool _disposed;

        internal ProcessLaunch(Process process, JobObject job)
        {
            Process = process;
            _job = job;
        }

        internal Process Process { get; }

        public void Dispose()
        {
            if (_disposed)
                return;
            _disposed = true;

            try
            {
                if (!Process.HasExited)
                    Process.Kill(entireProcessTree: true);
            }
            catch (Exception ex) when (ex is InvalidOperationException
                or System.ComponentModel.Win32Exception)
            {
                // Already gone.
            }

            // Closing the job handle is the last safety net: it kills anything
            // that survived the tree kill above.
            _job.Dispose();
            Process.Dispose();
        }
    }

    internal sealed class JobObject : IDisposable
    {
        private IntPtr _handle;
        private bool _disposed;

        private JobObject(IntPtr handle) => _handle = handle;

        internal static JobObject Create()
        {
            var handle = CreateJobObject(IntPtr.Zero, null);
            if (handle == IntPtr.Zero)
                throw new AssertFailedException(
                    $"A Windows job object could not be created " +
                    $"(error {Marshal.GetLastWin32Error()}).");
            return new JobObject(handle);
        }

        /// <summary>Assigns the process (and its future children) to the job.</summary>
        internal void Assign(Process process)
        {
            var info = new JobObjectExtendedLimitInformation
            {
                BasicLimitInformation = new JobObjectBasicLimitInformation
                {
                    LimitFlags = JobObjectLimitKillOnJobClose,
                },
            };
            if (!SetInformationJobObject(
                    _handle,
                    JobObjectExtendedLimitInformationClass,
                    ref info,
                    Marshal.SizeOf<JobObjectExtendedLimitInformation>()))
            {
                throw new AssertFailedException(
                    "JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE could not be set "
                    + $"(error {Marshal.GetLastWin32Error()}).");
            }

            if (!AssignProcessToJobObject(_handle, process.Handle))
            {
                throw new AssertFailedException(
                    "The editor process could not be assigned to the job object "
                    + $"(error {Marshal.GetLastWin32Error()}).");
            }
        }

        public void Dispose()
        {
            if (_disposed)
                return;
            _disposed = true;
            if (_handle != IntPtr.Zero)
            {
                // Closing the handle triggers the kill-on-close limit.
                CloseHandleCore(_handle);
                _handle = IntPtr.Zero;
            }
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct JobObjectBasicLimitInformation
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
    private struct IoCounters
    {
        public ulong ReadOperationCount;
        public ulong WriteOperationCount;
        public ulong OtherOperationCount;
        public ulong ReadTransferCount;
        public ulong WriteTransferCount;
        public ulong OtherTransferCount;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct JobObjectExtendedLimitInformation
    {
        public JobObjectBasicLimitInformation BasicLimitInformation;
        public IoCounters IoInfo;
        public UIntPtr ProcessMemoryLimit;
        public UIntPtr JobMemoryLimit;
        public UIntPtr PeakProcessMemoryUsed;
        public UIntPtr PeakJobMemoryUsed;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateJobObject(IntPtr jobAttributes, string? name);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetInformationJobObject(
        IntPtr job,
        int informationClass,
        ref JobObjectExtendedLimitInformation information,
        int length);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);

    [DllImport("kernel32.dll", EntryPoint = "CloseHandle", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandleCore(IntPtr handle);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint access, bool inherit, int processId);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool ReadProcessMemory(
        IntPtr process,
        long baseAddress,
        byte[] buffer,
        int size,
        out int bytesRead);

    [DllImport("ntdll.dll")]
    private static extern int NtQueryInformationProcess(
        IntPtr process,
        int informationClass,
        byte[] buffer,
        int length,
        out int returnLength);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool PostMessage(
        IntPtr handle,
        uint message,
        IntPtr wParam,
        IntPtr lParam);
}
