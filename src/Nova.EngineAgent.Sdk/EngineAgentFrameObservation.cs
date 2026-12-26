using System.Runtime.InteropServices;

namespace Nova.EngineAgent.Sdk;

[Flags]
public enum EngineAgentFrameChannels : uint
{
    None = 0,
    Color = 1u << 0,
    Depth = 1u << 1,
    ObjectId = 1u << 2,
    Normal = 1u << 3,
    Velocity = 1u << 4,
    All = Color | Depth | ObjectId | Normal | Velocity
}

/// <summary>
/// Owns caller-provided frame buffers pinned for zero-copy observation. Views
/// reference the pinned memory; callers must keep the source alive until they
/// are done reading observation views.
/// </summary>
public sealed unsafe class EngineAgentFrameSource : IDisposable
{
    internal const int MaxDimension = 16384;

    private readonly byte[]? _color;
    private readonly float[]? _depth;
    private readonly uint[]? _objectId;
    private readonly float[]? _normal;
    private readonly float[]? _velocity;
    private GCHandle[]? _pins;
    private int _disposed;

    internal EngineAgentNative.FrameSourceRaw Native;

    public EngineAgentFrameSource(
        ulong frameId,
        int width,
        int height,
        byte[]? color = null,
        float[]? depth = null,
        uint[]? objectId = null,
        float[]? normal = null,
        float[]? velocity = null)
    {
        if (frameId == 0)
            throw Invalid("frame_id must be non-zero");
        if (width <= 0 || height <= 0 || width > MaxDimension ||
            height > MaxDimension)
            throw Invalid("frame dimensions out of range");
        if (color is null && depth is null && objectId is null &&
            normal is null && velocity is null)
            throw Invalid("frame source requires at least one channel");

        var pixels = (ulong)width * (ulong)height;
        ValidateLength(color, pixels * 4, "color");
        ValidateLength(depth, pixels, "depth");
        ValidateLength(objectId, pixels, "objectId");
        ValidateLength(normal, pixels * 3, "normal");
        ValidateLength(velocity, pixels * 2, "velocity");

        FrameId = frameId;
        Width = width;
        Height = height;
        _color = color;
        _depth = depth;
        _objectId = objectId;
        _normal = normal;
        _velocity = velocity;
        _pins = new GCHandle[5];
        Native = new EngineAgentNative.FrameSourceRaw
        {
            frame_id = frameId,
            width = (uint)width,
            height = (uint)height
        };
        try
        {
            Native.color = PinSurface(color, 0, width, height, 4);
            Native.depth = PinSurface(depth, 1, width, height, 4);
            Native.object_id = PinSurface(objectId, 2, width, height, 4);
            Native.normal = PinSurface(normal, 3, width, height, 12);
            Native.velocity = PinSurface(velocity, 4, width, height, 8);
        }
        catch
        {
            FreePins();
            throw;
        }
    }

    ~EngineAgentFrameSource()
    {
        FreePins();
    }

    public ulong FrameId { get; }
    public int Width { get; }
    public int Height { get; }
    public bool IsDisposed => Volatile.Read(ref _disposed) != 0;

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) != 0) return;
        FreePins();
        Native = default;
        GC.SuppressFinalize(this);
    }

    internal void EnsureAlive()
    {
        if (IsDisposed)
            throw new ObjectDisposedException(nameof(EngineAgentFrameSource));
    }

    private EngineAgentNative.FrameSurfaceRaw PinSurface(
        Array? array,
        int slot,
        int width,
        int height,
        int elementBytes)
    {
        if (array is null) return default;
        if (_pins is null || !_pins[slot].Equals(default(GCHandle)))
        {
            // Slot was already pinned: release defensively before reuse.
            if (_pins is not null && slot < _pins.Length &&
                _pins[slot].IsAllocated)
                _pins[slot].Free();
        }
        var pin = GCHandle.Alloc(array, GCHandleType.Pinned);
        _pins![slot] = pin;
        return new EngineAgentNative.FrameSurfaceRaw
        {
            data = unchecked((ulong)pin.AddrOfPinnedObject().ToInt64()),
            width = (uint)width,
            height = (uint)height,
            row_pitch_bytes = (ulong)((long)width * elementBytes)
        };
    }

    private void FreePins()
    {
        var pins = Interlocked.Exchange(ref _pins, null);
        if (pins is null) return;
        foreach (var pin in pins)
        {
            if (pin.IsAllocated) pin.Free();
        }
    }

    private static void ValidateLength(Array? array, ulong expected,
        string label)
    {
        if (array is null) return;
        if ((ulong)array.Length != expected)
        {
            throw Invalid(
                $"{label} length must be {expected} elements");
        }
    }

    private static EngineAgentException Invalid(string message) =>
        new(EngineAgentErrorCodes.InvalidArgument, message);
}

public sealed unsafe class EngineAgentFrameObserver : IDisposable
{
    private IntPtr _handle;

    public EngineAgentFrameObserver()
    {
        _handle = EngineAgentNative.EngineAgent_CreateFrameObserver();
        if (_handle == IntPtr.Zero)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.RuntimeException,
                "frame observer creation failed");
        }
    }

    public bool IsDisposed => _handle == IntPtr.Zero;

    public void Dispose()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero) return;
        _handle = IntPtr.Zero;
        EngineAgentNative.EngineAgent_DestroyFrameObserver(handle);
    }

    public ulong ObservedCount
    {
        get
        {
            var handle = RequireHandle();
            ThrowIfFailed(EngineAgentNative.EngineAgent_GetFrameObserverCount(
                handle, out var count));
            return count;
        }
    }

    public void Reset()
    {
        var handle = RequireHandle();
        ThrowIfFailed(
            EngineAgentNative.EngineAgent_ResetFrameObserver(handle));
    }

    public EngineAgentFrameObservation Observe(
        EngineAgentFrameSource source,
        EngineAgentFrameChannels channels = EngineAgentFrameChannels.All,
        int roiX = 0,
        int roiY = 0,
        int roiWidth = 0,
        int roiHeight = 0,
        uint downsample = 1)
    {
        ArgumentNullException.ThrowIfNull(source);
        var handle = RequireHandle();
        source.EnsureAlive();
        if (roiX < 0 || roiY < 0 || roiWidth < 0 || roiHeight < 0)
        {
            throw new EngineAgentException(
                EngineAgentErrorCodes.InvalidArgument,
                "ROI coordinates must be non-negative");
        }
        var nativeSource = source.Native;
        EngineAgentNative.FrameObservationRaw raw = default;
        var code = EngineAgentNative.EngineAgent_FrameObserverObserve(
            handle, &nativeSource, (uint)channels, (uint)roiX, (uint)roiY,
            (uint)roiWidth, (uint)roiHeight, downsample, &raw);
        ThrowIfFailed(code);
        return new EngineAgentFrameObservation(source, raw);
    }

    private IntPtr RequireHandle()
    {
        var handle = _handle;
        if (handle == IntPtr.Zero)
            throw new ObjectDisposedException(nameof(EngineAgentFrameObserver));
        return handle;
    }

    private static void ThrowIfFailed(int code)
    {
        if (code != EngineAgentErrorCodes.Ok)
        {
            throw new EngineAgentException(code,
                EngineAgentClient.DefaultErrorMessage(code));
        }
    }
}

public sealed class EngineAgentFrameObservation : IDisposable
{
    private readonly EngineAgentFrameSource _source;
    private readonly EngineAgentNative.FrameObservationRaw _raw;
    private int _disposed;

    internal EngineAgentFrameObservation(EngineAgentFrameSource source,
        EngineAgentNative.FrameObservationRaw raw)
    {
        _source = source;
        _raw = raw;
    }

    public bool IsDisposed => Volatile.Read(ref _disposed) != 0;
    public ulong FrameId => _raw.frame_id;
    public int FullWidth => (int)_raw.full_width;
    public int FullHeight => (int)_raw.full_height;
    public int RoiX => (int)_raw.roi_x;
    public int RoiY => (int)_raw.roi_y;
    public int RoiWidth => (int)_raw.roi_width;
    public int RoiHeight => (int)_raw.roi_height;
    public uint Downsample => _raw.downsample;
    public bool Complete => _raw.complete != 0;
    public EngineAgentFrameChannels RequestedChannels =>
        (EngineAgentFrameChannels)_raw.requested_mask;

    public EngineAgentFrameChannelView? Color =>
        ChannelView(EngineAgentFrameChannels.Color, 0);
    public EngineAgentFrameChannelView? Depth =>
        ChannelView(EngineAgentFrameChannels.Depth, 1);
    public EngineAgentFrameChannelView? ObjectId =>
        ChannelView(EngineAgentFrameChannels.ObjectId, 2);
    public EngineAgentFrameChannelView? Normal =>
        ChannelView(EngineAgentFrameChannels.Normal, 3);
    public EngineAgentFrameChannelView? Velocity =>
        ChannelView(EngineAgentFrameChannels.Velocity, 4);

    public void Dispose()
    {
        Interlocked.Exchange(ref _disposed, 1);
    }

    private EngineAgentFrameChannelView? ChannelView(
        EngineAgentFrameChannels expected, int index)
    {
        if (IsDisposed)
            throw new ObjectDisposedException(
                nameof(EngineAgentFrameObservation));
        _source.EnsureAlive();
        var view = _raw.GetChannel(index);
        if (view.valid == 0 || view.channel != (uint)expected) return null;
        return new EngineAgentFrameChannelView(_source, view);
    }
}

public sealed unsafe class EngineAgentFrameChannelView
{
    private readonly EngineAgentFrameSource _source;
    private readonly EngineAgentNative.FrameChannelViewRaw _raw;

    internal EngineAgentFrameChannelView(EngineAgentFrameSource source,
        EngineAgentNative.FrameChannelViewRaw raw)
    {
        _source = source;
        _raw = raw;
    }

    public EngineAgentFrameChannels Channel =>
        (EngineAgentFrameChannels)_raw.channel;
    public string Name => Channel switch
    {
        EngineAgentFrameChannels.Color => "color",
        EngineAgentFrameChannels.Depth => "depth",
        EngineAgentFrameChannels.ObjectId => "object_id",
        EngineAgentFrameChannels.Normal => "normal",
        EngineAgentFrameChannels.Velocity => "velocity",
        _ => "unknown"
    };
    public int ElementBytes => (int)_raw.element_bytes;
    public int Width => (int)_raw.width;
    public int Height => (int)_raw.height;
    public ulong RowStrideBytes => _raw.row_stride_bytes;
    public ulong PixelStrideBytes => _raw.pixel_stride_bytes;
    public int Components => Channel switch
    {
        EngineAgentFrameChannels.Color => 4,
        EngineAgentFrameChannels.Normal => 3,
        EngineAgentFrameChannels.Velocity => 2,
        _ => 1
    };
    public string Dtype => Channel switch
    {
        EngineAgentFrameChannels.Color => "uint8",
        EngineAgentFrameChannels.ObjectId => "uint32",
        _ => "float32"
    };

    public IntPtr DataPointer
    {
        get
        {
            EnsureAlive();
            return new IntPtr(unchecked((long)_raw.data));
        }
    }

    public ulong ByteLength
    {
        get
        {
            EnsureAlive();
            if (_raw.width == 0 || _raw.height == 0) return 0;
            return (ulong)(_raw.height - 1) * _raw.row_stride_bytes +
                   (ulong)(_raw.width - 1) * _raw.pixel_stride_bytes +
                   _raw.element_bytes;
        }
    }

    public ReadOnlySpan<byte> AsBytes()
    {
        EnsureAlive();
        var length = ByteLength;
        if (length > int.MaxValue)
            throw new NotSupportedException(
                "frame view exceeds ReadOnlySpan length limit");
        return new ReadOnlySpan<byte>((void*)DataPointer, (int)length);
    }

    public byte ReadUInt8(int x, int y, int component = 0)
    {
        EnsureAlive();
        if (Channel != EngineAgentFrameChannels.Color)
            throw new InvalidOperationException(
                "ReadUInt8 requires the color channel");
        ValidateElement(x, y, component);
        return *((byte*)ElementPointer(x, y) + component);
    }

    public uint ReadUInt32(int x, int y, int component = 0)
    {
        EnsureAlive();
        if (Channel != EngineAgentFrameChannels.ObjectId)
            throw new InvalidOperationException(
                "ReadUInt32 requires the object_id channel");
        ValidateElement(x, y, component);
        return *((uint*)ElementPointer(x, y) + component);
    }

    public float ReadFloat32(int x, int y, int component = 0)
    {
        EnsureAlive();
        if (Channel != EngineAgentFrameChannels.Depth &&
            Channel != EngineAgentFrameChannels.Normal &&
            Channel != EngineAgentFrameChannels.Velocity)
            throw new InvalidOperationException(
                "ReadFloat32 requires a float32 channel");
        ValidateElement(x, y, component);
        return *((float*)ElementPointer(x, y) + component);
    }

    private void EnsureAlive()
    {
        if (_source.IsDisposed)
            throw new ObjectDisposedException(nameof(EngineAgentFrameSource));
    }

    private void ValidateElement(int x, int y, int component)
    {
        if (x < 0 || x >= Width || y < 0 || y >= Height)
            throw new ArgumentOutOfRangeException(nameof(x));
        if (component < 0 || component >= Components)
            throw new ArgumentOutOfRangeException(nameof(component));
    }

    private byte* ElementPointer(int x, int y)
    {
        return (byte*)DataPointer +
               (nint)y * (nint)_raw.row_stride_bytes +
               (nint)x * (nint)_raw.pixel_stride_bytes;
    }
}
