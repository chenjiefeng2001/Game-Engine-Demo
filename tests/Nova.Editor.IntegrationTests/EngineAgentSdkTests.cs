using System.Numerics;
using System.Runtime.InteropServices;
using Nova.Editor.Services;
using Nova.Editor.Services.Collaboration;
using Nova.EngineAgent.Sdk;
using Nova.UI;
using Nova.UI.Core.Commands;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class EngineAgentSdkTests
{
    private sealed class CounterCommand : IUndoableCommand
    {
        private readonly int[] _value;
        private readonly int _delta;

        public CounterCommand(int[] value, int delta)
        {
            _value = value;
            _delta = delta;
        }

        public UiId Id => new("test.agent-sdk-counter");
        public string Label => $"Add {_delta}";
        public bool CanExecute() => true;
        public void Execute() => _value[0] += _delta;
        public void Undo() => _value[0] -= _delta;
    }

    private static void SetProperty(EngineAgentClient client,
        EngineAgentEntityHandle handle, string key, string value)
    {
        client.BatchSetProperties(new[]
        {
            new EngineAgentBatchProperty(handle, key, value)
        });
    }

    [TestMethod]
    public void Native_layout_and_abi_version_match_c_abi()
    {
        Assert.IsTrue(EngineAgentClient.TryResolveNative(out var path),
            EngineAgentNativeLocator.LastError);
        Assert.IsNotNull(path);
        Assert.IsTrue(File.Exists(path), path);
        Assert.AreEqual((1 << 16) | 10, EngineAgentClient.AbiVersion);

        Assert.AreEqual(80, Marshal.SizeOf<EngineAgentNative.CreateDesc>());
        Assert.AreEqual(336, Marshal.SizeOf<EngineAgentNative.ErrorInfo>());
        Assert.AreEqual(144, Marshal.SizeOf<EngineAgentNative.AuditEntry>());
        Assert.AreEqual(28, Marshal.SizeOf<EngineAgentNative.BudgetInfo>());
        Assert.AreEqual(72, Marshal.SizeOf<EngineAgentNative.SchemaInfo>());
        Assert.AreEqual(88, Marshal.SizeOf<EngineAgentNative.FieldInfo>());
        Assert.AreEqual(464, Marshal.SizeOf<EngineAgentNative.ActionInfo>());
        Assert.AreEqual(56, Marshal.SizeOf<EngineAgentNative.StepInfo>());
        Assert.AreEqual(24, Marshal.SizeOf<EngineAgentNative.BranchInfo>());
        Assert.AreEqual(40, Marshal.SizeOf<EngineAgentNative.DiffInfo>());
        Assert.AreEqual(36, Marshal.SizeOf<EngineAgentNative.TransformRaw>());
        Assert.AreEqual(100,
            Marshal.SizeOf<EngineAgentNative.BatchCreateDesc>());
        Assert.AreEqual(48,
            Marshal.SizeOf<EngineAgentNative.BatchTransformItem>());
        Assert.AreEqual(200,
            Marshal.SizeOf<EngineAgentNative.BatchPropertyItem>());
        Assert.AreEqual(12, Marshal.SizeOf<EngineAgentNative.InputEventDesc>());
        Assert.AreEqual(56, Marshal.SizeOf<EngineAgentNative.PieInfo>());
        Assert.AreEqual(12, Marshal.SizeOf<EngineAgentNative.Vec3Raw>());
        Assert.AreEqual(24, Marshal.SizeOf<EngineAgentNative.AabbRaw>());
        Assert.AreEqual(32,
            Marshal.SizeOf<EngineAgentNative.SpatialEntityRaw>());
        Assert.AreEqual(40,
            Marshal.SizeOf<EngineAgentNative.RaycastHitRaw>());
        Assert.AreEqual(16, Marshal.SizeOf<EngineAgentNative.AabbPairRaw>());
        Assert.AreEqual(32,
            Marshal.SizeOf<EngineAgentNative.AabbPenetrationRaw>());
        Assert.AreEqual(32,
            Marshal.SizeOf<EngineAgentNative.SpatialOcclusionRaw>());
        Assert.AreEqual(184,
            Marshal.SizeOf<EngineAgentNative.HealthEntityRaw>());
        Assert.AreEqual(264,
            Marshal.SizeOf<EngineAgentNative.HealthShaderErrorRaw>());
        Assert.AreEqual(400,
            Marshal.SizeOf<EngineAgentNative.HealthIssueDescRaw>());
        Assert.AreEqual(24,
            Marshal.SizeOf<EngineAgentNative.FrameSurfaceRaw>());
        Assert.AreEqual(136,
            Marshal.SizeOf<EngineAgentNative.FrameSourceRaw>());
        Assert.AreEqual(48,
            Marshal.SizeOf<EngineAgentNative.FrameChannelViewRaw>());
        Assert.AreEqual(288,
            Marshal.SizeOf<EngineAgentNative.FrameObservationRaw>());
    }

    [TestMethod]
    public void Frame_observer_provides_zero_copy_strided_views()
    {
        const int width = 8;
        const int height = 6;
        var color = new byte[width * height * 4];
        for (var i = 0; i < color.Length; ++i)
            color[i] = (byte)((i * 7 + 3) % 251);
        var depth = new float[width * height];
        for (var i = 0; i < depth.Length; ++i)
            depth[i] = i * 0.5f;
        var objectId = new uint[width * height];
        for (var i = 0; i < objectId.Length; ++i)
            objectId[i] = (uint)(i + 100);
        var normal = new float[width * height * 3];
        for (var i = 0; i < normal.Length; ++i)
            normal[i] = i * 0.25f;
        var velocity = new float[width * height * 2];
        for (var i = 0; i < velocity.Length; ++i)
            velocity[i] = i * 0.125f;

        using var source = new EngineAgentFrameSource(5, width, height,
            color: color, depth: depth, objectId: objectId, normal: normal,
            velocity: velocity);
        using var observer = new EngineAgentFrameObserver();
        Assert.AreEqual(0UL, observer.ObservedCount);

        using var full = observer.Observe(source);
        Assert.IsTrue(full.Complete);
        Assert.AreEqual(5UL, full.FrameId);
        Assert.AreEqual(width, full.FullWidth);
        Assert.AreEqual(height, full.FullHeight);
        Assert.AreEqual(EngineAgentFrameChannels.All,
            full.RequestedChannels);
        var fullColor = full.Color!;
        Assert.AreEqual(EngineAgentFrameChannels.Color, fullColor.Channel);
        Assert.AreEqual("color", fullColor.Name);
        Assert.AreEqual("uint8", fullColor.Dtype);
        Assert.AreEqual(4, fullColor.Components);
        Assert.AreEqual(4, fullColor.ElementBytes);
        Assert.AreEqual(width, fullColor.Width);
        Assert.AreEqual(height, fullColor.Height);
        Assert.AreEqual((ulong)(width * 4), fullColor.RowStrideBytes);
        Assert.AreEqual(4UL, fullColor.PixelStrideBytes);
        Assert.AreEqual((ulong)(width * height * 4), fullColor.ByteLength);

        using var observation = observer.Observe(source,
            EngineAgentFrameChannels.All, roiX: 1, roiY: 1, roiWidth: 4,
            roiHeight: 4, downsample: 2);
        Assert.IsTrue(observation.Complete);
        Assert.AreEqual(1, observation.RoiX);
        Assert.AreEqual(1, observation.RoiY);
        Assert.AreEqual(4, observation.RoiWidth);
        Assert.AreEqual(4, observation.RoiHeight);
        Assert.AreEqual(2u, observation.Downsample);

        var colorView = observation.Color!;
        Assert.AreEqual(2, colorView.Width);
        Assert.AreEqual(2, colorView.Height);
        Assert.AreEqual(64UL, colorView.RowStrideBytes);
        Assert.AreEqual(8UL, colorView.PixelStrideBytes);
        Assert.AreEqual(
            IntPtr.Add(fullColor.DataPointer, 1 * (width * 4) + 1 * 4),
            colorView.DataPointer);
        Assert.AreEqual(76UL, colorView.ByteLength);
        Assert.AreEqual(color[(1 * width + 1) * 4],
            colorView.ReadUInt8(0, 0, 0));
        Assert.AreEqual(color[(1 * width + 3) * 4],
            colorView.ReadUInt8(1, 0, 0));
        Assert.AreEqual(color[(3 * width + 1) * 4],
            colorView.ReadUInt8(0, 1, 0));
        var colorBytes = colorView.AsBytes();
        Assert.AreEqual(76, colorBytes.Length);
        color[(1 * width + 1) * 4] = 222;
        Assert.AreEqual((byte)222, colorView.ReadUInt8(0, 0, 0));
        Assert.AreEqual((byte)222, colorView.AsBytes()[0]);

        var depthView = observation.Depth!;
        Assert.AreEqual("float32", depthView.Dtype);
        Assert.AreEqual(
            IntPtr.Add(full.Depth!.DataPointer, (1 * width + 1) * 4),
            depthView.DataPointer);
        Assert.AreEqual(depth[1 * width + 1], depthView.ReadFloat32(0, 0));
        Assert.AreEqual(depth[1 * width + 3], depthView.ReadFloat32(1, 0));
        Assert.AreEqual(depth[3 * width + 1], depthView.ReadFloat32(0, 1));
        depth[1 * width + 1] = -12.5f;
        Assert.AreEqual(-12.5f, depthView.ReadFloat32(0, 0));
        Assert.AreEqual(normal[(1 * width + 1) * 3 + 1],
            observation.Normal!.ReadFloat32(0, 0, 1));
        Assert.AreEqual(objectId[1 * width + 1],
            observation.ObjectId!.ReadUInt32(0, 0));
        Assert.AreEqual("uint32", observation.ObjectId!.Dtype);
        Assert.AreEqual(velocity[(1 * width + 1) * 2],
            observation.Velocity!.ReadFloat32(0, 0, 0));
        Assert.AreEqual(2, observation.Velocity!.Components);
        Assert.AreEqual(2UL, observer.ObservedCount);

        observer.Reset();
        Assert.AreEqual(0UL, observer.ObservedCount);
        using var colorOnly = new EngineAgentFrameSource(2, width, height,
            color: color);
        using var lower = observer.Observe(colorOnly,
            EngineAgentFrameChannels.Color);
        Assert.AreEqual(EngineAgentFrameChannels.Color,
            lower.RequestedChannels);
        Assert.IsNotNull(lower.Color);
        Assert.IsNull(lower.Depth);
        using var stale = new EngineAgentFrameSource(1, width, height,
            color: color);
        var staleError = Assert.ThrowsException<EngineAgentException>(
            () => observer.Observe(stale, EngineAgentFrameChannels.Color));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            staleError.Code);

        using var frame3 = new EngineAgentFrameSource(3, width, height,
            color: color);
        var missingError = Assert.ThrowsException<EngineAgentException>(
            () => observer.Observe(frame3, EngineAgentFrameChannels.All));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            missingError.Code);
        var downsampleError = Assert.ThrowsException<EngineAgentException>(
            () => observer.Observe(frame3, EngineAgentFrameChannels.Color,
                downsample: 0));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            downsampleError.Code);
        var roiError = Assert.ThrowsException<EngineAgentException>(
            () => observer.Observe(frame3, EngineAgentFrameChannels.Color,
                roiX: width - 1, roiWidth: 4, roiHeight: 2));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument, roiError.Code);
        var invalidSource = Assert.ThrowsException<EngineAgentException>(() =>
            new EngineAgentFrameSource(1, width, height,
                color: new byte[width * height * 4 - 1]));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            invalidSource.Code);

        source.Dispose();
        Assert.ThrowsException<ObjectDisposedException>(
            () => colorView.ReadUInt8(0, 0));
        Assert.ThrowsException<ObjectDisposedException>(
            () => observer.Observe(source));
        observer.Dispose();
        Assert.ThrowsException<ObjectDisposedException>(
            () => observer.Observe(frame3, EngineAgentFrameChannels.Color));
    }

    [TestMethod]
    public void Oracles_spatial_and_health_queries_match_c_abi()
    {
        var rayEntities = new[]
        {
            new EngineAgentSpatialEntity(10,
                new EngineAgentAabb(new Vector3(-0.5f, -1, -1),
                    new Vector3(0.5f, 1, 1))),
            new EngineAgentSpatialEntity(5,
                new EngineAgentAabb(new Vector3(-2, -1, -1),
                    new Vector3(-1.5f, 1, 1))),
            new EngineAgentSpatialEntity(7,
                new EngineAgentAabb(new Vector3(-2, 5, -1),
                    new Vector3(2, 6, 1)))
        };
        var hits = EngineAgentSpatialOracle.Raycast(
            new Vector3(-5, 0, 0), new Vector3(1, 0, 0), rayEntities,
            100.0f);
        Assert.AreEqual(2, hits.Length);
        Assert.AreEqual(5UL, hits[0].Id);
        Assert.AreEqual(3.0f, hits[0].Distance, 1e-5f);
        Assert.AreEqual(10UL, hits[1].Id);
        Assert.AreEqual(4.5f, hits[1].Distance, 1e-5f);
        Assert.AreEqual(-0.5f, hits[1].Point.X, 1e-5f);
        Assert.AreEqual(-1.0f, hits[1].Normal.X, 1e-5f);

        var overlaps = new[]
        {
            new EngineAgentSpatialEntity(1,
                new EngineAgentAabb(new Vector3(0, 0, 0),
                    new Vector3(2, 2, 2))),
            new EngineAgentSpatialEntity(2,
                new EngineAgentAabb(new Vector3(1, 1, 1),
                    new Vector3(3, 3, 3))),
            new EngineAgentSpatialEntity(3,
                new EngineAgentAabb(new Vector3(5, 5, 5),
                    new Vector3(6, 6, 6)))
        };
        var pairs = EngineAgentSpatialOracle.FindAabbOverlaps(overlaps);
        Assert.AreEqual(1, pairs.Length);
        Assert.AreEqual(new EngineAgentAabbPair(1, 2), pairs[0]);
        var penetrations =
            EngineAgentSpatialOracle.FindAabbPenetrations(overlaps);
        Assert.AreEqual(1, penetrations.Length);
        Assert.AreEqual(1.0f, penetrations[0].Depth, 1e-5f);
        Assert.AreEqual(1.0f, penetrations[0].Normal.X, 1e-5f);

        var support = new[]
        {
            new EngineAgentSpatialEntity(1,
                new EngineAgentAabb(new Vector3(0, 0, 0),
                    new Vector3(1, 1, 1))),
            new EngineAgentSpatialEntity(2,
                new EngineAgentAabb(new Vector3(3, 2, 0),
                    new Vector3(4, 3, 1))),
            new EngineAgentSpatialEntity(3,
                new EngineAgentAabb(new Vector3(0.5f, 1, 0),
                    new Vector3(1.5f, 2, 1))),
            new EngineAgentSpatialEntity(4,
                new EngineAgentAabb(new Vector3(2, 2, 0),
                    new Vector3(3, 3, 1)))
        };
        var floating =
            EngineAgentSpatialOracle.FindFloatingEntities(support, 0.0f,
                0.01f);
        CollectionAssert.AreEqual(new ulong[] { 2, 4 }, floating);
        Assert.IsFalse(EngineAgentSpatialOracle.IsSupported(
            support[1].Bounds, 2, support, 0.0f, 0.01f));
        Assert.IsTrue(EngineAgentSpatialOracle.IsSupported(
            support[2].Bounds, 3, support, 0.0f, 0.01f));
        var invalidSupported = Assert.ThrowsException<EngineAgentException>(
            () => EngineAgentSpatialOracle.IsSupported(
                support[2].Bounds, 3, support, 0.0f, -1.0f));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            invalidSupported.Code);

        Assert.AreEqual(EngineAgentRelativeRelation.Inside,
            EngineAgentSpatialOracle.ClassifyRelation(
                new EngineAgentAabb(new Vector3(2, 2, 2),
                    new Vector3(4, 4, 4)),
                new EngineAgentAabb(new Vector3(0, 0, 0),
                    new Vector3(10, 10, 10)),
                new Vector3(0, 0, 1)));
        Assert.AreEqual(EngineAgentRelativeRelation.InFront,
            EngineAgentSpatialOracle.ClassifyRelation(
                new EngineAgentAabb(new Vector3(5, 0, 0),
                    new Vector3(6, 1, 1)),
                new EngineAgentAabb(new Vector3(0, 0, 0),
                    new Vector3(1, 1, 1)),
                new Vector3(1, 0, 0)));

        var frustumEntities = new[]
        {
            new EngineAgentSpatialEntity(7,
                new EngineAgentAabb(new Vector3(-0.2f, -0.2f, -0.2f),
                    new Vector3(0.2f, 0.2f, 0.2f))),
            new EngineAgentSpatialEntity(3,
                new EngineAgentAabb(new Vector3(-0.8f, -0.8f, -0.8f),
                    new Vector3(-0.4f, -0.4f, -0.4f))),
            new EngineAgentSpatialEntity(9,
                new EngineAgentAabb(new Vector3(4, 4, 4),
                    new Vector3(5, 5, 5)))
        };
        var identity = new float[16]
        {
            1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1
        };
        CollectionAssert.AreEqual(new ulong[] { 3, 7 },
            EngineAgentSpatialOracle.FindAabbsInFrustum(
                frustumEntities, identity));
        var nanMatrix = new float[16];
        nanMatrix[0] = float.NaN;
        var invalidFrustum = Assert.ThrowsException<EngineAgentException>(
            () => EngineAgentSpatialOracle.FindAabbsInFrustum(
                frustumEntities, nanMatrix));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            invalidFrustum.Code);

        var occluders = new[]
        {
            new EngineAgentSpatialEntity(4,
                new EngineAgentAabb(new Vector3(0, -1, -1),
                    new Vector3(1, 1, 1))),
            new EngineAgentSpatialEntity(2,
                new EngineAgentAabb(new Vector3(-9, -0.5f, -0.5f),
                    new Vector3(-8.5f, 0.5f, 0.5f)))
        };
        var occlusion = EngineAgentSpatialOracle.QueryOcclusion(
            new Vector3(-10, 0, 0),
            new EngineAgentAabb(new Vector3(4, -1, -1),
                new Vector3(6, 1, 1)),
            occluders);
        Assert.IsTrue(occlusion.Occluded);
        Assert.AreEqual(2UL, occlusion.OccluderId);
        Assert.IsTrue(occlusion.Distance > 0.0f);

        var clean = new EngineAgentHealthEntity
        {
            EntityId = 5,
            Name = "Clean",
            Scale = Vector3.One
        };
        var broken = new EngineAgentHealthEntity
        {
            EntityId = 2,
            Name = "Broken",
            Scale = new Vector3(float.NaN, 1.0f, 1.0f),
            MissingAssetRefs = 2,
            BrokenAssetRefs = 1,
            ZeroWeightVertices = 3,
            NonNormalizedWeightVertices = 4,
            UvOverlapCount = 5,
            UvMaxStretch = 6.0f,
            FlippedNormals = 7,
            NonManifoldEdges = 8
        };
        var huge = new EngineAgentHealthEntity
        {
            EntityId = 9,
            Name = "Huge",
            Scale = new Vector3(1000.0f, 1.0f, 1.0f)
        };
        var tiny = new EngineAgentHealthEntity
        {
            EntityId = 10,
            Name = "Tiny",
            Scale = new Vector3(0.0001f, 1.0f, 1.0f)
        };
        Assert.AreEqual(0,
            EngineAgentHealthOracle.CollectIssues(new[] { clean }).Length);
        var issues = EngineAgentHealthOracle.CollectIssues(
            new[] { clean, broken, huge, tiny },
            new[]
            {
                new EngineAgentHealthShaderError
                {
                    NodeId = 7, Message = "undeclared identifier"
                },
                new EngineAgentHealthShaderError
                {
                    NodeId = 3, Message = "type mismatch"
                }
            });
        Assert.AreEqual(13, issues.Length);
        Assert.AreEqual(0UL, issues[0].EntityId);
        Assert.AreEqual(EngineAgentHealthIssueCode.ShaderCompileError,
            issues[0].Code);
        Assert.AreEqual("type mismatch", issues[0].Detail);
        var invalidScale = issues.Single(issue =>
            issue.EntityId == 2 &&
            issue.Code == EngineAgentHealthIssueCode.InvalidScale);
        Assert.AreEqual(EngineAgentHealthSeverity.Error,
            invalidScale.Severity);
        Assert.AreEqual("reset_entity_scale",
            invalidScale.SuggestedActionId);
        var missing = issues.Single(issue =>
            issue.EntityId == 2 &&
            issue.Code == EngineAgentHealthIssueCode.MissingAssetGuid);
        Assert.AreEqual(EngineAgentHealthSeverity.Warning,
            missing.Severity);
        Assert.AreEqual("relink_missing_assets", missing.SuggestedActionId);

        var emptyMessage = Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentHealthOracle.CollectIssues(
                new[] { clean },
                new[]
                {
                    new EngineAgentHealthShaderError
                    {
                        NodeId = 1, Message = ""
                    }
                }));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            emptyMessage.Code);
        var longName = Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentHealthOracle.CollectIssues(new[]
            {
                new EngineAgentHealthEntity
                {
                    EntityId = 1,
                    Name = new string('a', 128)
                }
            }));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            longName.Code);
        var invalidThreshold = Assert.ThrowsException<EngineAgentException>(
            () => EngineAgentHealthOracle.CollectIssues(
                new[] { clean }, scaleMin: 0.0f));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            invalidThreshold.Code);
    }

    [TestMethod]
    public void Client_entities_batch_branch_trace_and_preemption()
    {
        var invalidActor = Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentClient.Create(new EngineAgentOptions { ActorTag = "" }));
        Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
            invalidActor.Code);
        Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentClient.Create(new EngineAgentOptions
            {
                ActorTag = new string('a', 64)
            }));
        Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentClient.Create(new EngineAgentOptions
            {
                PermissionMask = 0x80000000u
            }));
        Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentClient.Create(new EngineAgentOptions
            {
                MaxEntitiesPerTransaction = 0
            }));

        Assert.IsFalse(EngineAgentEntityHandle.Invalid.IsValid);
        Assert.IsTrue(new EngineAgentAssetHandle(7).IsValid);
        Assert.IsTrue(new EngineAgentNodeHandle(7).IsValid);
        Assert.IsTrue(new EngineAgentBoneHandle(7).IsValid);
        Assert.IsTrue(new EngineAgentTrackHandle(7).IsValid);
        Assert.AreNotEqual(new EngineAgentEntityHandle(1),
            new EngineAgentEntityHandle(2));

        var root = Path.Combine(Path.GetTempPath(),
            $"nova-engine-agent-sdk-{Guid.NewGuid():N}");
        Directory.CreateDirectory(Path.Combine(root, "assets"));
        try
        {
            using var client = EngineAgentClient.Create(new EngineAgentOptions
            {
                PermissionMask = EngineAgentPermissions.All,
                ActorTag = "agent:sdk-dotnet"
            });
            Assert.IsFalse(client.IsDisposed);
            Assert.AreEqual("agent:sdk-dotnet", client.ActorTag);
            Assert.AreEqual(EngineAgentPermissions.All,
                client.PermissionMask);
            Assert.IsTrue(client.HasPermission(EngineAgentPermissions.FileIo));

            var hero = client.CreateEntity("Hero");
            Assert.IsTrue(hero.IsValid);
            Assert.IsTrue(client.IsEntityHandleValid(hero));
            Assert.AreEqual(1, client.EntityCount);
            var temp = client.CreateEntity("Temp");
            client.DestroyEntity(temp);
            Assert.IsFalse(client.IsEntityHandleValid(temp));
            var staleError = Assert.ThrowsException<EngineAgentException>(
                () => client.DestroyEntity(temp));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidHandle, staleError.Code);
            Assert.IsTrue(client.AuditCount > 0);
            var audit = client.GetAuditEntry(0);
            Assert.AreEqual("agent:sdk-dotnet", audit.ActorTag);
            Assert.IsFalse(string.IsNullOrEmpty(audit.Action));

            Assert.IsTrue(client.SchemaCount > 0);
            var schema = client.GetSchema(0);
            Assert.IsFalse(string.IsNullOrEmpty(schema.Name));
            Assert.IsTrue(schema.FieldCount > 0);
            var field = client.GetSchemaField(0, 0);
            Assert.IsFalse(string.IsNullOrEmpty(field.Name));
            Assert.IsTrue(client.ActionCount > 0);
            var action = client.GetAction(0);
            Assert.IsFalse(string.IsNullOrEmpty(action.Name));
            Assert.IsFalse(string.IsNullOrEmpty(action.Description));

            client.SetProjectRoot(root);
            var resolved = client.ValidatePath("assets/ok.txt");
            Assert.IsTrue(Path.IsPathRooted(resolved), resolved);
            var escape = Assert.ThrowsException<EngineAgentException>(
                () => client.ValidatePath("../escape.txt"));
            Assert.AreEqual(EngineAgentErrorCodes.PathRejected, escape.Code);

            client.BeginTransaction();
            client.RecordEntityModifications(1);
            var budget = client.BudgetInfo;
            Assert.IsTrue(budget.TransactionActive);
            Assert.AreEqual(1u, budget.ModifiedEntities);
            client.CommitTransaction();
            Assert.IsFalse(client.BudgetInfo.TransactionActive);

            var created = client.BatchCreateEntities(new[]
            {
                new EngineAgentBatchCreate("BatchA",
                    EngineAgentTransform.At(1, 2, 3)),
                new EngineAgentBatchCreate("BatchB",
                    EngineAgentTransform.At(4, 5, 6))
            });
            Assert.AreEqual(2, created.Length);
            var batchA = created[0];
            var batchB = created[1];
            Assert.IsTrue(batchA.IsValid && batchB.IsValid);
            Assert.AreEqual(3, client.EntityCount);
            var transformA = client.GetEntityTransform(batchA);
            Assert.AreEqual(new Vector3(1, 2, 3), transformA.Position);
            Assert.AreEqual(Vector3.One, transformA.Scale);

            client.BatchSetTransforms(new[]
            {
                new EngineAgentBatchTransform(batchA,
                    EngineAgentTransform.At(7, 1, 1)),
                new EngineAgentBatchTransform(batchB,
                    EngineAgentTransform.At(8, 1, 1))
            });
            Assert.AreEqual(new Vector3(7, 1, 1),
                client.GetEntityTransform(batchA).Position);
            client.BatchSetProperties(new[]
            {
                new EngineAgentBatchProperty(batchA, "hp", "100"),
                new EngineAgentBatchProperty(batchB, "hp", "200")
            });
            Assert.AreEqual("100", client.GetEntityProperty(batchA, "hp"));
            var missing = Assert.ThrowsException<EngineAgentException>(
                () => client.GetEntityProperty(batchA, "missing"));
            Assert.AreEqual(EngineAgentErrorCodes.NotFound, missing.Code);

            client.BatchAlignEntities(new[] { batchA, batchB }, 0, 9.0f);
            Assert.AreEqual(9f, client.GetEntityTransform(batchA).Position.X);
            Assert.AreEqual(9f, client.GetEntityTransform(batchB).Position.X);
            client.BatchScatterEntities(new[] { batchA, batchB },
                Vector3.Zero, new Vector3(2, 3, 4), 2);
            var scatteredA = client.GetEntityTransform(batchA).Position;
            var scatteredB = client.GetEntityTransform(batchB).Position;
            Assert.AreEqual(new Vector3(0, 0, 0), scatteredA);
            Assert.AreEqual(new Vector3(2, 0, 0), scatteredB);
            var emptyBatch = Assert.ThrowsException<EngineAgentException>(() =>
                client.BatchSetProperties(
                    Array.Empty<EngineAgentBatchProperty>()));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                emptyBatch.Code);
            var oversized = Enumerable.Repeat(batchA, 100001).ToList();
            var oversizedBatch = Assert.ThrowsException<EngineAgentException>(
                () => client.BatchAlignEntities(oversized, 0, 0.0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                oversizedBatch.Code);

            var propertySet = new[]
            {
                new EngineAgentBatchProperty(batchA, "hp", "outer")
            };
            Assert.IsTrue(propertySet.Length == 1);
            var outer = client.BeginBranch();
            using (outer)
            {
                Assert.IsTrue(outer.IsActive);
                SetProperty(client, batchA, "hp", "outer");
                using (var inner = client.BeginBranch())
                {
                    SetProperty(client, batchA, "hp", "inner");
                    Assert.AreEqual("inner",
                        client.GetEntityProperty(batchA, "hp"));
                }
                Assert.AreEqual("outer",
                    client.GetEntityProperty(batchA, "hp"));
                outer.Commit();
                Assert.IsFalse(outer.IsActive);
            }
            Assert.AreEqual("outer", client.GetEntityProperty(batchA, "hp"));
            var doubleCommit = Assert.ThrowsException<EngineAgentException>(
                () => outer.Commit());
            Assert.AreEqual(EngineAgentErrorCodes.InvalidState,
                doubleCommit.Code);
            var rollbackScope = client.BeginBranch();
            SetProperty(client, batchA, "hp", "rolled-back");
            Assert.AreEqual("rolled-back",
                client.GetEntityProperty(batchA, "hp"));
            rollbackScope.Dispose();
            Assert.IsFalse(rollbackScope.IsActive);
            Assert.AreEqual("outer", client.GetEntityProperty(batchA, "hp"));
            var explicitScope = client.BeginBranch();
            SetProperty(client, batchA, "hp", "explicit");
            explicitScope.Rollback();
            Assert.AreEqual("outer", client.GetEntityProperty(batchA, "hp"));
            var doubleRollback = Assert.ThrowsException<EngineAgentException>(
                () => explicitScope.Rollback());
            Assert.AreEqual(EngineAgentErrorCodes.InvalidState,
                doubleRollback.Code);

            client.ConfigureStepper(42UL, 0.01f);
            client.StepFrames(2);
            var step = client.StepperInfo;
            Assert.IsTrue(step.Configured);
            Assert.AreEqual(42UL, step.Seed);
            Assert.AreEqual(2UL, step.FrameIndex);
            Assert.AreNotEqual(0UL, step.StateHash);
            Assert.AreEqual(0.02, step.ElapsedSeconds, 1e-3);
            Assert.IsTrue(client.TraceCount > 0);
            var trace = client.ExportTraceJsonl();
            Assert.IsFalse(string.IsNullOrEmpty(trace));
            Assert.AreEqual(step.StateHash,
                EngineAgentClient.ReplayStepperTraceJsonl(trace));
            var replayError = Assert.ThrowsException<EngineAgentException>(
                () => EngineAgentClient.ReplayStepperTraceJsonl("not jsonl"));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                replayError.Code);

            client.PiePlay();
            Assert.AreEqual(EngineAgentPieState.Playing, client.PieInfo.State);
            client.PieInjectInput(new[]
            {
                new EngineAgentInputEvent(1, 1.0f, 0, 0)
            });
            Assert.AreEqual(1UL, client.PieInfo.InputPending);
            client.PieStop();
            Assert.AreEqual(EngineAgentPieState.Stopped, client.PieInfo.State);
            var oversizedInput = Enumerable.Repeat(
                new EngineAgentInputEvent(1, 1.0f, 0, 0), 4097).ToList();
            var inputError = Assert.ThrowsException<EngineAgentException>(
                () => client.PieInjectInput(oversizedInput));
            Assert.AreEqual(EngineAgentErrorCodes.BudgetExceeded,
                inputError.Code);

            client.ClearDiffSummary();
            client.RecordPassTiming("opaque", false, 1.5);
            var diff = client.DiffInfo;
            Assert.AreEqual(1u, diff.PassCount);

            client.NotifyHumanInput();
            Assert.IsTrue(client.IsPreempted);
            var blocked = Assert.ThrowsException<EngineAgentException>(
                () => client.CreateEntity("Blocked"));
            Assert.AreEqual(EngineAgentErrorCodes.Preempted, blocked.Code);
            var blockedBranch = Assert.ThrowsException<EngineAgentException>(
                () => client.BeginBranch());
            Assert.AreEqual(EngineAgentErrorCodes.Preempted,
                blockedBranch.Code);
            client.ClearPreemption();
            Assert.IsFalse(client.IsPreempted);
            Assert.IsTrue(client.CreateEntity("AfterClear").IsValid);

            client.Dispose();
            Assert.IsTrue(client.IsDisposed);
            Assert.ThrowsException<ObjectDisposedException>(() =>
            {
                _ = client.EntityCount;
            });
        }
        finally
        {
            try { Directory.Delete(root, recursive: true); }
            catch { /* best effort */ }
        }
    }

    [TestMethod]
    public void Preemption_sink_bridges_coordinator_to_native_client()
    {
        var history = new CommandHistory();
        using var client = EngineAgentClient.Create(new EngineAgentOptions
        {
            PermissionMask = EngineAgentPermissions.All,
            ActorTag = "agent:sink" // matches AgentCoPilotCoordinator("sink")
        });
        var sink = new EngineAgentPreemptionSink(client);
        Assert.AreSame(client, sink.Client);
        var coordinator = new AgentCoPilotCoordinator(history, "sink", sink);
        Assert.AreEqual(coordinator.ActorTag, client.ActorTag);

        var value = new[] { 0 };
        var command = new CounterCommand(value, 5);
        coordinator.NotifyTyping("position.x");
        Assert.IsTrue(coordinator.IsPreempted);
        Assert.IsTrue(client.IsPreempted);
        var blocked = Assert.ThrowsException<EngineAgentException>(
            () => client.CreateEntity("Blocked"));
        Assert.AreEqual(EngineAgentErrorCodes.Preempted, blocked.Code);
        Assert.IsFalse(coordinator.ExecuteAgentCommand(command).Success);
        Assert.AreEqual(0, value[0]);

        coordinator.ClearPreemption();
        Assert.IsFalse(coordinator.IsPreempted);
        Assert.IsFalse(client.IsPreempted);
        Assert.IsTrue(coordinator.ExecuteAgentCommand(command).Success);
        Assert.AreEqual(5, value[0]);

        using (coordinator.BeginGizmoDrag())
        {
            Assert.IsTrue(coordinator.IsPreempted);
            Assert.IsTrue(client.IsPreempted);
            Assert.IsFalse(coordinator.ExecuteAgentCommand(
                new CounterCommand(value, 2)).Success);
        }
        Assert.IsFalse(coordinator.IsPreempted);
        Assert.IsFalse(client.IsPreempted);
        Assert.AreEqual(5, value[0]);

        sink.PreemptedByUser("agent:sink", "direct");
        Assert.IsTrue(client.IsPreempted);
        sink.PreemptionCleared("agent:sink");
        Assert.IsFalse(client.IsPreempted);
    }
}
