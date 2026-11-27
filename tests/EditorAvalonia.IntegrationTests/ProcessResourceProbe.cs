using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-D 的**真实资源探针**：GPU 显存与进程资源，全部由操作系统计数器读出。
///
/// 为什么不用估算：长跑稳定性要断言的正是"没有无界增长"。用"看起来还行"、
/// "大概没涨"这类判断，既不能定位到具体是 GPU 还是 CPU 泄漏，也无法在下一次
/// 回归里复用。这里的每个数字都能被单独复查：
///   - GPU 显存：Windows 性能计数器 <c>\GPU Process Memory(pid_…)\Local Usage</c>
///     （与任务管理器的"专用 GPU 内存"同源）；
///   - 进程：<c>System.Diagnostics.Process</c> 的 working set / private bytes /
///     handle count / thread count。
///
/// 边界：本文件只**读**计数器。它不注入、不改进程状态、不作为产品依赖，
/// 也不参与任何 PASS 判定的自动化决策（阈值写在 gate 里）。
/// </summary>
internal static class ProcessResourceProbe
{
    /// <summary>
    /// 一个时刻的资源快照。GPU 值缺失（PDH 不可用 / 找不到该进程实例）时为
    /// <c>null</c>，gate 会显式处理而不是当成 0。
    /// </summary>
    internal readonly record struct Snapshot(
        long? GpuLocalUsageBytes,
        long WorkingSetBytes,
        long PrivateBytes,
        int HandleCount,
        int ThreadCount,
        int GpuInstanceCount)
    {
        public bool HasGpu => GpuLocalUsageBytes.HasValue;

        public override string ToString()
            => "gpuLocal=" + (HasGpu ? GpuLocalUsageBytes!.Value.ToString() : "n/a")
             + $"({GpuInstanceCount} inst) ws={WorkingSetBytes} priv={PrivateBytes} "
             + $"handles={HandleCount} threads={ThreadCount}";
    }

    /// <summary>
    /// 采样一次。PDH 计数器需要**两次**采集才有值（第一次建立基线），
    /// 因此这里内部做 "collect → 等 <paramref name="settleMs"/> → collect"。
    /// </summary>
    internal static Snapshot Capture(Process process, int settleMs = 150)
    {
        bool hasGpu = TryReadGpuLocalUsage(process.Id, settleMs,
            out long gpu, out int instances);

        process.Refresh();
        return new Snapshot(
            GpuLocalUsageBytes: hasGpu ? gpu : (long?)null,
            WorkingSetBytes: Safe(process, p => p.WorkingSet64),
            PrivateBytes: Safe(process, p => p.PrivateMemorySize64),
            HandleCount: SafeInt(process, p => p.HandleCount),
            // Threads 在 Refresh 之后是快照；计数失败时给 0 会让"线程泄漏"隐形，
            // 所以用 -1 表示未知，gate 会把它排除在比较之外。
            ThreadCount: SafeThreads(process),
            GpuInstanceCount: instances);
    }

    private static long Safe(Process process, Func<Process, long> read)
    {
        try { return read(process); }
        catch { return -1; }
    }

    private static int SafeInt(Process process, Func<Process, int> read)
    {
        try { return read(process); }
        catch { return -1; }
    }

    private static int SafeThreads(Process process)
    {
        try { return process.Threads.Count; }
        catch { return -1; }
    }

    // ── PDH ───────────────────────────────────────────────────────────

    private const int PdhMoreData = unchecked((int)0x800007D2);   // PDH_MORE_DATA
    private const uint PdhFmtLarge = 0x00000100;         // PDH_FMT_LARGE
    private const uint PdhFmtNoCap100 = 0x00008000;      // PDH_FMT_NOCAP100

    [StructLayout(LayoutKind.Sequential)]
    private struct PdhFmtCounterValue
    {
        public uint CStatus;
        // union 的最大成员是 8 字节（LONGLONG / double / pointer）
        public long Value;
    }

    [DllImport("pdh.dll", CharSet = CharSet.Unicode)]
    private static extern int PdhOpenQueryW(string? dataSource, IntPtr userData,
                                            out IntPtr query);

    [DllImport("pdh.dll", CharSet = CharSet.Unicode)]
    private static extern int PdhAddEnglishCounterW(IntPtr query, string path,
                                                    IntPtr userData, out IntPtr counter);

    [DllImport("pdh.dll")]
    private static extern int PdhCollectQueryData(IntPtr query);

    [DllImport("pdh.dll")]
    private static extern int PdhGetFormattedCounterValue(IntPtr counter, uint format,
        out uint valueType, out PdhFmtCounterValue value);

    [DllImport("pdh.dll", CharSet = CharSet.Unicode)]
    private static extern int PdhExpandWildCardPathW(string? dataSource, string wildcard,
        IntPtr buffer, ref uint bufferLength, uint flags);

    [DllImport("pdh.dll")]
    private static extern int PdhCloseQuery(IntPtr query);

    private const string GpuLocalUsageWildcard = @"\GPU Process Memory(*)\Local Usage";

    /// <summary>
    /// 汇总该进程所有 GPU 实例的 <c>Local Usage</c>（专用显存）。
    ///
    /// 为什么不用 <c>PdhGetFormattedCounterArrayW</c>：对通配实例的这个计数器，
    /// 数组读取在实测里会**静默返回垃圾值**（同一进程同一时刻可读出 3.2e16、
    /// 负数或 0，而显式实例路径读出的值始终与任务管理器一致）。因此这里改为
    /// 先展开通配路径拿到**显式实例名**，再逐个读单值 —— 每个数字都能对得上。
    ///
    /// 仍然只看名字里含 <c>pid_&lt;pid&gt;_</c> 的实例：计数器覆盖全系统所有 GPU
    /// 进程，取第一条会读到别人的显存。
    /// </summary>
    private static bool TryReadGpuLocalUsage(int pid, int settleMs,
                                             out long bytes, out int instances)
    {
        bytes = 0;
        instances = 0;
        IntPtr query = IntPtr.Zero;
        try
        {
            var paths = ExpandGpuInstancePaths(pid);
            if (paths.Count == 0) return false;

            if (PdhOpenQueryW(null, IntPtr.Zero, out query) != 0) return false;

            var counters = new List<IntPtr>(paths.Count);
            foreach (string path in paths)
            {
                if (PdhAddEnglishCounterW(query, path, IntPtr.Zero, out IntPtr counter) != 0)
                    return false;
                counters.Add(counter);
            }

            if (PdhCollectQueryData(query) != 0) return false;
            if (settleMs > 0) System.Threading.Thread.Sleep(settleMs);
            if (PdhCollectQueryData(query) != 0) return false;

            foreach (IntPtr counter in counters)
            {
                int rc = PdhGetFormattedCounterValue(counter,
                    PdhFmtLarge | PdhFmtNoCap100, out _, out PdhFmtCounterValue value);
                if (rc != 0) return false;
                if (value.CStatus != 0) continue;   // 0 = PDH_CSTATUS_VALID_DATA
                // 负数只可能来自 union 被解错，明确拒绝而不是累加进去。
                if (value.Value < 0) return false;
                bytes += value.Value;
                ++instances;
            }
            return instances > 0;
        }
        catch
        {
            return false;
        }
        finally
        {
            if (query != IntPtr.Zero) PdhCloseQuery(query);
        }
    }

    /// <summary>
    /// 用 <c>PdhExpandWildCardPathW</c> 展开通配路径，只保留属于本进程的实例。
    /// </summary>
    private static List<string> ExpandGpuInstancePaths(int pid)
    {
        var result = new List<string>();
        uint length = 0;
        if (PdhExpandWildCardPathW(null, GpuLocalUsageWildcard,
                IntPtr.Zero, ref length, 0) != PdhMoreData || length == 0)
            return result;

        IntPtr buffer = Marshal.AllocHGlobal((int)length * 2);
        try
        {
            uint lengthAgain = length;
            if (PdhExpandWildCardPathW(null, GpuLocalUsageWildcard,
                    buffer, ref lengthAgain, 0) != 0)
                return result;

            string needle = "pid_" + pid + "_";
            int offset = 0;
            while (offset < (int)lengthAgain)
            {
                IntPtr item = buffer + offset * 2;
                string path = Marshal.PtrToStringUni(item) ?? "";
                if (path.Length == 0) break;
                offset += path.Length + 1;
                if (path.Contains(needle, StringComparison.Ordinal))
                    result.Add(path);
            }
            return result;
        }
        finally
        {
            Marshal.FreeHGlobal(buffer);
        }
    }
}

