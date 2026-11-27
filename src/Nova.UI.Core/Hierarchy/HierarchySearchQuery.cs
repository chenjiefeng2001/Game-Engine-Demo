namespace Nova.UI.Core.Hierarchy;

/// <summary>
/// Outliner search: free text plus a <c>t:</c> type filter.
/// <code>"player t:entity"</code> matches nodes whose type contains "entity" and
/// whose name contains "player". Tokens are combined with AND; matching is
/// case-insensitive and culture-invariant.
/// </summary>
public readonly record struct HierarchySearchQuery(string Text, string? Type)
{
    public bool IsEmpty
        => string.IsNullOrWhiteSpace(Text) && string.IsNullOrWhiteSpace(Type);

    public static HierarchySearchQuery Parse(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return default;

        var terms = new List<string>();
        string? type = null;

        foreach (var token in raw.Split(' ', StringSplitOptions.RemoveEmptyEntries))
        {
            if (token.StartsWith("t:", StringComparison.OrdinalIgnoreCase))
            {
                var value = token[2..].Trim();
                if (value.Length > 0)
                    type = value;
                continue;
            }

            terms.Add(token);
        }

        return new HierarchySearchQuery(
            terms.Count == 0 ? string.Empty : string.Join(' ', terms),
            type);
    }

    /// <summary>Split once per query, not once per node (10k rows).</summary>
    public string[] Terms
        => string.IsNullOrWhiteSpace(Text)
            ? Array.Empty<string>()
            : Text.Split(' ', StringSplitOptions.RemoveEmptyEntries);

    public bool Matches(HierarchyNodeRecord node) => Matches(node, Terms);

    public bool Matches(HierarchyNodeRecord node, IReadOnlyList<string> terms)
    {
        ArgumentNullException.ThrowIfNull(node);

        if (Type is { Length: > 0 }
            && !node.Type.Contains(Type, StringComparison.OrdinalIgnoreCase))
        {
            return false;
        }

        // Every term must appear; this keeps "fire bolt" from matching only "fire".
        for (var i = 0; i < terms.Count; i++)
        {
            if (!node.Name.Contains(terms[i], StringComparison.OrdinalIgnoreCase))
                return false;
        }

        return true;
    }
}
