using System.Threading.Channels;

namespace Nova.EngineAgent.Sdk;

/// <summary>
/// Thread-safe serial actor/mailbox over a single <see cref="EngineAgentClient"/>
/// (U4.1). The native session is created, used and disposed exclusively on one
/// dedicated worker thread; background AI workers, UI tasks and async callers
/// may submit work concurrently and every request is executed in FIFO order.
/// </summary>
public sealed class EngineAgentActor : IDisposable, IAsyncDisposable
{
    private readonly Channel<MailboxItem> _mailbox =
        Channel.CreateUnbounded<MailboxItem>(new UnboundedChannelOptions
        {
            SingleReader = true,
            SingleWriter = false,
            AllowSynchronousContinuations = false,
        });
    private readonly TaskCompletionSource _completion =
        new(TaskCreationOptions.RunContinuationsAsynchronously);
    private int _disposed;
    private int _pending;

    private EngineAgentActor() { }

    public static EngineAgentActor Start(EngineAgentOptions? options = null)
    {
        options ??= new EngineAgentOptions();
        // Validate eagerly through the public client factory contract by
        // creating on the worker thread; failed creation surfaces on Start.
        var actor = new EngineAgentActor();
        using var ready = new ManualResetEventSlim(false);
        Exception? startupError = null;
        var thread = new Thread(() =>
        {
            EngineAgentClient? client = null;
            try
            {
                client = EngineAgentClient.Create(options);
            }
            catch (Exception ex)
            {
                startupError = ex;
                ready.Set();
                actor._completion.TrySetException(ex);
                return;
            }
            ready.Set();
            try
            {
                while (actor._mailbox.Reader
                           .WaitToReadAsync().AsTask().GetAwaiter().GetResult())
                {
                    while (actor._mailbox.Reader.TryRead(out var item))
                    {
                        Interlocked.Decrement(ref actor._pending);
                        item.Execute(client);
                    }
                }
            }
            catch (Exception ex)
            {
                actor._completion.TrySetException(ex);
                return;
            }
            finally
            {
                client.Dispose();
            }
            actor._completion.TrySetResult();
        })
        {
            IsBackground = true,
            Name = "EngineAgentActor",
        };
        thread.Start();
        ready.Wait();
        if (startupError is not null)
        {
            // Drain the already-failed worker exception into the caller.
            try { actor._completion.Task.GetAwaiter().GetResult(); }
            catch { /* startupError carries the original failure */ }
            throw startupError;
        }
        return actor;
    }

    public bool IsDisposed => Volatile.Read(ref _disposed) != 0;

    public int PendingCount => Volatile.Read(ref _pending);

    public Task Completion => _completion.Task;

    public Task<T> InvokeAsync<T>(
        Func<EngineAgentClient, T> work,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(work);
        ThrowIfDisposed();
        if (cancellationToken.IsCancellationRequested)
            return Task.FromCanceled<T>(cancellationToken);
        var tcs = new TaskCompletionSource<T>(
            TaskCreationOptions.RunContinuationsAsynchronously);
        var item = new SyncItem<T>(work, tcs, cancellationToken);
        Enqueue(item);
        return tcs.Task;
    }

    public Task InvokeAsync(
        Action<EngineAgentClient> work,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(work);
        return InvokeAsync(client =>
        {
            work(client);
            return true;
        }, cancellationToken);
    }

    public Task<T> InvokeAsync<T>(
        Func<EngineAgentClient, CancellationToken, Task<T>> work,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(work);
        ThrowIfDisposed();
        if (cancellationToken.IsCancellationRequested)
            return Task.FromCanceled<T>(cancellationToken);
        var tcs = new TaskCompletionSource<T>(
            TaskCreationOptions.RunContinuationsAsynchronously);
        var item = new AsyncItem<T>(work, tcs, cancellationToken);
        Enqueue(item);
        return tcs.Task;
    }

    public Task<T> InvokeAsync<T>(
        Func<EngineAgentClient, Task<T>> work,
        CancellationToken cancellationToken = default)
    {
        ArgumentNullException.ThrowIfNull(work);
        return InvokeAsync((client, _) => work(client), cancellationToken);
    }

    private void Enqueue(MailboxItem item)
    {
        Interlocked.Increment(ref _pending);
        if (!_mailbox.Writer.TryWrite(item))
        {
            Interlocked.Decrement(ref _pending);
            ThrowIfDisposed();
            throw new InvalidOperationException("agent actor mailbox rejected work");
        }
    }

    private void ThrowIfDisposed()
    {
        if (IsDisposed)
            throw new ObjectDisposedException(nameof(EngineAgentActor));
    }

    public ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref _disposed, 1) == 0)
            _mailbox.Writer.TryComplete();
        return new ValueTask(_completion.Task);
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposed, 1) == 0)
            _mailbox.Writer.TryComplete();
        try
        {
            _completion.Task.GetAwaiter().GetResult();
        }
        catch
        {
            // Dispose must not throw worker faults that belong to requests.
        }
    }

    private abstract class MailboxItem
    {
        protected MailboxItem(CancellationToken cancellationToken)
            => CancellationToken = cancellationToken;

        public CancellationToken CancellationToken { get; }

        public abstract void Execute(EngineAgentClient client);
    }

    private sealed class SyncItem<T> : MailboxItem
    {
        private readonly Func<EngineAgentClient, T> _work;
        private readonly TaskCompletionSource<T> _tcs;

        public SyncItem(Func<EngineAgentClient, T> work,
            TaskCompletionSource<T> tcs, CancellationToken cancellationToken)
            : base(cancellationToken)
        {
            _work = work;
            _tcs = tcs;
        }

        public override void Execute(EngineAgentClient client)
        {
            if (CancellationToken.IsCancellationRequested)
            {
                _tcs.TrySetCanceled(CancellationToken);
                return;
            }
            try
            {
                _tcs.TrySetResult(_work(client));
            }
            catch (OperationCanceledException)
            {
                _tcs.TrySetCanceled(CancellationToken);
            }
            catch (Exception ex)
            {
                _tcs.TrySetException(ex);
            }
        }
    }

    private sealed class AsyncItem<T> : MailboxItem
    {
        private readonly Func<EngineAgentClient, CancellationToken, Task<T>> _work;
        private readonly TaskCompletionSource<T> _tcs;

        public AsyncItem(Func<EngineAgentClient, CancellationToken, Task<T>> work,
            TaskCompletionSource<T> tcs, CancellationToken cancellationToken)
            : base(cancellationToken)
        {
            _work = work;
            _tcs = tcs;
        }

        public override void Execute(EngineAgentClient client)
        {
            if (CancellationToken.IsCancellationRequested)
            {
                _tcs.TrySetCanceled(CancellationToken);
                return;
            }
            try
            {
                var result = _work(client, CancellationToken)
                    .GetAwaiter().GetResult();
                _tcs.TrySetResult(result);
            }
            catch (OperationCanceledException)
            {
                _tcs.TrySetCanceled(CancellationToken);
            }
            catch (Exception ex)
            {
                _tcs.TrySetException(ex);
            }
        }
    }
}
