using System.Globalization;
using System.Numerics;
using System.Text.Json;
using Nova.Editor.Services;
using Nova.Editor.Services.Assets;
using Nova.Editor.Services.Commands;
using Nova.Editor.Services.Model;
using Nova.Editor.Services.Viewport;
using Nova.UI;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Views.Viewport;

/// <summary>
/// Runs sandboxed Lua editor scripts through the native host and applies the
/// recorded operation list as one managed transaction. Extracted from the
/// viewport view-model so script transaction rules can be evolved and tested
/// independently from camera, picking, gizmo and overlay state.
/// </summary>
public sealed class ViewportScriptRunner
{
    private const int MaxEditorScriptOps = 512;

    private readonly EditorWorkspace _workspace;
    private readonly Action<string?> _setDelta;
    private readonly Action<string> _appendLog;
    private readonly Func<SceneNode?> _resolveActiveNode;
    private readonly Func<bool> _focusSelected;

    public ViewportScriptRunner(
        EditorWorkspace workspace,
        Action<string?> setDelta,
        Action<string> appendLog,
        Func<SceneNode?> resolveActiveNode,
        Func<bool> focusSelected)
    {
        _workspace = workspace ?? throw new ArgumentNullException(nameof(workspace));
        _setDelta = setDelta ?? throw new ArgumentNullException(nameof(setDelta));
        _appendLog = appendLog ?? throw new ArgumentNullException(nameof(appendLog));
        _resolveActiveNode = resolveActiveNode ??
            throw new ArgumentNullException(nameof(resolveActiveNode));
        _focusSelected = focusSelected ??
            throw new ArgumentNullException(nameof(focusSelected));
    }

    /// <summary>
    /// Runs a Lua editor script by project-relative asset path: the native
    /// host records its editor operations in a sandbox, then this method
    /// applies them to the managed document as one transaction (selection
    /// changes are editor state; transforms join a single undo entry). A
    /// script error applies nothing.
    /// </summary>
    public bool Run(string relativePath)
    {
        var source = _workspace.ViewportFrameSource;
        var record = _workspace.AssetCatalog?.FindByRelativePath(relativePath);
        if (source is null || !source.Capabilities.SupportsEditorScripts ||
            record is null)
        {
            _setDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
        if (record.Kind != AssetKind.Script)
        {
            // The editor-script transaction path is Lua-only; WASM scene
            // scripts execute through the runtime Play path instead.
            _setDelta(NovaStrings.Get("viewport.script.unsupported"));
            return false;
        }

        var active = _resolveActiveNode();
        var seedName = active?.Name;
        Vector3? seedPosition = active is null
            ? null
            : TransformGizmoMath.WorldTransform(active).Position;
        if (!source.ExecuteEditorScript(record.FullPath, seedName, seedPosition,
                BuildSnapshotChunk()))
        {
            // Surface the script's own error text when the host recorded one.
            if (source.TryGetEditorScriptResult(out var errorJson) &&
                TryReadScriptError(errorJson, out var errorText))
                _setDelta(errorText);
            else
                _setDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
        if (!source.TryGetEditorScriptResult(out var json))
        {
            _setDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
        if (!ApplyResult(json))
            return false;
        if (TryFormatScriptProfile(json, out var profileLine))
        {
            _workspace.Log.Info(profileLine);
            _appendLog(profileLine);
        }
        return true;
    }

    private static bool TryFormatScriptProfile(string json, out string line)
    {
        line = string.Empty;
        try
        {
            using var parsed = JsonDocument.Parse(json);
            if (!parsed.RootElement.TryGetProperty("profile", out var profile) ||
                profile.ValueKind != JsonValueKind.Object)
                return false;
            if (!TryReadNonNegativeInt64(profile, "elapsedMicros", out var micros) ||
                !TryReadNonNegativeInt64(profile, "instructions", out var instructions) ||
                !TryReadNonNegativeInt64(profile, "memoryPeakBytes", out var peak) ||
                !TryReadNonNegativeInt64(profile, "allocatedBytes", out var allocated))
                return false;
            line = NovaStrings.Format(
                "viewport.script.profile", micros, instructions, peak, allocated);
            return true;
        }
        catch (JsonException)
        {
            return false;
        }

        static bool TryReadNonNegativeInt64(
            JsonElement parent, string key, out long value)
        {
            value = 0;
            if (!parent.TryGetProperty(key, out var element) ||
                element.ValueKind != JsonValueKind.Number ||
                !element.TryGetInt64(out value))
                return false;
            return value >= 0;
        }
    }

    /// <summary>
    /// Builds the read-only `editor_snapshot` Lua table (node name -> world
    /// position) seeded before the script runs, so scripts can branch on
    /// current scene state without a synchronous query channel. Oversized
    /// snapshots are dropped (the script then sees no table).
    /// </summary>
    private static void AppendLuaString(
        System.Text.StringBuilder builder, string value)
    {
        builder.Append('"');
        foreach (var ch in value)
        {
            switch (ch)
            {
                case '\\': builder.Append("\\\\"); break;
                case '"': builder.Append("\\\""); break;
                case '\n': builder.Append("\\n"); break;
                case '\r': builder.Append("\\r"); break;
                case '\t': builder.Append("\\t"); break;
                default:
                    if (ch < 0x20 || ch == 0x7f)
                    {
                        builder.Append('\\')
                            .Append(((int)ch).ToString(
                                "D3", CultureInfo.InvariantCulture));
                    }
                    else
                    {
                        builder.Append(ch);
                    }
                    break;
            }
        }
        builder.Append('"');
    }

    private string BuildSnapshotChunk()
    {
        var builder = new System.Text.StringBuilder("editor_snapshot = {");
        foreach (var node in _workspace.Document.Root.Descendants())
        {
            var position = TransformGizmoMath.WorldTransform(node).Position;
            builder.Append('[');
            AppendLuaString(builder, node.Name);
            builder.Append("]={x=")
                .Append(position.X.ToString("R", CultureInfo.InvariantCulture))
                .Append(",y=")
                .Append(position.Y.ToString("R", CultureInfo.InvariantCulture))
                .Append(",z=")
                .Append(position.Z.ToString("R", CultureInfo.InvariantCulture))
                .Append('}');
            builder.Append(',');
            if (builder.Length > 60000)
                return string.Empty;
        }
        builder.Append('}');
        return builder.ToString();
    }

    private static bool TryReadScriptError(string json, out string error)
    {
        error = string.Empty;
        try
        {
            using var parsed = JsonDocument.Parse(json);
            if (parsed.RootElement.TryGetProperty("error", out var element) &&
                element.ValueKind == JsonValueKind.String)
            {
                error = element.GetString() ?? string.Empty;
                return error.Length > 0;
            }
        }
        catch (JsonException)
        {
            // Fall through with no readable error.
        }
        return false;
    }

    /// <summary>
    /// Applies a recorded editor-script result. All operations are parsed and
    /// validated before any mutation; structural and transform steps then run
    /// as one <see cref="EditorScriptCommand"/> transaction so any failure
    /// leaves document, history, selection and script log untouched.
    /// </summary>
    public bool ApplyResult(string json)
    {
        var document = _workspace.Document;
        try
        {
            using var parsed = JsonDocument.Parse(json);
            var root = parsed.RootElement;
            if (!root.TryGetProperty("ok", out var ok) ||
                ok.ValueKind != JsonValueKind.True ||
                !root.TryGetProperty("ops", out var ops) ||
                ops.ValueKind != JsonValueKind.Array)
            {
                _setDelta(NovaStrings.Get("viewport.script.failed"));
                return false;
            }
            if (ops.GetArrayLength() > MaxEditorScriptOps)
            {
                _setDelta(NovaStrings.Get("viewport.script.failed"));
                return false;
            }

            static string? OpKind(JsonElement op) =>
                op.ValueKind == JsonValueKind.Object &&
                op.TryGetProperty("op", out var kindElement) &&
                kindElement.ValueKind == JsonValueKind.String
                    ? kindElement.GetString()
                    : null;

            static bool TryRequireName(JsonElement op, out string name)
            {
                name = string.Empty;
                if (!op.TryGetProperty("name", out var element) ||
                    element.ValueKind != JsonValueKind.String)
                    return false;
                name = element.GetString() ?? string.Empty;
                return name.Length > 0;
            }

            static bool TryRequireNumber(
                JsonElement op, string key, out double value)
            {
                value = 0d;
                if (!op.TryGetProperty(key, out var element) ||
                    element.ValueKind != JsonValueKind.Number)
                    return false;
                if (!element.TryGetDouble(out value) || !double.IsFinite(value))
                    return false;
                return true;
            }

            var byName = new Dictionary<string, SceneNode>(StringComparer.Ordinal);
            var liveNodes = new HashSet<SceneNode>();
            foreach (var node in document.Root.Descendants())
            {
                byName.TryAdd(node.Name, node);
                liveNodes.Add(node);
            }

            var simulatedSelection = new List<SceneNode>();
            foreach (var id in _workspace.Selection.SelectedIds)
            {
                if (document.Find(id) is { } selected)
                    simulatedSelection.Add(selected);
            }
            var selectionChanged = false;
            var steps = new List<EditorScriptCommand.Step>();
            var logs = new List<string>();
            var frameSelected = false;
            var applied = 0;

            foreach (var op in ops.EnumerateArray())
            {
                var kind = OpKind(op);
                switch (kind)
                {
                    case "select":
                        {
                            if (!TryRequireName(op, out var name) ||
                                !byName.TryGetValue(name, out var node))
                                return Fail();
                            simulatedSelection = [node];
                            selectionChanged = true;
                            applied++;
                            break;
                        }
                    case "createEntity":
                        {
                            if (!TryRequireName(op, out var name) ||
                                byName.ContainsKey(name))
                                return Fail();
                            var node = SceneNodeSchema.CreateNode(
                                new UiId("entity." + Guid.NewGuid().ToString("N")),
                                name, "Entity");
                            byName[name] = node;
                            liveNodes.Add(node);
                            steps.Add(new EditorScriptCommand.AddEntityStep(node));
                            applied++;
                            break;
                        }
                    case "deleteEntity":
                        {
                            if (!TryRequireName(op, out var name) ||
                                !byName.TryGetValue(name, out var node))
                                return Fail();
                            if (byName.TryGetValue(name, out var mapped) &&
                                ReferenceEquals(mapped, node))
                                byName.Remove(name);
                            foreach (var removed in node.Descendants().Prepend(node))
                            {
                                liveNodes.Remove(removed);
                                if (byName.TryGetValue(removed.Name, out var mappedNode) &&
                                    ReferenceEquals(mappedNode, removed))
                                    byName.Remove(removed.Name);
                                if (simulatedSelection.Remove(removed))
                                    selectionChanged = true;
                            }
                            steps.Add(new EditorScriptCommand.DeleteEntityStep(node));
                            applied++;
                            break;
                        }
                    case "setPosition":
                        {
                            if (!TryRequireName(op, out var name) ||
                                !byName.TryGetValue(name, out var node) ||
                                !TryRequireNumber(op, "x", out var x) ||
                                !TryRequireNumber(op, "y", out var y) ||
                                !TryRequireNumber(op, "z", out var z))
                                return Fail();
                            steps.Add(new EditorScriptCommand.SetPositionStep(
                                node, x, y, z));
                            applied++;
                            break;
                        }
                    case "moveSelected":
                        {
                            if (!TryRequireNumber(op, "dx", out var dx) ||
                                !TryRequireNumber(op, "dy", out var dy) ||
                                !TryRequireNumber(op, "dz", out var dz) ||
                                !float.IsFinite((float)dx) ||
                                !float.IsFinite((float)dy) ||
                                !float.IsFinite((float)dz))
                                return Fail();
                            var moving = simulatedSelection
                                .Where(liveNodes.Contains)
                                .ToArray();
                            if (moving.Length > 0)
                            {
                                steps.Add(new EditorScriptCommand.TranslateStep(
                                    moving,
                                    new Vector3((float)dx, (float)dy, (float)dz)));
                            }
                            applied++;
                            break;
                        }
                    case "frameSelected":
                        frameSelected = true;
                        applied++;
                        break;
                    case "log":
                        {
                            if (!op.TryGetProperty("message", out var messageElement) ||
                                messageElement.ValueKind != JsonValueKind.String)
                                return Fail();
                            logs.Add(messageElement.GetString() ?? string.Empty);
                            break;
                        }
                    default:
                        return Fail();
                }
            }

            if (steps.Count > 0)
                _workspace.History.Execute(new EditorScriptCommand(document, steps));

            if (selectionChanged)
            {
                var finalSelection = simulatedSelection
                    .Where(node => document.Contains(node.Id))
                    .ToList();
                if (finalSelection.Count > 0)
                {
                    _workspace.Selection.SetSelection(
                        finalSelection.Select(node => node.Id),
                        finalSelection[^1].Id);
                }
                else
                {
                    _workspace.Selection.Clear();
                }
            }
            if (frameSelected)
            {
                try
                {
                    _focusSelected();
                }
                catch
                {
                    // Framing is a viewport projection after the transaction
                    // has committed; a backend failure cannot roll it back.
                }
            }

            foreach (var log in logs)
            {
                _workspace.Log.Info(log);
                _appendLog(log);
            }
            var text = NovaStrings.Format("viewport.script.applied", applied);
            var lastLog = logs.Count > 0 ? logs[^1] : null;
            _setDelta(lastLog is null ? text : text + " · " + lastLog);
            return true;
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException
                                       or FormatException or OverflowException
                                       or ArgumentException or KeyNotFoundException
                                       or AggregateException)
        {
            _setDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }

        bool Fail()
        {
            _setDelta(NovaStrings.Get("viewport.script.failed"));
            return false;
        }
    }
}
