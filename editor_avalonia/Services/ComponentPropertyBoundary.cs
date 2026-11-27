using System;
using System.Text;

namespace AvaloniaEditor.Services;

/// <summary>
/// F4-1 boundary between the native fetch code and managed callers.
///
/// Native contract for a string fetch:
/// <list type="bullet">
/// <item><c>&gt; 0</c>: value length (possibly larger than the buffer).</item>
/// <item><c>0</c>: the read succeeded and the value is the empty string.</item>
/// <item><c>&lt; 0</c>: the read was rejected (missing entity/component/property
///       or a bridge failure).</item>
/// </list>
/// The managed result must preserve that distinction: <c>null</c> is "not
/// available", <c>string.Empty</c> is a real empty value. Whitespace and other
/// content pass through untouched.
/// </summary>
public static class ComponentPropertyBoundary
{
    public static string? Decode(int code, byte[] buffer)
    {
        ArgumentNullException.ThrowIfNull(buffer);
        if (code < 0)
            return null;

        int length = Array.IndexOf(buffer, (byte)0);
        if (length < 0)
            length = buffer.Length;
        return Encoding.UTF8.GetString(buffer, 0, length);
    }
}
