using System.Reflection;
using System.Text;

namespace Nova.Editor.Services.Projects;

/// <summary>
/// Exports the embedded LuaLS type-stub document to every project at
/// <c>.nova/types/engine_api.d.lua</c>. The embedded copy is generated from
/// the native <c>LuaTypeStubs</c> manifest and kept in sync by the
/// <c>test_scripting</c> drift gate.
/// </summary>
public static class ScriptTypeStubExporter
{
    public const string ProjectRelativePath = ".nova/types/engine_api.d.lua";
    public const string ResourceName =
        "Nova.Editor.Services.Resources.engine_api.d.lua";

    public static bool TryWrite(
        string projectRoot, out string? fullPath, out string? error)
    {
        fullPath = null;
        error = null;
        if (string.IsNullOrWhiteSpace(projectRoot))
        {
            error = "project root is empty";
            return false;
        }

        try
        {
            var root = Path.GetFullPath(projectRoot);
            using var stream = typeof(ScriptTypeStubExporter).Assembly
                .GetManifestResourceStream(ResourceName);
            if (stream is null)
            {
                error = "embedded script type stub is missing";
                return false;
            }

            using var reader = new StreamReader(
                stream, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
            var content = reader.ReadToEnd();
            var target = Path.Combine(
                root, ".nova", "types", "engine_api.d.lua");
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            var temp = target + ".tmp";
            File.WriteAllText(
                temp, content, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
            File.Move(temp, target, overwrite: true);
            fullPath = target;
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            error = ex.Message;
            return false;
        }
    }
}
