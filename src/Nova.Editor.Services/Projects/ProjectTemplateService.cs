using System.IO.Compression;
using System.Text;
using System.Text.Json;
using Nova.UI.Core.Localization;

namespace Nova.Editor.Services.Projects;

/// <summary>
/// Creates real, immediately openable project folders for the Project Hub.
/// Every template writes a metadata envelope, a native manifest, a scene, and
/// any starter assets it references; no template fakes engine state.
/// </summary>
public static class ProjectTemplateService
{
    public sealed record TemplateDefinition(
        ProjectTemplateKind Kind,
        string Id,
        string Name,
        string Description);

    public static IReadOnlyList<TemplateDefinition> Templates { get; } =
    [
        new(ProjectTemplateKind.Empty, "empty",
            NovaStrings.Get("hub.template.empty.name"),
            NovaStrings.Get("hub.template.empty.description")),
        new(ProjectTemplateKind.Sprite2D, "2d-sprite",
            NovaStrings.Get("hub.template.sprite.name"),
            NovaStrings.Get("hub.template.sprite.description")),
        new(ProjectTemplateKind.Scene3D, "3d-scene",
            NovaStrings.Get("hub.template.scene3d.name"),
            NovaStrings.Get("hub.template.scene3d.description")),
        new(ProjectTemplateKind.ScriptDemo, "script-demo",
            NovaStrings.Get("hub.template.script.name"),
            NovaStrings.Get("hub.template.script.description")),
    ];

    public static bool CreateProject(
        string rootPath, ProjectTemplateKind template, out string? error)
    {
        error = null;
        if (string.IsNullOrWhiteSpace(rootPath))
        {
            error = "project path is empty";
            return false;
        }
        string root;
        try
        {
            root = Path.GetFullPath(rootPath);
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException
                                       or PathTooLongException)
        {
            error = "invalid project path: " + ex.Message;
            return false;
        }

        try
        {
            if (Directory.Exists(root) &&
                Directory.EnumerateFileSystemEntries(root).Any())
            {
                error = "the destination folder is not empty";
                return false;
            }
            Directory.CreateDirectory(root);
            var projectName = new DirectoryInfo(root).Name;
            if (string.IsNullOrWhiteSpace(projectName))
                projectName = "Nova Project";

            const string contentFolder = "assets/project";
            var sceneRelative = contentFolder + "/Main.scene";
            var manifestRelative = contentFolder + "/manifest.json";
            var contentDir = Path.Combine(root, "assets", "project");
            Directory.CreateDirectory(Path.Combine(contentDir, "tex"));

            var assets = new List<object>();
            var entities = BuildEntities(template, contentDir, assets);

            var manifest = new
            {
                assets,
                version = 1,
            };
            WriteJson(Path.Combine(contentDir, "manifest.json"), manifest);

            var scene = new
            {
                entities,
                format = "engine.scene",
                version = 1,
            };
            WriteJson(Path.Combine(contentDir, "Main.scene"), scene);

            var metadata = new
            {
                format = 1,
                name = projectName,
                template = ProjectLaunchOptions.TemplateId(template),
                scene = sceneRelative,
                manifest = manifestRelative,
            };
            WriteJson(Path.Combine(root, ".nova", "project.json"), metadata);
            if (!ScriptTypeStubExporter.TryWrite(root, out _, out var stubError))
            {
                throw new IOException(
                    stubError ?? "failed to export script type stubs");
            }
            if (template == ProjectTemplateKind.ScriptDemo)
                WriteSampleScriptPlugin(root);
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException
                                       or JsonException or ArgumentException)
        {
            error = ex.Message;
            return false;
        }
    }

    private static List<object> BuildEntities(
        ProjectTemplateKind template, string contentDir, List<object> assets)
    {
        switch (template)
        {
            case ProjectTemplateKind.Empty:
                return [];
            case ProjectTemplateKind.Sprite2D:
                {
                    const string guid = "c1000000000000000000000000000001";
                    var texturePath = Path.Combine(contentDir, "tex", "player.png");
                    WriteSolidPng(texturePath, 16, 16, 64, 180, 255, 255);
                    assets.Add(new
                    {
                        guid,
                        path = "assets/project/tex/player.png",
                        type = "Texture",
                    });
                    return
                    [
                        new
                        {
                            activeSelf = true,
                            name = "Player",
                            position = new[] { 0.0, 0.0, 0.0 },
                            sprite = guid,
                            spriteLayer = 1,
                            spriteVisible = true,
                        },
                    ];
                }
            case ProjectTemplateKind.Scene3D:
                return
                [
                    new
                    {
                        activeSelf = true,
                        name = "Main Camera",
                        position = new[] { 0.0, 3.0, 10.0 },
                        rotation = new[] { 0.0, 0.0, 0.0, 1.0 },
                        components = new object[]
                        {
                            new
                            {
                                type = "Camera",
                                data = new
                                {
                                    enabled = true,
                                    fov = 60.0,
                                    near = 0.1,
                                    far = 1000.0,
                                },
                            },
                        },
                    },
                    new
                    {
                        activeSelf = true,
                        name = "Key Light",
                        position = new[] { 3.0, 6.0, 2.0 },
                        components = new object[]
                        {
                            new
                            {
                                type = "Light",
                                data = new
                                {
                                    type = "Directional",
                                    intensity = 2.0,
                                    radius = 10.0,
                                    color = new[] { 1.0, 0.9, 0.7 },
                                },
                            },
                        },
                    },
                    new
                    {
                        activeSelf = true,
                        name = "Floor",
                        position = new[] { 0.0, 0.0, 0.0 },
                        components = new object[]
                        {
                            new
                            {
                                type = "Collider",
                                data = new
                                {
                                    shape = "Box",
                                    halfX = 5.0,
                                    halfY = 0.25,
                                    halfZ = 5.0,
                                    enabled = true,
                                },
                            },
                        },
                    },
                    new
                    {
                        activeSelf = true,
                        name = "Body",
                        position = new[] { 0.0, 3.0, 0.0 },
                        components = new object[]
                        {
                            new
                            {
                                type = "Collider",
                                data = new
                                {
                                    shape = "Box",
                                    halfX = 0.5,
                                    halfY = 0.5,
                                    halfZ = 0.5,
                                    enabled = true,
                                },
                            },
                            new
                            {
                                type = "RigidBody",
                                data = new
                                {
                                    motionType = "Dynamic",
                                    linearDamping = 0.1,
                                    angularDamping = 0.1,
                                    enabled = true,
                                },
                            },
                        },
                    },
                ];
            case ProjectTemplateKind.ScriptDemo:
                {
                    const string scriptGuid = "c2000000000000000000000000000001";
                    var scriptPath = Path.Combine(contentDir, "main.lua");
                    File.WriteAllText(scriptPath,
                        "-- Nova script template\n"
                        + "_PERSIST = _PERSIST or {}\n"
                        + "function OnCreate()\n"
                        + "    Engine.log.info('Script demo started')\n"
                        + "end\n"
                        + "function OnUpdate(dt)\n"
                        + "end\n",
                        new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
                    assets.Add(new
                    {
                        guid = scriptGuid,
                        path = "assets/project/main.lua",
                        type = "Script",
                    });
                    return
                    [
                        new
                        {
                            activeSelf = true,
                            name = "Director",
                            position = new[] { 0.0, 0.0, 0.0 },
                            script = scriptGuid,
                        },
                        new
                        {
                            activeSelf = true,
                            name = "Player",
                            position = new[] { 0.0, 0.0, 0.0 },
                        },
                    ];
                }
            default:
                return [];
        }
    }

    private static void WriteSampleScriptPlugin(string root)
    {
        var pluginDir = Path.Combine(root, "plugins", "sample");
        Directory.CreateDirectory(pluginDir);
        WriteJson(Path.Combine(pluginDir, "plugin.json"), new
        {
            format = 1,
            kind = "script",
            id = "SamplePlugin",
            name = "Sample Plugin",
            version = "1.0.0",
            description = "Starter script plugin for the Script Demo template",
            entry = "plugin.lua",
            permissions = new[] { "scene.read" },
        });
        File.WriteAllText(
            Path.Combine(pluginDir, "plugin.lua"),
            "-- Nova sample script plugin loaded from <project>/plugins during Play.\n"
            + "function OnCreate()\n"
            + "    Engine.log.info('SamplePlugin: create')\n"
            + "end\n"
            + "function OnUpdate(dt)\n"
            + "    local player = Engine.entity.find('Player')\n"
            + "    if player ~= nil then\n"
            + "        local rx, ry, rz = Engine.transform.get_rotation(player)\n"
            + "        Engine.transform.set_rotation(player, rx, ry + 15.0 * dt, rz)\n"
            + "    end\n"
            + "end\n"
            + "function OnDestroy()\n"
            + "    Engine.log.info('SamplePlugin: destroy')\n"
            + "end\n",
            new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
    }

    private static void WriteJson(string path, object value)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var json = JsonSerializer.Serialize(value, new JsonSerializerOptions
        {
            WriteIndented = true,
        });
        File.WriteAllText(path, json + Environment.NewLine,
            new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
    }

    private static void WriteSolidPng(
        string path, int width, int height,
        byte r, byte g, byte b, byte a)
    {
        var raw = new byte[(width * 4 + 1) * height];
        var offset = 0;
        for (var y = 0; y < height; y++)
        {
            raw[offset++] = 0; // filter: none
            for (var x = 0; x < width; x++)
            {
                raw[offset++] = r;
                raw[offset++] = g;
                raw[offset++] = b;
                raw[offset++] = a;
            }
        }
        byte[] compressed;
        using (var output = new MemoryStream())
        {
            using (var zlib = new ZLibStream(
                       output, CompressionLevel.Optimal, leaveOpen: true))
                zlib.Write(raw);
            compressed = output.ToArray();
        }

        using var png = new MemoryStream();
        png.Write([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A]);
        Span<byte> header = stackalloc byte[13];
        WriteBigEndian(header[0..4], (uint)width);
        WriteBigEndian(header[4..8], (uint)height);
        header[8] = 8;   // bit depth
        header[9] = 6;   // RGBA
        header[10] = 0;  // compression
        header[11] = 0;  // filter
        header[12] = 0;  // interlace
        WriteChunk(png, "IHDR", header.ToArray());
        WriteChunk(png, "IDAT", compressed);
        WriteChunk(png, "IEND", []);
        File.WriteAllBytes(path, png.ToArray());
    }

    private static void WriteChunk(Stream stream, string type, byte[] data)
    {
        Span<byte> length = stackalloc byte[4];
        WriteBigEndian(length, (uint)data.Length);
        stream.Write(length);
        var typeBytes = Encoding.ASCII.GetBytes(type);
        stream.Write(typeBytes);
        stream.Write(data);
        var crc = Crc32(typeBytes, data);
        Span<byte> crcBytes = stackalloc byte[4];
        WriteBigEndian(crcBytes, crc);
        stream.Write(crcBytes);
    }

    private static void WriteBigEndian(Span<byte> destination, uint value)
    {
        destination[0] = (byte)(value >> 24);
        destination[1] = (byte)(value >> 16);
        destination[2] = (byte)(value >> 8);
        destination[3] = (byte)value;
    }

    private static uint Crc32(byte[] first, byte[] second)
    {
        var crc = 0xFFFFFFFFu;
        foreach (var value in first)
            crc = CrcStep(crc, value);
        foreach (var value in second)
            crc = CrcStep(crc, value);
        return crc ^ 0xFFFFFFFFu;
    }

    private static uint CrcStep(uint crc, byte value)
    {
        crc ^= value;
        for (var bit = 0; bit < 8; bit++)
            crc = (crc & 1) != 0
                ? 0xEDB88320u ^ (crc >> 1)
                : crc >> 1;
        return crc;
    }
}
