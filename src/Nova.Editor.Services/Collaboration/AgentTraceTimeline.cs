using System.Text;
using System.Text.Json;
using Nova.EngineAgent.Sdk;

namespace Nova.Editor.Services.Collaboration;

public enum AgentTraceReplayStatus
{
    NotRun,
    Verified,
    Rejected,
}

public sealed record AgentTraceRecord(
    ulong Sequence,
    int Kind,
    int Status,
    ulong FrameIndex,
    ulong Seed,
    float FixedDt,
    ulong StateHash,
    string Action,
    string ActorTag,
    string Detail)
{
    public double ElapsedSeconds => FrameIndex * (double)FixedDt;
}

public sealed record AgentTraceReplayResult(
    AgentTraceReplayStatus Status,
    ulong FinalHash,
    string Diagnostic)
{
    public static AgentTraceReplayResult NotRun()
        => new(AgentTraceReplayStatus.NotRun, 0, string.Empty);

    public static AgentTraceReplayResult Verified(ulong finalHash)
        => new(AgentTraceReplayStatus.Verified, finalHash, string.Empty);

    public static AgentTraceReplayResult Rejected(string diagnostic)
        => new(AgentTraceReplayStatus.Rejected, 0, diagnostic);

    public bool IsVerified => Status == AgentTraceReplayStatus.Verified;
}

public sealed record AgentTraceSnapshot(
    string SourcePath,
    IReadOnlyList<AgentTraceRecord> Records,
    AgentTraceReplayResult Replay,
    string? Error)
{
    public bool HasRecords => Records.Count > 0;
}

/// <summary>
/// Read-only managed projection of the frozen EngineAgent JSONL trace format
/// (agent/include/engine_agent/AgentTrace.h). Parsing mirrors the native
/// fail-closed rules: strict JSON objects, monotonically increasing sequence,
/// finite non-negative fixed_dt, bounded string fields and no partial result
/// on malformed input. Replay verification calls the real native stepper trace
/// replay through EngineAgentClient rather than re-implementing hashes.
/// </summary>
public static class AgentTraceService
{
    public const int ActionMaxBytes = 64;
    public const int ActorTagMaxBytes = 64;
    public const int DetailMaxBytes = 255;

    public static AgentTraceSnapshot Parse(string? jsonl, string? sourcePath = null)
    {
        var path = sourcePath ?? string.Empty;
        var records = new List<AgentTraceRecord>();
        if (string.IsNullOrEmpty(jsonl))
            return new AgentTraceSnapshot(path, records, AgentTraceReplayResult.NotRun(), null);

        var lineNumber = 0;
        var position = 0;
        while (position < jsonl!.Length)
        {
            var newline = jsonl.IndexOf('\n', position);
            var end = newline >= 0 ? newline : jsonl.Length;
            var line = jsonl[position..end];
            if (line.EndsWith('\r'))
                line = line[..^1];
            position = newline >= 0 ? newline + 1 : jsonl.Length;
            lineNumber++;

            if (!TryParseLine(line, out var record, out var error))
            {
                return new AgentTraceSnapshot(
                    path, Array.Empty<AgentTraceRecord>(),
                    AgentTraceReplayResult.NotRun(),
                    $"line {lineNumber}: {error}");
            }
            if (record!.Sequence <= (records.Count == 0 ? 0 : records[^1].Sequence))
            {
                return new AgentTraceSnapshot(
                    path, Array.Empty<AgentTraceRecord>(),
                    AgentTraceReplayResult.NotRun(),
                    $"line {lineNumber}: sequence must be strictly increasing");
            }
            records.Add(record);
        }

        return new AgentTraceSnapshot(path, records, AgentTraceReplayResult.NotRun(), null);
    }

    public static AgentTraceReplayResult VerifyReplay(string? jsonl)
    {
        if (string.IsNullOrEmpty(jsonl))
            return AgentTraceReplayResult.Rejected("trace is empty");
        try
        {
            var finalHash = EngineAgentClient.ReplayStepperTraceJsonl(jsonl!);
            return AgentTraceReplayResult.Verified(finalHash);
        }
        catch (EngineAgentException exception)
        {
            return AgentTraceReplayResult.Rejected(exception.Message);
        }
        catch (Exception exception) when (exception is ArgumentException
                                             or InvalidOperationException
                                             or DllNotFoundException)
        {
            return AgentTraceReplayResult.Rejected(exception.Message);
        }
    }

    public static AgentTraceSnapshot ParseAndVerify(string? jsonl,
        string? sourcePath = null)
    {
        var snapshot = Parse(jsonl, sourcePath);
        if (snapshot.Error is not null)
            return snapshot;
        if (!snapshot.HasRecords)
            return snapshot;
        return snapshot with
        {
            Replay = VerifyReplay(jsonl),
        };
    }

    public static AgentTraceSnapshot LoadFile(string? path, bool verifyReplay = false)
    {
        var source = path ?? string.Empty;
        if (string.IsNullOrWhiteSpace(source))
            return new AgentTraceSnapshot(source, Array.Empty<AgentTraceRecord>(),
                AgentTraceReplayResult.NotRun(), "trace file path is empty");
        try
        {
            var fullPath = Path.GetFullPath(source);
            if (!File.Exists(fullPath))
                return new AgentTraceSnapshot(fullPath,
                    Array.Empty<AgentTraceRecord>(),
                    AgentTraceReplayResult.NotRun(),
                    "trace file does not exist: " + fullPath);
            var text = File.ReadAllText(fullPath, Encoding.UTF8);
            return verifyReplay
                ? ParseAndVerify(text, fullPath)
                : Parse(text, fullPath);
        }
        catch (Exception exception) when (exception is IOException
                                             or UnauthorizedAccessException
                                             or ArgumentException
                                             or NotSupportedException
                                             or PathTooLongException)
        {
            return new AgentTraceSnapshot(source,
                Array.Empty<AgentTraceRecord>(),
                AgentTraceReplayResult.NotRun(), exception.Message);
        }
    }

    private static bool TryParseLine(string line, out AgentTraceRecord? record,
        out string error)
    {
        record = null;
        error = string.Empty;
        if (line.Length == 0)
        {
            error = "empty trace line";
            return false;
        }

        JsonDocument document;
        try
        {
            document = JsonDocument.Parse(line);
        }
        catch (JsonException exception)
        {
            error = "invalid JSON: " + exception.Message;
            return false;
        }

        using (document)
        {
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object)
            {
                error = "trace line must be a JSON object";
                return false;
            }

            if (!TryReadUInt64(root, "seq", out var sequence, out error))
                return false;
            if (sequence == 0)
            {
                error = "seq must be greater than zero";
                return false;
            }
            if (!TryReadInt32(root, "kind", out var kind, out error))
                return false;
            if (kind < 1 || kind > 5)
            {
                error = "kind must be in 1..5";
                return false;
            }
            if (!TryReadInt32(root, "status", out var status, out error))
                return false;
            if (!TryReadUInt64(root, "frame_index", out var frameIndex, out error) ||
                !TryReadUInt64(root, "seed", out var seed, out error) ||
                !TryReadUInt64(root, "state_hash", out var stateHash, out error))
            {
                return false;
            }
            if (!TryReadNumber(root, "fixed_dt", out var fixedDtRaw, out error))
                return false;
            var fixedDt = (float)fixedDtRaw;
            if (!float.IsFinite(fixedDt) || fixedDt < 0f)
            {
                error = "fixed_dt must be finite and non-negative";
                return false;
            }
            if (!TryReadString(root, "action", out var action, out error) ||
                !TryReadString(root, "actor_tag", out var actorTag, out error) ||
                !TryReadString(root, "detail", out var detail, out error))
            {
                return false;
            }
            if (Encoding.UTF8.GetByteCount(action) > ActionMaxBytes)
            {
                error = "action exceeds maximum length";
                return false;
            }
            if (Encoding.UTF8.GetByteCount(actorTag) > ActorTagMaxBytes)
            {
                error = "actor_tag exceeds maximum length";
                return false;
            }
            if (Encoding.UTF8.GetByteCount(detail) > DetailMaxBytes)
            {
                error = "detail exceeds maximum length";
                return false;
            }

            record = new AgentTraceRecord(
                sequence, kind, status, frameIndex,
                seed, fixedDt, stateHash, action, actorTag, detail);
            return true;
        }
    }

    private static bool TryReadUInt64(JsonElement root, string name,
        out ulong value, out string error)
    {
        value = 0;
        error = string.Empty;
        if (!root.TryGetProperty(name, out var property) ||
            property.ValueKind != JsonValueKind.Number ||
            !property.TryGetUInt64(out value))
        {
            error = name + " must be a non-negative integer";
            return false;
        }
        return true;
    }

    private static bool TryReadInt32(JsonElement root, string name,
        out int value, out string error)
    {
        value = 0;
        error = string.Empty;
        if (!root.TryGetProperty(name, out var property) ||
            property.ValueKind != JsonValueKind.Number ||
            !property.TryGetInt32(out value))
        {
            error = name + " must be a 32-bit integer";
            return false;
        }
        return true;
    }

    private static bool TryReadNumber(JsonElement root, string name,
        out double value, out string error)
    {
        value = 0;
        error = string.Empty;
        if (!root.TryGetProperty(name, out var property) ||
            property.ValueKind != JsonValueKind.Number ||
            !property.TryGetDouble(out value))
        {
            error = name + " must be a number";
            return false;
        }
        return true;
    }

    private static bool TryReadString(JsonElement root, string name,
        out string value, out string error)
    {
        value = string.Empty;
        error = string.Empty;
        if (!root.TryGetProperty(name, out var property) ||
            property.ValueKind != JsonValueKind.String)
        {
            error = name + " must be a string";
            return false;
        }
        value = property.GetString() ?? string.Empty;
        return true;
    }
}
