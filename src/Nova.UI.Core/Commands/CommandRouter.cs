using Nova.UI;

namespace Nova.UI.Core.Commands;

/// <summary>
/// Single dispatch point for menu, toolbar, shortcuts, and automation. Handlers
/// are registered by the composition root, not by controls.
/// </summary>
public sealed class CommandRouter : ICommandRouter
{
    private readonly Dictionary<UiId, CommandDescriptor> _commands = new();

    public IReadOnlyList<CommandDescriptor> Commands => _commands.Values.ToArray();

    public event EventHandler<CommandRoutedEventArgs>? Executed;

    public bool Register(CommandDescriptor descriptor)
    {
        ArgumentNullException.ThrowIfNull(descriptor);
        if (descriptor.Id.IsEmpty) throw new ArgumentException("Command id is required.", nameof(descriptor));
        if (string.IsNullOrWhiteSpace(descriptor.Label))
            throw new ArgumentException("Command label is required.", nameof(descriptor));
        ArgumentNullException.ThrowIfNull(descriptor.CanExecute);
        ArgumentNullException.ThrowIfNull(descriptor.Execute);

        if (!string.IsNullOrWhiteSpace(descriptor.Gesture)
            && _commands.Values.Any(existing =>
                string.Equals(existing.Gesture, descriptor.Gesture, StringComparison.OrdinalIgnoreCase)))
        {
            return false; // duplicate gesture: first registration wins
        }

        return _commands.TryAdd(descriptor.Id, descriptor);
    }

    public bool CanExecute(UiId id)
    {
        if (!_commands.TryGetValue(id, out var descriptor)) return false;
        try
        {
            return descriptor.CanExecute();
        }
        catch
        {
            // A broken predicate makes the command unavailable, never fatal.
            return false;
        }
    }

    public CommandResult Execute(UiId id)
    {
        if (!_commands.TryGetValue(id, out var descriptor))
            return CommandResult.Failure("command.unknown", $"{id}: unknown command");

        try
        {
            if (!descriptor.CanExecute())
                return CommandResult.Failure(
                    "command.unavailable", $"{id}: command is currently unavailable");

            descriptor.Execute();
            var result = CommandResult.Ok();
            RaiseExecuted(descriptor, result);
            return result;
        }
        catch (Exception ex)
        {
            // Routing is a boundary: a failing command must not take down the shell.
            var result = CommandResult.Failure("command.exception", $"{id}: {ex.Message}");
            RaiseExecuted(descriptor, result);
            return result;
        }
    }

    private void RaiseExecuted(CommandDescriptor descriptor, CommandResult result)
    {
        var handlers = Executed;
        if (handlers is null) return;

        var args = new CommandRoutedEventArgs(descriptor, result);
        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<CommandRoutedEventArgs>)handler)(this, args);
            }
            catch
            {
                // Routing observers cannot change a completed command result.
            }
        }
    }

}
