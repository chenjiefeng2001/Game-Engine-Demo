using System.Reflection;
using System.Runtime.InteropServices;

namespace Nova.Editor.Native;

/// <summary>
/// Resolves <c>EditorBridge.dll</c> without relying on the process CWD. Missing
/// DLLs are a normal, non-fatal state: the Nova shell then keeps the offline
/// placeholder instead of failing to start.
///
/// <para>
/// The first successful candidate is cached and reused by the DLL-import
/// resolver. Re-scanning on every P/Invoke used to let a stale same-named DLL
/// win after a fallback load had already pulled in its dependencies, so the
/// validated path and the actual bound module could differ.
/// </para>
/// </summary>
public static class NativeBridgeLocator
{
    private const string LibraryName = "EditorBridge";
    private static readonly object Gate = new();
    private static bool _resolverInstalled;
    private static IntPtr _handle;
    private static string? _resolvedPath;
    private static string? _lastError;

    public static string? ResolvedPath => _resolvedPath;

    /// <summary>Detailed candidate failure report from the last failed scan.</summary>
    public static string? LastError => _lastError;

    public static bool TryLoad(out string? path)
    {
        lock (Gate)
        {
            if (_handle != IntPtr.Zero)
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
            _lastError = null;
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
                    path = candidate;
                    return true;
                }
            }

            _lastError = DescribeFailures(failures);
            return false;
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
            // The resolver must return exactly the module TryLoad validated.
            // Re-scanning candidates here is what allowed a stale app-local DLL
            // to shadow the fallback 1.42 bridge once OpenAL32 was resident.
            if (_handle != IntPtr.Zero)
                return _handle;

            var failures = new List<string>();
            foreach (var candidate in Candidates())
            {
                if (!File.Exists(candidate))
                    continue;

                if (TryLoadCandidate(candidate, failures, out var handle))
                {
                    _handle = handle;
                    _resolvedPath = candidate;
                    _lastError = null;
                    return handle;
                }
            }

            _lastError = DescribeFailures(failures);
            return IntPtr.Zero;
        }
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
            if (NativeLibrary.TryLoad(candidate, out handle))
                return true;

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

    private static string DescribeFailures(List<string> failures)
    {
        if (failures.Count == 0)
            return "EditorBridge.dll not found (no candidates)";

        return "EditorBridge.dll not found. Tried:" +
            Environment.NewLine + "  " +
            string.Join(Environment.NewLine + "  ", failures);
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
