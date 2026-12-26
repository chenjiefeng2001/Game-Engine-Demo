using System.Reflection;
using System.Runtime.InteropServices;

namespace Nova.EngineAgent.Sdk;

/// <summary>
/// Resolves <c>EngineAgentNative.dll</c> (native C ABI shared library) from the
/// application directory or the repository build tree, mirroring the
/// EditorBridge locator convention. The first successfully loaded module is
/// cached so every P/Invoke binds to the same validated binary.
/// </summary>
public static class EngineAgentNativeLocator
{
    private const string LibraryName = EngineAgentNative.LibraryName;
    private static readonly object Gate = new();
    private static bool _resolverInstalled;
    private static IntPtr _handle;
    private static string? _resolvedPath;
    private static string? _lastError;

    public static string? ResolvedPath => _resolvedPath;
    public static string? LastError => _lastError;

    public static bool TryLoad(out string? path)
    {
        lock (Gate)
        {
            var handle = LoadLocked();
            path = _resolvedPath;
            return handle != IntPtr.Zero;
        }
    }

    internal static void EnsureResolver()
    {
        lock (Gate)
        {
            if (_resolverInstalled) return;
            NativeLibrary.SetDllImportResolver(
                typeof(EngineAgentNative).Assembly, Resolve);
            _resolverInstalled = true;
        }
    }

    private static IntPtr Resolve(
        string name,
        Assembly assembly,
        DllImportSearchPath? searchPath)
    {
        if (!string.Equals(name, LibraryName, StringComparison.Ordinal))
            return IntPtr.Zero;
        lock (Gate)
        {
            return LoadLocked();
        }
    }

    private static IntPtr LoadLocked()
    {
        if (_handle != IntPtr.Zero) return _handle;
        var failures = new List<string>();
        foreach (var candidate in Candidates())
        {
            if (!File.Exists(candidate))
            {
                failures.Add($"{candidate}: missing");
                continue;
            }
            if (TryLoadCandidate(candidate, failures, out var handle))
            {
                _handle = handle;
                _resolvedPath = candidate;
                _lastError = null;
                return handle;
            }
        }
        _lastError = failures.Count == 0
            ? $"{LibraryName}.dll not found (no candidates)"
            : $"{LibraryName}.dll not found. Tried:{Environment.NewLine}  " +
              string.Join(Environment.NewLine + "  ", failures);
        return IntPtr.Zero;
    }

    private static bool TryLoadCandidate(
        string candidate,
        List<string> failures,
        out IntPtr handle)
    {
        handle = IntPtr.Zero;
        try
        {
            Marshal.SetLastSystemError(0);
            if (NativeLibrary.TryLoad(candidate, out handle)) return true;
            var error = Marshal.GetLastWin32Error();
            failures.Add(error == 0
                ? $"{candidate}: load failed"
                : $"{candidate}: load failed (Win32 {error})");
        }
        catch (Exception ex) when (ex is DllNotFoundException
            or BadImageFormatException
            or ArgumentException)
        {
            failures.Add(
                $"{candidate}: load failed ({ex.GetType().Name}: {ex.Message})");
        }
        return false;
    }

    private static IEnumerable<string> Candidates()
    {
        var overridePath = Environment.GetEnvironmentVariable(
            "ENGINE_AGENT_NATIVE_DLL");
        if (!string.IsNullOrWhiteSpace(overridePath))
            yield return overridePath;

        var baseDir = AppContext.BaseDirectory;
        yield return Path.Combine(baseDir, $"{LibraryName}.dll");

        for (var directory = new DirectoryInfo(baseDir);
             directory is not null;
             directory = directory.Parent)
        {
            if (!File.Exists(Path.Combine(directory.FullName, "Nova.sln")))
                continue;
            var root = directory.FullName;
            yield return Path.Combine(root, "build", "Debug", "agent", "Debug",
                $"{LibraryName}.dll");
            yield return Path.Combine(root, "build", "Release", "agent",
                "Release", $"{LibraryName}.dll");
            yield return Path.Combine(root, "build", "Debug", "agent",
                "Release", $"{LibraryName}.dll");
            yield return Path.Combine(root, "build", "Release", "agent",
                "Debug", $"{LibraryName}.dll");
            break;
        }
    }
}
