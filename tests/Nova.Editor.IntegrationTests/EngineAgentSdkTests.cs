using System.Collections.Concurrent;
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
        Assert.AreEqual((1 << 16) | 11, EngineAgentClient.AbiVersion);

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
        Assert.AreEqual(20,
            Marshal.SizeOf<EngineAgentNative.UvMetricsRaw>());
        Assert.AreEqual(336,
            Marshal.SizeOf<EngineAgentNative.MaterialIssueRaw>());
        Assert.AreEqual(52,
            Marshal.SizeOf<EngineAgentNative.AnimationPoseRaw>());
        Assert.AreEqual(56,
            Marshal.SizeOf<EngineAgentNative.SculptBrushRaw>());
        Assert.AreEqual(32,
            Marshal.SizeOf<EngineAgentNative.SculptVertexRaw>());
        Assert.AreEqual(56,
            Marshal.SizeOf<EngineAgentNative.DomainMeshStatsRaw>());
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
    public void Domain_adapters_expose_core_workflows_and_fail_closed()
    {
        var quadPositions = new[]
        {
            new Vector3(0, 0, 0),
            new Vector3(1, 0, 0),
            new Vector3(1, 1, 0),
            new Vector3(0, 1, 0)
        };
        var quadIndices = new[] { 0, 1, 2, 2, 3, 0 };

        // UV adapter
        using (var uv = new EngineAgentUvAdapter(quadPositions, quadIndices))
        {
            var before = uv.Analyze();
            Assert.AreEqual(2u, before.DegenerateFaces);
            Assert.AreEqual(0u, before.OverlappingFaces);
            Assert.AreEqual(2.0f, before.MaxAreaDistortion, 1e-5f);
            Assert.AreEqual(180.0f, before.MaxAngleDistortionDegrees, 1e-4f);
            var failed = Assert.ThrowsException<EngineAgentException>(
                () => uv.Repair(EngineAgentUvProjection.PlanarX));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                failed.Code);
            var repaired = uv.Repair(EngineAgentUvProjection.PlanarZ);
            Assert.AreEqual(0u, repaired.DegenerateFaces);
            Assert.AreEqual(0u, repaired.OverlappingFaces);
            Assert.IsTrue(repaired.MaxAreaDistortion <= 1.0f);
            Assert.AreEqual(0.0f, repaired.MaxAngleDistortionDegrees, 1e-4f);
            Assert.AreEqual(0.0f, repaired.MaxOverlapFraction, 1e-6f);
            var uvs = uv.GetUvs();
            Assert.AreEqual(4, uvs.Length);
            Assert.IsTrue(uvs[0].X is >= 0.0f and <= 1.0f);
            Assert.IsTrue(uvs[0].Y is >= 0.0f and <= 1.0f);
            var badIndex = Assert.ThrowsException<EngineAgentException>(
                () => new EngineAgentUvAdapter(quadPositions,
                    new[] { 0, 1, 9 }));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badIndex.Code);
            var nanPositions = new[]
            {
                new Vector3(float.NaN, 0, 0),
                new Vector3(1, 0, 0),
                new Vector3(1, 1, 0),
                new Vector3(0, 1, 0)
            };
            Assert.ThrowsException<EngineAgentException>(
                () => new EngineAgentUvAdapter(nanPositions, quadIndices));
            var badUvLength = Assert.ThrowsException<EngineAgentException>(
                () => new EngineAgentUvAdapter(quadPositions, quadIndices,
                    new[] { Vector2.Zero }));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badUvLength.Code);
            uv.Dispose();
            Assert.IsTrue(uv.IsDisposed);
            Assert.ThrowsException<ObjectDisposedException>(() => uv.Analyze());
        }

        // Material graph adapter
        using (var material = new EngineAgentMaterialGraphAdapter())
        {
            var empty = material.Compile();
            Assert.IsFalse(empty.Compiled);
            Assert.AreEqual(string.Empty, empty.Glsl);
            Assert.IsTrue(empty.Issues.Any(issue =>
                issue.Code == "compile.output.missing" &&
                issue.Severity == 1u &&
                !string.IsNullOrEmpty(issue.Message)));
            var repaired = material.AutoRepairCompile();
            Assert.IsTrue(repaired.Compiled);
            Assert.IsTrue(repaired.Glsl.Contains("MaterialGraphSurface"));
            var badKind = Assert.ThrowsException<EngineAgentException>(
                () => material.AddNode("NoSuchKind", 0, 0, "x"));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badKind.Code);
            var badIterations = Assert.ThrowsException<EngineAgentException>(
                () => material.AutoRepairCompile(0));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badIterations.Code);
        }
        using (var material = new EngineAgentMaterialGraphAdapter())
        {
            var colorId = material.AddNode("Color", -200, 0, "Tint");
            var outputId = material.AddNode("Output", 0, 0, "Main");
            var duplicate = Assert.ThrowsException<EngineAgentException>(
                () => material.AddNode("Output", 0, 0, "Dup"));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                duplicate.Code);
            var linkId = material.AddLink(colorId, 0, outputId, 0);
            Assert.AreNotEqual(0u, linkId);
            var badLink = Assert.ThrowsException<EngineAgentException>(
                () => material.AddLink(colorId, 0, 999, 0));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badLink.Code);
            material.SetNodeValues(colorId, new Vector4(0, 1, 0, 1));
            var compiled = material.Compile();
            Assert.IsTrue(compiled.Compiled);
            Assert.AreEqual(0, compiled.Issues.Count);
            Assert.IsTrue(compiled.Glsl.Contains("MaterialGraphSurface"));
            var nanValues = Assert.ThrowsException<EngineAgentException>(
                () => material.SetNodeValues(colorId, float.NaN, 0, 0, 1));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                nanValues.Code);
            var textureId = material.AddNode("TextureSample", -400, 0, "Tex");
            material.SetTexturePath(textureId, "textures/grid.png");
            material.SetTexturePath(textureId, string.Empty);
            var badPathNode = Assert.ThrowsException<EngineAgentException>(
                () => material.SetTexturePath(999, "textures/grid.png"));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badPathNode.Code);
            material.Dispose();
            Assert.ThrowsException<ObjectDisposedException>(
                () => material.Compile());
        }

        // Animation adapter
        using (var animation = new EngineAgentAnimationAdapter())
        {
            var track = animation.AddTrack("Position",
                EngineAgentAnimationPropertyType.Vec3, "Hero", "position");
            Assert.AreNotEqual(0u, track);
            Assert.AreNotEqual(0u,
                animation.AddKeyframe(track, 0.0f, 0f, 0f, 0f));
            Assert.AreNotEqual(0u,
                animation.AddKeyframe(track, 1.0f, 2f, 0f, 0f));
            var pose = animation.SamplePose("Hero", 0.5f);
            Assert.IsTrue(pose.HasPosition);
            Assert.IsFalse(pose.HasRotation);
            Assert.IsFalse(pose.HasScale);
            Assert.AreEqual(1.0f, pose.Position.X, 1e-5f);
            Assert.AreEqual(0.0f, pose.Position.Y, 1e-6f);
            Assert.AreEqual(2.0f,
                animation.SamplePose("Hero", 1.0f).Position.X, 1e-5f);
            animation.Retime(2.0f, 0.0f);
            Assert.AreEqual(1.0f,
                animation.SamplePose("Hero", 1.0f).Position.X, 1e-5f);
            Assert.AreEqual(2.0f,
                animation.SamplePose("Hero", 2.0f).Position.X, 1e-5f);
            var missing = Assert.ThrowsException<EngineAgentException>(
                () => animation.SamplePose("Missing", 0.5f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                missing.Code);
            var badType = Assert.ThrowsException<EngineAgentException>(
                () => animation.AddTrack("Bad",
                    (EngineAgentAnimationPropertyType)9, "Hero", "x"));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badType.Code);
            var negativeTime = Assert.ThrowsException<EngineAgentException>(
                () => animation.AddKeyframe(track, -1.0f, 0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                negativeTime.Code);
            var nanKey = Assert.ThrowsException<EngineAgentException>(
                () => animation.AddKeyframe(track, 1.0f, float.NaN, 0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                nanKey.Code);
            var badRetime = Assert.ThrowsException<EngineAgentException>(
                () => animation.Retime(0.0f, 0.0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badRetime.Code);
            animation.Dispose();
            Assert.ThrowsException<ObjectDisposedException>(
                () => animation.SamplePose("Hero", 0f));
        }

        // Rig adapter
        using (var rig = new EngineAgentRigAdapter())
        {
            var root = rig.AddBone("Root");
            var child = rig.AddBone("Child", root, new Vector3(2, 0, 0));
            var badParent = Assert.ThrowsException<EngineAgentException>(
                () => rig.AddBone("Orphan", 999));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badParent.Code);
            rig.SetVertexPositions(new[]
            {
                new Vector3(-1, 0, 0), new Vector3(1, 0, 0)
            });
            rig.AutoBind(4);
            var bind = rig.DeformVertices();
            Assert.AreEqual(2, bind.Length);
            Assert.AreEqual(-1.0f, bind[0].X, 1e-5f);
            Assert.AreEqual(1.0f, bind[1].X, 1e-5f);
            rig.SetBoneLocalPose(child, new Vector3(5, 0, 0), Vector3.Zero);
            var posed = rig.DeformVertices();
            Assert.IsTrue(posed[1].X > 2.0f);
            Assert.AreEqual(-0.25f, posed[0].X, 0.05f);
            rig.ResetPoseToBind();
            Assert.AreEqual(1.0f, rig.DeformVertices()[1].X, 1e-5f);
            var badBone = Assert.ThrowsException<EngineAgentException>(
                () => rig.SetBoneLocalPose(999, Vector3.Zero, Vector3.Zero));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badBone.Code);
            var badInfluence = Assert.ThrowsException<EngineAgentException>(
                () => rig.AutoBind(5));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badInfluence.Code);
            var badPositions = Assert.ThrowsException<EngineAgentException>(
                () => rig.SetVertexPositions(
                    new[] { new Vector3(float.NaN, 0, 0) }));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badPositions.Code);
            rig.Dispose();
            Assert.ThrowsException<ObjectDisposedException>(
                () => rig.DeformVertices());
        }

        // Sculpt adapter
        using (var sculpt = new EngineAgentSculptAdapter(quadPositions,
            quadIndices, "Relief"))
        {
            var counts = sculpt.GetCounts();
            Assert.AreEqual(4u, counts.VertexCount);
            Assert.AreEqual(2u, counts.TriangleCount);
            sculpt.SetLocked(new[] { 0 }, true);
            var badLock = Assert.ThrowsException<EngineAgentException>(
                () => sculpt.SetLocked(new[] { 99 }));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badLock.Code);
            sculpt.ApplyBrush(new EngineAgentSculptBrush(
                EngineAgentSculptBrushType.Draw, Vector3.Zero, 1.5f, 0.2f)
            {
                Falloff = 1.0f
            });
            var vertices = sculpt.ExportVertices();
            Assert.AreEqual(4, vertices.Length);
            Assert.IsTrue(vertices[0].Locked);
            Assert.AreEqual(0.0f, vertices[0].Position.Y, 1e-6f);
            Assert.IsTrue(vertices[1].Position.Y > 0.0f);
            sculpt.PaintMask(Vector3.Zero, 2.0f, 0.5f);
            Assert.IsTrue(sculpt.ExportVertices()[1].Mask > 0.0f);
            var badBrush = Assert.ThrowsException<EngineAgentException>(
                () => sculpt.ApplyBrush(new EngineAgentSculptBrush(
                    (EngineAgentSculptBrushType)99, Vector3.Zero, 1.0f,
                    0.1f)));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badBrush.Code);
            var badMask = Assert.ThrowsException<EngineAgentException>(
                () => sculpt.PaintMask(Vector3.Zero, 0.0f, 0.5f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badMask.Code);
            sculpt.Subdivide(1);
            Assert.AreEqual(8u, sculpt.GetCounts().TriangleCount);
            var subdivideTooMuch =
                Assert.ThrowsException<EngineAgentException>(
                    () => sculpt.Subdivide(4));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                subdivideTooMuch.Code);
            Assert.AreEqual(8u, sculpt.GetCounts().TriangleCount);
            Assert.AreEqual(24, sculpt.ExportIndices().Length);
            using var half = new EngineAgentSculptAdapter(new[]
            {
                new Vector3(1, 0, 0), new Vector3(2, 0, 0),
                new Vector3(1, 0, 1)
            }, new[] { 0, 1, 2 }, "Half");
            half.Symmetrize(0);
            Assert.AreEqual(6u, half.GetCounts().VertexCount);
            Assert.AreEqual(2u, half.GetCounts().TriangleCount);
            var badAxis = Assert.ThrowsException<EngineAgentException>(
                () => half.Symmetrize(5));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badAxis.Code);
            var badEpsilon = Assert.ThrowsException<EngineAgentException>(
                () => half.Symmetrize(0, true, 0.0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badEpsilon.Code);
            var badIndex = Assert.ThrowsException<EngineAgentException>(
                () => new EngineAgentSculptAdapter(quadPositions,
                    new[] { 0, 1, 9 }));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badIndex.Code);
            sculpt.Dispose();
            Assert.ThrowsException<ObjectDisposedException>(
                () => sculpt.GetCounts());
        }

        // Procedural mesh adapter
        using (var mesh = new EngineAgentMeshAdapter())
        {
            var emptyCounts = mesh.GetCounts();
            Assert.AreEqual(0u, emptyCounts.VertexCount);
            Assert.AreEqual(0u, emptyCounts.TriangleCount);
            var emptyAnalyze = Assert.ThrowsException<EngineAgentException>(
                () => mesh.Analyze());
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                emptyAnalyze.Code);
            var emptyCenter = Assert.ThrowsException<EngineAgentException>(
                () => mesh.CenterToOrigin());
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                emptyCenter.Code);
            mesh.CreateCube(2.0f);
            var stats = mesh.Analyze();
            Assert.AreEqual(24u, stats.VertexCount);
            Assert.AreEqual(12u, stats.TriangleCount);
            Assert.AreEqual(24.0f, stats.SurfaceArea, 1e-4f);
            Assert.AreEqual(8.0f, stats.SignedVolume, 1e-4f);
            Assert.AreEqual(-1.0f, stats.BoundsMin.X, 1e-5f);
            Assert.AreEqual(-1.0f, stats.BoundsMin.Y, 1e-5f);
            Assert.AreEqual(-1.0f, stats.BoundsMin.Z, 1e-5f);
            Assert.AreEqual(2.0f, stats.BoundsSize.X, 1e-5f);
            Assert.AreEqual(2.0f, stats.BoundsSize.Y, 1e-5f);
            Assert.AreEqual(2.0f, stats.BoundsSize.Z, 1e-5f);
            Assert.IsFalse(stats.IsClosedManifold);
            mesh.BakeTransform(Matrix4x4.CreateTranslation(5, 0, 0));
            var center = mesh.CenterToOrigin();
            Assert.AreEqual(5.0f, center.X, 1e-4f);
            Assert.AreEqual(0.0f, center.Y, 1e-5f);
            Assert.AreEqual(0.0f, center.Z, 1e-5f);
            Assert.AreEqual(-1.0f, mesh.Analyze().BoundsMin.X, 1e-4f);
            Assert.AreEqual(24, mesh.ExportPositions().Length);
            Assert.AreEqual(36, mesh.ExportIndices().Length);
            var badMatrix = Matrix4x4.Identity;
            badMatrix.M41 = float.NaN;
            var bakeError = Assert.ThrowsException<EngineAgentException>(
                () => mesh.BakeTransform(badMatrix));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                bakeError.Code);
            mesh.CreatePlane(2.0f, 2.0f);
            Assert.AreEqual(4u, mesh.GetCounts().VertexCount);
            Assert.AreEqual(2u, mesh.GetCounts().TriangleCount);
            mesh.SubdivideFaces(new[] { 0 });
            Assert.AreEqual(5u, mesh.GetCounts().TriangleCount);
            var badFace = Assert.ThrowsException<EngineAgentException>(
                () => mesh.SubdivideFaces(new[] { 9999 }));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badFace.Code);
            Assert.AreEqual(5u, mesh.GetCounts().TriangleCount);
            var badPlane = Assert.ThrowsException<EngineAgentException>(
                () => mesh.CreatePlane(0.0f, 1.0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badPlane.Code);
            var badPrimitive = Assert.ThrowsException<EngineAgentException>(
                () => mesh.CreatePrimitive(
                    (EngineAgentMeshPrimitive)99, 1.0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badPrimitive.Code);
            mesh.CreateSphere(1.0f, 8);
            var sphere = mesh.Analyze();
            Assert.IsTrue(sphere.VertexCount > 0);
            Assert.IsTrue(sphere.TriangleCount > 0);
            mesh.CreateCylinder(1.0f, 2.0f, 8);
            var cylinder = mesh.Analyze();
            Assert.AreEqual(2.0f, cylinder.BoundsSize.Y, 1e-4f);
            Assert.AreEqual(2.0f, cylinder.BoundsSize.X, 1e-4f);
            mesh.CreateCube(2.0f);
            mesh.Symmetrize(0);
            Assert.AreEqual(8u, mesh.GetCounts().VertexCount);
            Assert.AreEqual(4u, mesh.GetCounts().TriangleCount);
            var badAxis = Assert.ThrowsException<EngineAgentException>(
                () => mesh.Symmetrize(5));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badAxis.Code);
            var badEpsilon = Assert.ThrowsException<EngineAgentException>(
                () => mesh.Symmetrize(0, true, 0.0f));
            Assert.AreEqual(EngineAgentErrorCodes.InvalidArgument,
                badEpsilon.Code);
            Assert.AreEqual(4u, mesh.GetCounts().TriangleCount);
            mesh.Dispose();
            Assert.ThrowsException<ObjectDisposedException>(
                () => mesh.GetCounts());
        }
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

    [TestMethod]
    public async Task Actor_serializes_concurrent_requests_and_disposes_cleanly()
    {
        var actor = EngineAgentActor.Start(new EngineAgentOptions
        {
            ActorTag = "agent:actor-test",
            PermissionMask = EngineAgentPermissions.ReadOnly |
                             EngineAgentPermissions.SceneAuthoring,
        });
        try
        {
            var threads = new ConcurrentBag<int>();
            var tasks = Enumerable.Range(0, 32).Select(index =>
                Task.Run(async () =>
                {
                    var handle = await actor.InvokeAsync(client =>
                    {
                        threads.Add(Environment.CurrentManagedThreadId);
                        return client.CreateEntity("Actor" + index);
                    });
                    Assert.IsTrue(handle.IsValid);
                    return handle;
                })).ToArray();
            await Task.WhenAll(tasks);
            Assert.AreEqual(1, threads.Distinct().Count(),
                "all mailbox work must run on the single actor thread");
            Assert.AreEqual(32, await actor.InvokeAsync(c => c.EntityCount));
            Assert.AreEqual(0, actor.PendingCount);

            var asyncCreated = await actor.InvokeAsync(async (client, _) =>
            {
                await Task.Yield();
                return client.CreateEntity("AsyncActor");
            });
            Assert.IsTrue(asyncCreated.IsValid);
            Assert.AreEqual(33, await actor.InvokeAsync(c => c.EntityCount));

            await Assert.ThrowsExceptionAsync<InvalidOperationException>(() =>
                actor.InvokeAsync<int>(
                    (Func<EngineAgentClient, int>)(_ =>
                        throw new InvalidOperationException("actor boom"))));
            Assert.AreEqual(33, await actor.InvokeAsync(c => c.EntityCount),
                "a failed request must not poison the actor loop");

            using var canceled = new CancellationTokenSource();
            canceled.Cancel();
            await Assert.ThrowsExceptionAsync<TaskCanceledException>(() =>
                actor.InvokeAsync<int>(_ => 42, canceled.Token));
            Assert.AreEqual(33, await actor.InvokeAsync(c => c.EntityCount));

            await actor.DisposeAsync();
            Assert.IsTrue(actor.IsDisposed);
            Assert.IsTrue(actor.Completion.IsCompletedSuccessfully);
            await Assert.ThrowsExceptionAsync<ObjectDisposedException>(() =>
                actor.InvokeAsync(c => 1));
        }
        finally
        {
            await actor.DisposeAsync();
        }
    }

    [TestMethod]
    public void Actor_start_failure_surfaces_creation_error()
    {
        Assert.ThrowsException<EngineAgentException>(() =>
            EngineAgentActor.Start(new EngineAgentOptions
            {
                MaxEntitiesPerTransaction = 0,
            }));
    }
}
