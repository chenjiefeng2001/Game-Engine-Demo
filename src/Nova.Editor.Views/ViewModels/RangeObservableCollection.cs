using System.Collections;
using System.Collections.ObjectModel;
using System.Collections.Specialized;
using System.ComponentModel;

namespace Nova.Editor.Views.ViewModels;

/// <summary>
/// Observable collection that can move a whole batch at once: one ranged
/// Add/Remove notification (or one Reset for a full swap) instead of one event
/// per row. The console rebuilds its filtered view on every filter change; a
/// per-row event storm made the virtualized list tear down thousands of times.
/// </summary>
public sealed class RangeObservableCollection<T> : ObservableCollection<T>
{
    private bool _suppressNotifications;

    /// <summary>Replaces the contents and raises a single reset notification.</summary>
    public void ReplaceAll(IEnumerable<T> items)
    {
        ArgumentNullException.ThrowIfNull(items);

        // Copy first: a caller may pass the same collection it is replacing
        // (e.g. its own snapshot), and clearing it would empty the source too.
        var replacement = items as List<T> ?? items.ToList();
        _suppressNotifications = true;
        try
        {
            Items.Clear();
            foreach (var item in replacement)
                Items.Add(item);
        }
        finally
        {
            _suppressNotifications = false;
        }

        RaiseReset();
    }

    /// <summary>
    /// Appends a batch and raises a single Add notification carrying the range,
    /// so a projection can extend incrementally instead of rebuilding.
    /// </summary>
    public void AddRange(IEnumerable<T> items)
    {
        ArgumentNullException.ThrowIfNull(items);

        var added = items as IList<T> ?? items.ToList();
        if (added.Count == 0)
            return;

        var startIndex = Items.Count;
        _suppressNotifications = true;
        try
        {
            foreach (var item in added)
                Items.Add(item);
        }
        finally
        {
            _suppressNotifications = false;
        }

        OnPropertyChanged(new PropertyChangedEventArgs(nameof(Count)));
        OnPropertyChanged(new PropertyChangedEventArgs("Item[]"));
        // The non-generic IList overload is the ranged one; passing List<T>
        // directly selects the object overload and reports the list itself as
        // a single changed item, which breaks every projection that iterates.
        OnCollectionChanged(new NotifyCollectionChangedEventArgs(
            NotifyCollectionChangedAction.Add, (IList)added, startIndex));
    }

    /// <summary>
    /// Drops <paramref name="count"/> leading items with one ranged Remove
    /// notification. The backing list is trimmed in one slice, so a per-poll
    /// 32-row trim stays O(n) instead of shifting the list 32 times.
    /// </summary>
    public void RemoveHeadRange(int count)
    {
        if (count <= 0)
            return;

        var removed = Math.Min(count, Items.Count);
        if (removed == 0)
            return;

        var removedItems = new List<T>(removed);
        _suppressNotifications = true;
        try
        {
            for (var index = 0; index < removed; index++)
                removedItems.Add(Items[index]);

            if (Items is List<T> backing)
            {
                backing.RemoveRange(0, removed);
            }
            else
            {
                for (var index = 0; index < removed; index++)
                    Items.RemoveAt(0);
            }
        }
        finally
        {
            _suppressNotifications = false;
        }

        OnPropertyChanged(new PropertyChangedEventArgs(nameof(Count)));
        OnPropertyChanged(new PropertyChangedEventArgs("Item[]"));
        OnCollectionChanged(new NotifyCollectionChangedEventArgs(
            NotifyCollectionChangedAction.Remove, (IList)removedItems, 0));
    }

    protected override void OnCollectionChanged(NotifyCollectionChangedEventArgs e)
    {
        if (_suppressNotifications)
            return;
        base.OnCollectionChanged(e);
    }

    protected override void OnPropertyChanged(PropertyChangedEventArgs e)
    {
        if (_suppressNotifications)
            return;
        base.OnPropertyChanged(e);
    }

    private void RaiseReset()
    {
        OnPropertyChanged(new PropertyChangedEventArgs(nameof(Count)));
        OnPropertyChanged(new PropertyChangedEventArgs("Item[]"));
        OnCollectionChanged(new NotifyCollectionChangedEventArgs(
            NotifyCollectionChangedAction.Reset));
    }
}
