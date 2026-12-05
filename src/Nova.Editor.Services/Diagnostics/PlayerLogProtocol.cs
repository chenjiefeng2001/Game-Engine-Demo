using System.Globalization;
using System.Text.Json;
using Nova.Editor.Native;

namespace Nova.Editor.Services.Diagnostics;

/// <summary>
/// Player/remote log endpoint. The editor is the client: a player opens a TCP
/// listener and streams newline-delimited JSON records. The endpoint accepts
/// either <c>host:port</c> or <c>tcp://host:port</c>; a bare host uses the
/// protocol default port.
/// </summary>
public readonly record struct PlayerLogEndpoint(string Host, int Port)
{
    public const int DefaultPort = 45123;

    public static bool TryParse(
        string? text,
        out PlayerLogEndpoint endpoint,
        out string? error)
    {
        endpoint = default;
        error = null;

        var raw = (text ?? string.Empty).Trim();
        if (raw.Length == 0)
        {
            error = "endpoint is empty";
            return false;
        }

        if (raw.StartsWith("tcp://", StringComparison.OrdinalIgnoreCase))
            raw = raw["tcp://".Length..];
        else if (raw.Contains("://", StringComparison.Ordinal))
        {
            error = "only tcp:// endpoints are supported";
            return false;
        }

        if (raw.Contains('/') || raw.Contains('\\'))
        {
            error = "endpoint must be host:port, not a path";
            return false;
        }

        string host;
        string portText;
        if (raw.StartsWith('['))
        {
            var close = raw.IndexOf(']');
            if (close <= 1 || close + 1 >= raw.Length || raw[close + 1] != ':')
            {
                error = "IPv6 endpoints must use [address]:port";
                return false;
            }

            host = raw[1..close];
            portText = raw[(close + 2)..];
        }
        else
        {
            var colon = raw.LastIndexOf(':');
            if (colon < 0)
            {
                host = raw;
                portText = DefaultPort.ToString(CultureInfo.InvariantCulture);
            }
            else
            {
                host = raw[..colon];
                portText = raw[(colon + 1)..];
            }
        }

        host = host.Trim();
        if (host.Length == 0 || host.Length > 255 || host.Any(char.IsWhiteSpace))
        {
            error = "endpoint host is invalid";
            return false;
        }
        if (host.Contains(':') && !raw.StartsWith('['))
        {
            error = "IPv6 endpoints must use [address]:port";
            return false;
        }

        if (!int.TryParse(portText, NumberStyles.None, CultureInfo.InvariantCulture, out var port)
            || port is < 1 or > 65535)
        {
            error = "endpoint port must be between 1 and 65535";
            return false;
        }

        endpoint = new PlayerLogEndpoint(host, port);
        return true;
    }

    public override string ToString()
        => Host.Contains(':')
            ? $"tcp://[{Host}]:{Port.ToString(CultureInfo.InvariantCulture)}"
            : $"tcp://{Host}:{Port.ToString(CultureInfo.InvariantCulture)}";
}

public enum PlayerLogLineKind
{
    Hello,
    Log,
    Bye,
}

/// <summary>One decoded line from a player stream.</summary>
public readonly record struct PlayerLogMessage(
    PlayerLogLineKind Kind,
    string? SessionId,
    string? SessionName,
    EngineLogRecordView Record);

/// <summary>
/// NDJSON wire contract for player logs. The first line SHOULD be a hello:
/// <code>
/// {"type":"hello","protocol":"nova.player.log","version":1,
///  "session":"game-01","name":"Player - Level 1"}
/// </code>
/// Log lines use the same field names as the managed record:
/// <code>
/// {"type":"log","sequence":42,"timestampUtcUs":0,"level":3,"flags":0,
///  "category":"Game","source":"Player.cpp:12","message":"...",
///  "frameId":100,"threadId":7,"contextId":3,"stack":""}
/// </code>
/// A line without <c>type</c> is accepted as a log line for small players.
/// </summary>
public static class PlayerLogProtocol
{
    public const string Name = "nova.player.log";
    public const int Version = 1;
    public const int MaxLineChars = 64 * 1024;
    public const int MaxPendingRecords = 4096;
    public const int MaxBatch = EditorBridgeApi.EngineLogPollBatch;

    public static string CreateHelloLine(string? sessionId, string? name)
        => JsonSerializer.Serialize(new
        {
            type = "hello",
            protocol = Name,
            version = Version,
            session = sessionId,
            name = name,
        });

    public static string CreateByeLine()
        => "{\"type\":\"bye\"}";

    public static string CreateLogLine(EngineLogRecordView record)
        => JsonSerializer.Serialize(new
        {
            type = "log",
            sequence = record.Sequence,
            timestampUtcUs = record.TimestampUtcUs,
            level = record.Level,
            flags = record.Flags,
            category = record.Category,
            source = record.Source,
            message = record.Message,
            frameId = record.FrameId,
            threadId = record.ThreadId,
            contextId = record.ContextId,
            stack = record.Stack,
        });

    public static bool TryParseLine(
        string line,
        out PlayerLogMessage message,
        out string? error)
    {
        message = default;
        error = null;

        if (line.Length == 0)
        {
            error = "empty line";
            return false;
        }
        if (line.Length > MaxLineChars)
        {
            error = "line exceeds the player log line budget";
            return false;
        }

        try
        {
            using var document = JsonDocument.Parse(line, new JsonDocumentOptions
            {
                MaxDepth = 8,
            });
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object)
            {
                error = "line is not a JSON object";
                return false;
            }

            var type = GetString(root, "type") ?? "log";
            if (string.Equals(type, "hello", StringComparison.OrdinalIgnoreCase))
            {
                var protocol = GetString(root, "protocol");
                if (!string.Equals(protocol, Name, StringComparison.Ordinal))
                {
                    error = "unsupported player log protocol";
                    return false;
                }
                if (GetInt32(root, "version", 0) != Version)
                {
                    error = "unsupported player log protocol version";
                    return false;
                }

                message = new PlayerLogMessage(
                    PlayerLogLineKind.Hello,
                    GetString(root, "session"),
                    GetString(root, "name"),
                    default);
                return true;
            }

            if (string.Equals(type, "bye", StringComparison.OrdinalIgnoreCase))
            {
                message = new PlayerLogMessage(PlayerLogLineKind.Bye, null, null, default);
                return true;
            }

            if (!string.Equals(type, "log", StringComparison.OrdinalIgnoreCase))
            {
                error = "unknown player log line type";
                return false;
            }

            var level = (byte)Math.Clamp(GetInt32(root, "level", 2), 0, 5);
            var flags = (byte)Math.Clamp(GetInt32(root, "flags", 0), 0, byte.MaxValue);
            var record = new EngineLogRecordView(
                GetUInt64(root, "sequence", 0),
                GetInt64(root, "timestampUtcUs", 0),
                level,
                flags,
                Cap(GetString(root, "category"), EditorBridgeApi.EngineLogCategoryBytes),
                Cap(GetString(root, "source"), EditorBridgeApi.EngineLogSourceBytes),
                Cap(GetString(root, "message"), EditorBridgeApi.EngineLogMessageBytes),
                GetUInt64(root, "frameId", 0),
                GetUInt64(root, "threadId", 0),
                GetUInt64(root, "contextId", 0),
                Cap(GetString(root, "stack"), EditorBridgeApi.EngineLogStackBytes));
            message = new PlayerLogMessage(PlayerLogLineKind.Log, null, null, record);
            return true;
        }
        catch (JsonException ex)
        {
            error = "invalid player log JSON: " + ex.Message;
            return false;
        }
    }

    private static string? GetString(JsonElement root, string name)
    {
        if (!root.TryGetProperty(name, out var element))
            return null;
        return element.ValueKind switch
        {
            JsonValueKind.String => element.GetString(),
            JsonValueKind.Number => element.GetRawText(),
            _ => null,
        };
    }

    private static int GetInt32(JsonElement root, string name, int fallback)
    {
        if (!root.TryGetProperty(name, out var element))
            return fallback;
        if (element.ValueKind == JsonValueKind.Number && element.TryGetInt32(out var value))
            return value;
        return fallback;
    }

    private static long GetInt64(JsonElement root, string name, long fallback)
    {
        if (!root.TryGetProperty(name, out var element))
            return fallback;
        if (element.ValueKind == JsonValueKind.Number && element.TryGetInt64(out var value))
            return value;
        return fallback;
    }

    private static ulong GetUInt64(JsonElement root, string name, ulong fallback)
    {
        if (!root.TryGetProperty(name, out var element))
            return fallback;
        if (element.ValueKind == JsonValueKind.Number && element.TryGetUInt64(out var value))
            return value;
        return fallback;
    }

    private static string Cap(string? value, int max)
    {
        if (string.IsNullOrEmpty(value))
            return string.Empty;
        return value.Length <= max ? value : value[..max];
    }
}
