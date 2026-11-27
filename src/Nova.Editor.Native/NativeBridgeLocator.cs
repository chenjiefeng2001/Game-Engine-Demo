using System.Reflection;
using System.Runtime.InteropServices;

namespace Nova.Editor.Native;

/// <summary>
/// Resolves <c>EditorBridge.dll</c> without relying on the process CWD. Missing
/// DLLs are a normal, non-fatal state: the Nova shell then keeps the offline
/// placeholder instead of failing to start.
/// </summary>
public static class NativeBridgeLocator
{
    private const string LibraryName = "EditorBridge";
    private static readonly object Gate = new();
    private static bool _resolverInstalled;
    private static string? _resolvedPath;

    public static string? ResolvedPath => _resolvedPath;

    public static bool TryLoad(out string? path)
    {
        lock (Gate)
        {
            if (_resolvedPath is not null)
            {
                path = _resolvedPath;
                return true;
            }

            if (!_resolverInstalled)
            {
                NativeLibrary.SetDllImportResolver(
                    typeof(NativeBridgeLocator).Assembly,
                    Resolve);
                _resolverInstalled = true;
            }

            path = null;
            foreach (var candidate in Candidates())
            {
                if (!File.Exists(candidate))
                    continue;

                if (NativeLibrary.TryLoad(candidate, out _))
                {
                    _resolvedPath = candidate;
                    path = candidate;
                    return true;
                }
            }

            return false;
        }
    }

    private static IntPtr Resolve(string name, Assembly assembly, DllImportSearchPath? searchPath)
    {
        if (!string.Equals(name, LibraryName, StringComparison.Ordinal))
            return IntPtr.Zero;

        foreach (var candidate in Candidates())
        {
            if (File.Exists(candidate) && NativeLibrary.TryLoad(candidate, out var handle))
            {
                _resolvedPath ??= candidate;
                return handle;
            }
        }

        return IntPtr.Zero;
    }

    private static IEnumerable<string> Candidates()
    {
        var baseDir = AppContext.BaseDirectory;
        yield return Path.Combine(baseDir, "EditorBridge.dll");

        for (var directory = new DirectoryInfo(baseDir); directory is not null; directory = directory.Parent)
        {
            if (!File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                continue;

            var root = directory.FullName;
            yield return Path.Combine(root, "build", "Debug", "bridge", "Debug", "EditorBridge.dll");
            yield return Path.Combine(root, "build", "Release", "bridge", "Release", "EditorBridge.dll");
            yield return Path.Combine(root, "build", "Debug", "bridge", "Release", "EditorBridge.dll");
            yield return Path.Combine(root, "build", "Release", "bridge", "Debug", "EditorBridge.dll");
            break;
        }
    }
}
