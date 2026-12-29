namespace Nova.Editor.Services.Projects;

public enum ProjectTemplateKind
{
    Empty,
    Sprite2D,
    Scene3D,
    ScriptDemo,
}

/// <summary>
/// Parsed command-line launch contract for Nova.Editor.App. Empty invocations
/// show the Project Hub; explicit project/CLI invocations open the editor
/// directly for backwards compatibility with existing automation and tests.
/// </summary>
public sealed record ProjectLaunchOptions(
    string? ProjectRoot,
    string? SceneRelativePath,
    bool Headless,
    ProjectTemplateKind? NewProjectTemplate,
    string? LayoutFile,
    bool ShowHub,
    string? Error)
{
    public static ProjectLaunchOptions Parse(string[]? args)
    {
        string? projectRoot = null;
        string? scene = null;
        bool headless = false;
        ProjectTemplateKind? template = null;
        string? layoutFile = null;
        bool showHub = args is null || args.Length == 0;
        string? error = null;

        for (var i = 0; i < args?.Length; i++)
        {
            var arg = args[i];
            switch (arg)
            {
                case "--project-root":
                    if (!TryNext(args, ref i, out projectRoot))
                        error ??= "missing value for --project-root";
                    break;
                case "--scene":
                    if (!TryNext(args, ref i, out scene))
                        error ??= "missing value for --scene";
                    break;
                case "--layout-file":
                    if (!TryNext(args, ref i, out layoutFile))
                        error ??= "missing value for --layout-file";
                    break;
                case "--new-project":
                    if (!TryNext(args, ref i, out var templateText) ||
                        !TryParseTemplate(templateText, out var parsedTemplate))
                    {
                        error ??= "invalid or missing value for --new-project";
                    }
                    else
                    {
                        template = parsedTemplate;
                    }
                    break;
                case "--headless":
                    headless = true;
                    break;
                case "--hub":
                    showHub = true;
                    break;
            }
        }

        if (!string.IsNullOrWhiteSpace(projectRoot))
        {
            try
            {
                projectRoot = Path.GetFullPath(projectRoot.Trim());
            }
            catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                           or PathTooLongException)
            {
                error ??= "invalid --project-root: " + ex.Message;
                projectRoot = null;
            }
        }
        if (!string.IsNullOrWhiteSpace(layoutFile))
        {
            try
            {
                layoutFile = Path.GetFullPath(layoutFile.Trim());
            }
            catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                           or PathTooLongException)
            {
                error ??= "invalid --layout-file: " + ex.Message;
                layoutFile = null;
            }
        }
        if (template is not null && projectRoot is null)
            error ??= "--new-project requires --project-root";
        if (projectRoot is not null || template is not null || headless ||
            scene is not null)
            showHub = false;

        return new ProjectLaunchOptions(
            projectRoot, scene, headless, template, layoutFile, showHub, error);
    }

    public static bool TryParseTemplate(string? text, out ProjectTemplateKind kind)
    {
        kind = ProjectTemplateKind.Empty;
        if (string.IsNullOrWhiteSpace(text))
            return false;
        var normalized = new string(text
            .Trim()
            .ToLowerInvariant()
            .Where(char.IsLetterOrDigit)
            .ToArray());
        if (normalized.Length == 0)
            return false;
        if (Enum.TryParse<ProjectTemplateKind>(
                normalized, ignoreCase: true, out kind))
            return true;
        kind = normalized switch
        {
            "2d" or "2dsprite" or "sprite" or "sprite2d" => ProjectTemplateKind.Sprite2D,
            "3d" or "3dscene" or "scene" or "scene3d" => ProjectTemplateKind.Scene3D,
            "script" or "scriptdemo" or "demo" or "lua" => ProjectTemplateKind.ScriptDemo,
            _ => ProjectTemplateKind.Empty,
        };
        return normalized is "2dsprite" or "sprite2d" or "sprite" or "2d"
            or "3dscene" or "scene3d" or "scene" or "3d"
            or "scriptdemo" or "demo" or "script" or "lua"
            or "empty";
    }

    public static string TemplateId(ProjectTemplateKind kind) => kind switch
    {
        ProjectTemplateKind.Empty => "empty",
        ProjectTemplateKind.Sprite2D => "2d-sprite",
        ProjectTemplateKind.Scene3D => "3d-scene",
        ProjectTemplateKind.ScriptDemo => "script-demo",
        _ => "empty",
    };

    private static bool TryNext(string[] args, ref int index, out string value)
    {
        value = string.Empty;
        if (index + 1 >= args.Length)
            return false;
        var next = args[index + 1];
        if (next.StartsWith("--", StringComparison.Ordinal))
            return false;
        index++;
        value = next;
        return true;
    }
}
