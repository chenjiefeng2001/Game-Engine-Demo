using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.Text;

namespace AvaloniaEditor.Diagnostics;

/// <summary>
/// UI-VP8-C：编辑器交互路径的**真实**耗时采样器。
///
/// 设计约束（这是诊断，不是产品状态）：
///   - 只记录**已经在生产路径上发生**的调用，不制造调用、不预热、不补点；
///   - 固定容量环形缓冲，**永不增长**（长跑稳定性不依赖被测系统自身的分配）；
///   - 采样本身只做一次 <see cref="Stopwatch.GetTimestamp"/> 差值，不做格式化；
///   - 百分位在**读取时**从环形快照计算，写入路径不排序；
///   - 没有任何计时值参与运行时决策：它只出现在诊断面（gate 证据）。
///
/// gate 只接受这里的数字作为 PASS 证据（估算不算证据）。
/// </summary>
public static class FrameTelemetry
{
    /// <summary>每个 span 的环形容量。512 个样本足够覆盖 30 fps 下 ~17 秒。</summary>
    public const int RingCapacity = 512;

    private const string Sep = "|";

    private sealed class Series
    {
        public readonly double[] Samples = new double[RingCapacity];
        public int Next;
        public int Count;
        public long Recorded;
    }

    private static readonly Dictionary<string, Series> SeriesByName =
        new(StringComparer.Ordinal);
    private static readonly object Gate = new();

    /// <summary>开始一个 span。必须 <c>using</c> 释放，否则不会记账。</summary>
    public static SampleScope Measure(string name)
        => new(name, Stopwatch.GetTimestamp());

    internal static void Record(string name, double elapsedMilliseconds)
    {
        if (!double.IsFinite(elapsedMilliseconds) || elapsedMilliseconds < 0) return;
        Series series;
        lock (Gate)
        {
            if (!SeriesByName.TryGetValue(name, out series!))
            {
                series = new Series();
                SeriesByName.Add(name, series);
            }
        }
        lock (series)
        {
            series.Samples[series.Next] = elapsedMilliseconds;
            series.Next = (series.Next + 1) % RingCapacity;
            if (series.Count < RingCapacity) series.Count++;
            series.Recorded++;
        }
    }

    /// <summary>清空所有样本（gate 在测量段前调用，避免把预热混进证据）。</summary>
    public static void Reset()
    {
        lock (Gate) SeriesByName.Clear();
    }

    public static long SampleCount(string name)
    {
        lock (Gate)
            return SeriesByName.TryGetValue(name, out var series) ? series.Count : 0;
    }

    /// <summary>只读快照：p50/p95/max（毫秒）。没有样本时返回 null。</summary>
    public static TelemetrySnapshot? Snapshot(string name)
    {
        Series series;
        lock (Gate)
        {
            if (!SeriesByName.TryGetValue(name, out series!)) return null;
        }
        double[] copy;
        int count;
        long recorded;
        lock (series)
        {
            count = series.Count;
            recorded = series.Recorded;
            if (count == 0) return null;
            copy = new double[count];
            // 环形缓冲按 Next 回绕：按时间顺序取，便于人工复核 max 出现的上下文。
            for (int i = 0; i < count; i++)
            {
                int index = (series.Next - count + i + RingCapacity * 2) % RingCapacity;
                copy[i] = series.Samples[index];
            }
        }
        Array.Sort(copy);
        return new TelemetrySnapshot(name, copy.Length, recorded,
            Percentile(copy, 50), Percentile(copy, 95), copy[^1]);
    }

    private static double Percentile(double[] sorted, double percent)
    {
        int index = (int)Math.Ceiling(percent / 100.0 * sorted.Length) - 1;
        if (index < 0) index = 0;
        if (index >= sorted.Length) index = sorted.Length - 1;
        return sorted[index];
    }

    /// <summary>
    /// gate 诊断面：`span n=.. p50=.. p95=.. max=..` 用 `|` 串联，全部 invariant 格式。
    /// 未采样过的 span 不出现（不伪造 0）。
    /// </summary>
    public static string Describe(string[] names)
    {
        var builder = new StringBuilder();
        foreach (var name in names)
        {
            var snapshot = Snapshot(name);
            if (snapshot is null) continue;
            if (builder.Length > 0) builder.Append(Sep);
            builder.Append(snapshot.Value.ToHintString());
        }
        return builder.ToString();
    }

    /// <summary>VP8-C 的测量面名称（单一来源，测试按同一份清单断言）。</summary>
    public static readonly string[] RequiredSpans =
    {
        "present",
        "pick.point",
        "pick.region",
        "hover",
        "outline",
        "gizmo.hit",
        "grid.publish",
    };
}

public readonly struct SampleScope : IDisposable
{
    private readonly string _name;
    private readonly long _startTimestamp;

    internal SampleScope(string name, long startTimestamp)
    {
        _name = name;
        _startTimestamp = startTimestamp;
    }

    public void Dispose()
    {
        if (_name is null) return;
        long delta = Stopwatch.GetTimestamp() - _startTimestamp;
        FrameTelemetry.Record(_name,
            delta * 1000.0 / Stopwatch.Frequency);
    }
}

public readonly record struct TelemetrySnapshot(
    string Name, int SampleCount, long RecordedCount,
    double P50Ms, double P95Ms, double MaxMs)
{
    /// <summary>
    /// `span n=.. p50=.. p95=.. max=.. r=..`
    ///
    /// `n` 是环形缓冲里现有的样本数（上限 <see cref="FrameTelemetry.RingCapacity"/>）；
    /// `r` 是**进程启动以来**的总记录数。gate 需要两个一起看：只有 `r` 的增量
    /// ≥ 容量时，才能断定"此刻缓冲里的样本全部来自本次测量段"，而不是混着预热。
    /// 只发布 `n` 会让"取到的是旧样本"看起来和"采到了新样本"完全一样。
    /// </summary>
    public string ToHintString()
        => string.Format(CultureInfo.InvariantCulture,
            "{0} n={1} p50={2:0.###} p95={3:0.###} max={4:0.###} r={5}",
            Name, SampleCount, P50Ms, P95Ms, MaxMs, RecordedCount);
}
