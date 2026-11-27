using System;
using System.Collections.Generic;
using System.Linq;
using System.Numerics;
using AvaloniaEditor.Viewport;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class ViewportGizmoMathTests
{
    private static float[] Identity => new float[]
    {
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };

    private const double Width = 200.0;
    private const double Height = 100.0;

    [TestMethod]
    public void ProjectionUsesTopLeftPixelCoordinates()
    {
        Assert.IsTrue(ViewportGizmoMath.TryProjectToScreen(
            Identity, Vector3.Zero, Width, Height, out var center));
        Assert.AreEqual(100f, center.X, 0.001f);
        Assert.AreEqual(50f, center.Y, 0.001f);

        Assert.IsTrue(ViewportGizmoMath.TryProjectToScreen(
            Identity, new Vector3(1, 0, 0), Width, Height, out var right));
        Assert.AreEqual(200f, right.X, 0.001f);

        Assert.IsTrue(ViewportGizmoMath.TryProjectToScreen(
            Identity, new Vector3(0, 1, 0), Width, Height, out var top));
        Assert.AreEqual(0f, top.Y, 0.001f);
    }

    [TestMethod]
    public void WorldAxesIgnoreSelectionRotation()
    {
        var rotation = Quaternion.CreateFromAxisAngle(
            Vector3.UnitY, MathF.PI / 2);
        Assert.IsTrue(ViewportGizmoMath.TryBuildAxes(
            Identity, Vector3.Zero, rotation,
            ViewportCoordinateSpace.World, ViewportTool.Translate,
            Width, Height, out var axes));
        AssertVector(axes.WorldX, Vector3.UnitX);
        AssertVector(axes.WorldY, Vector3.UnitY);
        AssertVector(axes.WorldZ, Vector3.UnitZ);
        Assert.AreEqual((float)ViewportGizmoMath.HandleLengthPixels,
                        (axes.X - axes.Origin).Length(), 0.01f);
    }

    [TestMethod]
    public void LocalAxesFollowSelectionRotation()
    {
        var rotation = Quaternion.CreateFromAxisAngle(
            Vector3.UnitY, MathF.PI / 2);
        Assert.IsTrue(ViewportGizmoMath.TryBuildAxes(
            Identity, Vector3.Zero, rotation,
            ViewportCoordinateSpace.Local, ViewportTool.Translate,
            Width, Height, out var axes));
        AssertVector(axes.WorldX, Vector3.Transform(Vector3.UnitX, rotation));
        AssertVector(axes.WorldZ, Vector3.Transform(Vector3.UnitZ, rotation));
    }

    [TestMethod]
    public void ScaleUsesLocalAxesEvenInWorldSpace()
    {
        var rotation = Quaternion.CreateFromAxisAngle(
            Vector3.UnitY, MathF.PI / 2);
        Assert.IsTrue(ViewportGizmoMath.TryBuildAxes(
            Identity, Vector3.Zero, rotation,
            ViewportCoordinateSpace.World, ViewportTool.Scale,
            Width, Height, out var axes));
        var expected = Vector3.Transform(Vector3.UnitX, rotation);
        AssertVector(axes.WorldX, expected);
    }

    [TestMethod]
    public void HitTestPicksNearestVisibleAxis()
    {
        Assert.IsTrue(ViewportGizmoMath.TryBuildAxes(
            Identity, Vector3.Zero, Quaternion.Identity,
            ViewportCoordinateSpace.World, ViewportTool.Translate,
            Width, Height, out var axes));
        var nearX = axes.Origin + new Vector2(50, 3);
        Assert.IsTrue(ViewportGizmoMath.TryHitAxis(
            axes, nearX, ViewportGizmoMath.HitThresholdPixels, out var hit));
        Assert.AreEqual(GizmoAxis.X, hit.Axis);
        Assert.AreEqual(1f, hit.ScreenDirection.X, 0.001f);

        var far = axes.Origin + new Vector2(-40, -40);
        Assert.IsFalse(ViewportGizmoMath.TryHitAxis(
            axes, far, ViewportGizmoMath.HitThresholdPixels, out _));
    }

    [TestMethod]
    public void TranslateConvertsWorldDeltaIntoRotatedParentSpace()
    {
        var parent = new ViewportWorldTransform(
            new Vector3(10, 0, 0),
            Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2),
            new Vector3(2, 2, 2));
        var local = new float[] { 0, 0, 0, 0, 0, 0, 1, 1, 1 };

        var result = ViewportGizmoMath.ApplyTranslate(
            parent, local, Vector3.UnitX, 1.0);

        Assert.AreEqual(0f, result[0], 0.0001f);
        Assert.AreEqual(0f, result[1], 0.0001f);
        Assert.AreEqual(0.5f, result[2], 0.0001f);
    }

    [TestMethod]
    public void RotationComposesWorldAxisIntoLocalEuler()
    {
        var parentRotation = Quaternion.CreateFromAxisAngle(
            Vector3.UnitY, MathF.PI / 2);
        var parent = new ViewportWorldTransform(
            Vector3.Zero, parentRotation, Vector3.One);
        var local = new float[] { 0, 0, 0, 0, 0, 0, 1, 1, 1 };

        var result = ViewportGizmoMath.ApplyRotation(
            parent, local, Vector3.UnitX, 90.0);

        var localRotation = ViewportTransformMath.QuaternionFromEulerDegrees(
            result[3], result[4], result[5]);
        var composed = Quaternion.Normalize(parentRotation * localRotation);
        var expected = Quaternion.Normalize(
            Quaternion.CreateFromAxisAngle(Vector3.UnitX, MathF.PI / 2) *
            parentRotation);
        Assert.AreEqual(1.0f,
                        MathF.Abs(Quaternion.Dot(composed, expected)), 0.001f);
    }

    [TestMethod]
    public void EulerRoundTripPreservesOrientation()
    {
        var samples = new[]
        {
            new Vector3(0, 0, 0),
            new Vector3(30, 45, 60),
            new Vector3(-70, 20, 10),
            new Vector3(89, 40, -120),
            new Vector3(120, -35, 170)
        };
        foreach (var euler in samples)
        {
            var source = ViewportTransformMath.QuaternionFromEulerDegrees(
                euler.X, euler.Y, euler.Z);
            var round = ViewportTransformMath.EulerDegreesFromQuaternion(source);
            var rebuilt = ViewportTransformMath.QuaternionFromEulerDegrees(
                round.X, round.Y, round.Z);
            Assert.AreEqual(1.0f, MathF.Abs(Quaternion.Dot(source, rebuilt)),
                            0.001f, $"euler {euler}");
        }
    }

    [TestMethod]
    public void InverseComposeRoundTripsWorldTransform()
    {
        var parent = new ViewportWorldTransform(
            new Vector3(4, -2, 7),
            Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 3),
            new Vector3(2, 1, 0.5f));
        var local = new float[] { 1, 2, 3, 20, 35, -10, 2, 3, 0.5f };
        var world = ViewportTransformMath.Compose(parent, local);
        var roundTrip = ViewportTransformMath.InverseCompose(parent, world);
        var recomposed = ViewportTransformMath.Compose(parent, roundTrip);

        AssertVector(recomposed.Position, world.Position);
        Assert.AreEqual(1.0f,
            MathF.Abs(Quaternion.Dot(recomposed.Rotation, world.Rotation)),
            0.001f);
        AssertVector(recomposed.Scale, world.Scale);
    }

    [TestMethod]
    public void DragMappingsAreScreenSpaceAndClamped()
    {
        Assert.AreEqual(1.0,
            ViewportGizmoMath.TranslateUnits(new Vector2(0, 90), Vector2.UnitY),
            0.0001);
        Assert.AreEqual(45.0,
            ViewportGizmoMath.RotateDegrees(new Vector2(90, 0), Vector2.UnitX),
            0.0001);
        Assert.AreEqual(2.0,
            ViewportGizmoMath.ScaleFactor(new Vector2(90, 0), Vector2.UnitX),
            0.0001);
        Assert.AreEqual(ViewportGizmoMath.MinimumScaleFactor,
            ViewportGizmoMath.ScaleFactor(new Vector2(-200, 0), Vector2.UnitX),
            0.0001);
    }

    [TestMethod]
    public void TopLevelSelectionExcludesCoveredDescendants()
    {
        var parents = new Dictionary<ulong, ulong>
        {
            [2] = 1,
            [3] = 2,
            [5] = 4
        };
        var selected = new[] { 1UL, 2UL, 3UL, 4UL, 5UL };
        var roots = ViewportGizmoMath.TopLevelSelection(
            selected, id => parents.TryGetValue(id, out var parent) ? parent : 0);
        CollectionAssert.AreEquivalent(new[] { 1UL, 4UL }, roots.ToArray());
    }

    [TestMethod]
    public void AggregatePivotUsesCenterFallbackOrPrimary()
    {
        var primary = new ViewportWorldTransform(
            new Vector3(10, 0, 0), Quaternion.Identity, Vector3.One);
        var worlds = new List<ViewportWorldTransform>
        {
            new(new Vector3(0, 0, 0), Quaternion.Identity, Vector3.One),
            new(new Vector3(4, 2, 0), Quaternion.Identity, Vector3.One)
        };
        AssertVector(ViewportGizmoMath.AggregatePivot(
            ViewportPivotMode.Center, primary, worlds),
            new Vector3(2, 1, 0));
        AssertVector(ViewportGizmoMath.AggregatePivot(
            ViewportPivotMode.Pivot, primary, worlds),
            new Vector3(10, 0, 0));
    }

    [TestMethod]
    public void GroupRotationRotatesMembersAroundPivot()
    {
        var parent = new ViewportWorldTransform(
            Vector3.Zero, Quaternion.Identity, Vector3.One);
        var world = new ViewportWorldTransform(
            new Vector3(2, 0, 0), Quaternion.Identity, Vector3.One);
        var local = new float[] { 2, 0, 0, 0, 0, 0, 1, 1, 1 };
        var result = ViewportGizmoMath.ApplyWorldRotationAroundPivot(
            parent, local, world, Vector3.Zero, Vector3.UnitY, 90.0);
        AssertVector(new Vector3(result[0], result[1], result[2]),
                     new Vector3(0, 0, -2));
        var localRotation = ViewportTransformMath.QuaternionFromEulerDegrees(
            result[3], result[4], result[5]);
        Assert.AreEqual(1.0f, MathF.Abs(Quaternion.Dot(
            localRotation,
            Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 2))),
            0.001f);
    }

    [TestMethod]
    public void GroupScaleSpreadsPositionAlongAxisAndScalesMember()
    {
        var parent = new ViewportWorldTransform(
            Vector3.Zero, Quaternion.Identity, Vector3.One);
        var world = new ViewportWorldTransform(
            new Vector3(4, 1, 0), Quaternion.Identity, Vector3.One);
        var local = new float[] { 4, 1, 0, 0, 0, 0, 2, 1, 1 };
        var result = ViewportGizmoMath.ApplyWorldScaleAroundPivot(
            parent, local, world, Vector3.Zero, Vector3.UnitX,
            GizmoAxis.X, 2.0);
        Assert.AreEqual(8f, result[0], 0.001f);
        Assert.AreEqual(1f, result[1], 0.001f);
        Assert.AreEqual(4f, result[6], 0.001f);
    }

    [TestMethod]
    public void HandleLayoutHitsAxesPlanesRingsAndCenter()
    {
        Assert.IsTrue(GizmoHandleLayout.TryBuild(
            Identity, Vector3.Zero, Quaternion.Identity,
            ViewportCoordinateSpace.World, ViewportTool.Translate,
            Width, Height, out var layout));

        var xSample = layout.AxisSamplePoints[0][2];
        var axisHit = layout.HitTest(xSample, ViewportTool.Translate,
                                     ViewportGizmoMath.HitThresholdPixels);
        Assert.IsNotNull(axisHit);
        Assert.AreEqual(GizmoHandleKind.Axis, axisHit.Value.Kind);
        Assert.AreEqual(0, axisHit.Value.AxisA);

        var planeCenter = layout.PlaneSamplePoints[0][0];
        var planeHit = layout.HitTest(planeCenter, ViewportTool.Translate,
                                      ViewportGizmoMath.HitThresholdPixels);
        Assert.IsNotNull(planeHit);
        Assert.AreEqual(GizmoHandleKind.Plane, planeHit.Value.Kind);

        var centerHit = layout.HitTest(layout.Center, ViewportTool.Translate,
                                       ViewportGizmoMath.HitThresholdPixels);
        Assert.IsNotNull(centerHit);
        Assert.AreEqual(GizmoHandleKind.Center, centerHit.Value.Kind);

        var ringPoint = layout.RingSamplePoints[2][4];
        var ringHit = layout.HitTest(ringPoint, ViewportTool.Rotate,
                                     ViewportGizmoMath.HitThresholdPixels);
        Assert.IsNotNull(ringHit);
        Assert.AreEqual(GizmoHandleKind.Ring, ringHit.Value.Kind);
        Assert.AreEqual(2, ringHit.Value.AxisA);
    }

    [TestMethod]
    public void FullyOccludedHandlesDisappearFromVisualAndHitRules()
    {
        Assert.IsTrue(GizmoHandleLayout.TryBuild(
            Identity, Vector3.Zero, Quaternion.Identity,
            ViewportCoordinateSpace.World, ViewportTool.Translate,
            Width, Height, out var layout));
        layout.ApplyDepthOcclusion(_ => 0.1f, pivotDepth: 0.5, bias: 0.0);
        Assert.IsFalse(layout.IsAxisSampleVisible(0, 2));
        Assert.IsFalse(layout.IsPlaneSampleVisible(0, 0));

        var xSample = layout.AxisSamplePoints[0][2];
        Assert.IsNull(layout.HitTest(xSample, ViewportTool.Translate,
                                     ViewportGizmoMath.HitThresholdPixels));

        Assert.IsTrue(GizmoHandleLayout.TryBuild(
            Identity, Vector3.Zero, Quaternion.Identity,
            ViewportCoordinateSpace.World, ViewportTool.Rotate,
            Width, Height, out var rotation));
        rotation.ApplyDepthOcclusion(_ => 0.1f, pivotDepth: 0.5, bias: 0.0);
        Assert.IsFalse(rotation.IsRingSampleVisible(2, 8));
        var ringPoint = rotation.RingSamplePoints[2][8];
        Assert.IsNull(rotation.HitTest(ringPoint, ViewportTool.Rotate,
                                       ViewportGizmoMath.HitThresholdPixels));
    }

    [TestMethod]
    public void BackgroundDepthAndBiasKeepHandlesVisible()
    {
        Assert.IsTrue(GizmoHandleLayout.TryBuild(
            Identity, Vector3.Zero, Quaternion.Identity,
            ViewportCoordinateSpace.World, ViewportTool.Translate,
            Width, Height, out var layout));
        layout.ApplyDepthOcclusion(_ => 1.0f, pivotDepth: 0.9, bias: 0.0008);
        Assert.IsTrue(layout.IsAxisSampleVisible(0, 2));
        layout.ApplyDepthOcclusion(_ => 0.6f, pivotDepth: 0.5, bias: 0.0008);
        Assert.IsTrue(layout.IsAxisSampleVisible(0, 2));
        layout.ApplyDepthOcclusion(_ => 0.1f, pivotDepth: 0.5, bias: 0.0008);
        Assert.IsFalse(layout.IsAxisSampleVisible(0, 2));
    }

    [TestMethod]
    public void SnapHelpersQuantizeWorldValuesAndFactors()
    {
        var pivot = new Vector3(2, 0, 0);
        var axis = ViewportGizmoMath.SnapAxisDelta(
            pivot, new Vector3(0.55f, 0, 0), Vector3.UnitX, 0.5f);
        AssertVector(axis, new Vector3(0.5f, 0, 0));
        Assert.AreEqual(2.5f, pivot.X + axis.X, 0.001f);

        var plane = ViewportGizmoMath.SnapPlaneDelta(
            pivot, new Vector3(0.55f, 0.44f, 0),
            Vector3.UnitX, Vector3.UnitY, 0.5f);
        AssertVector(plane, new Vector3(0.5f, 0.5f, 0));

        var world = ViewportGizmoMath.SnapWorldDelta(
            new Vector3(1.4f, 2.3f, -0.7f),
            new Vector3(0.2f, 0.1f, 0.15f), 0.5f);
        var snappedTarget = new Vector3(1.4f, 2.3f, -0.7f) + world;
        Assert.AreEqual(1.5f, snappedTarget.X, 0.001f);
        Assert.AreEqual(2.5f, snappedTarget.Y, 0.001f);
        Assert.AreEqual(-0.5f, snappedTarget.Z, 0.001f);

        Assert.AreEqual(15.0, ViewportGizmoMath.SnapDegrees(17.0, 15f), 0.001);
        Assert.AreEqual(2.0, ViewportGizmoMath.SnapScaleFactor(2.11, 0.5f),
                        0.001);
    }

    [TestMethod]
    public void PlaneDragSolverUsesBothScreenAxes()
    {
        Assert.IsTrue(ViewportGizmoMath.TrySolvePlaneDrag(
            new Vector2(90, 0), Vector2.UnitX, Vector2.UnitY,
            out double unitsA, out double unitsB));
        Assert.AreEqual(1.0, unitsA, 0.0001);
        Assert.AreEqual(0.0, unitsB, 0.0001);
    }

    [TestMethod]
    public void PlaneAndUniformScaleRespectPivotAndLocalAxes()
    {
        var parent = new ViewportWorldTransform(
            Vector3.Zero, Quaternion.Identity, Vector3.One);
        var world = new ViewportWorldTransform(
            new Vector3(4, 3, 0), Quaternion.Identity, Vector3.One);
        var local = new float[] { 4, 3, 0, 0, 0, 0, 1, 1, 1 };

        var plane = ViewportGizmoMath.ApplyWorldPlaneScaleAroundPivot(
            parent, local, world, Vector3.Zero, Vector3.UnitX,
            Vector3.UnitY, GizmoAxis.X, GizmoAxis.Y, 2.0);
        Assert.AreEqual(8f, plane[0], 0.001f);
        Assert.AreEqual(6f, plane[1], 0.001f);
        Assert.AreEqual(0f, plane[2], 0.001f);
        Assert.AreEqual(2f, plane[6], 0.001f);
        Assert.AreEqual(2f, plane[7], 0.001f);
        Assert.AreEqual(1f, plane[8], 0.001f);

        var uniform = ViewportGizmoMath.ApplyWorldUniformScaleAroundPivot(
            parent, local, world, Vector3.Zero, 3.0);
        Assert.AreEqual(12f, uniform[0], 0.001f);
        Assert.AreEqual(9f, uniform[1], 0.001f);
        Assert.AreEqual(3f, uniform[6], 0.001f);
        Assert.AreEqual(3f, uniform[7], 0.001f);
        Assert.AreEqual(3f, uniform[8], 0.001f);
    }

    [TestMethod]
    public void ComplexParentChainRoundTripsLocalWorld()
    {
        var root = new ViewportWorldTransform(
            new Vector3(3, -1, 2),
            Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 5),
            new Vector3(2, 1, 0.5f));
        var child = ViewportTransformMath.Compose(root, new[]
        {
            1.0f, 2.0f, -0.5f, 10.0f, 20.0f, 30.0f, 1.5f, 0.75f, 1.0f
        });
        var leafLocal = new[]
        {
            0.5f, -1.0f, 2.0f, -15.0f, 40.0f, 25.0f, 0.8f, 1.2f, 0.6f
        };
        var leafWorld = ViewportTransformMath.Compose(child, leafLocal);
        var roundTrip = ViewportTransformMath.InverseCompose(child, leafWorld);
        var recomposed = ViewportTransformMath.Compose(child, roundTrip);

        AssertVector(recomposed.Position, leafWorld.Position);
        Assert.AreEqual(1.0f, MathF.Abs(Quaternion.Dot(
            recomposed.Rotation, leafWorld.Rotation)), 0.001f);
        AssertVector(recomposed.Scale, leafWorld.Scale);
    }

    [TestMethod]
    public void ChildWorldTranslateMatchesRequestedWorldDelta()
    {
        var root = new ViewportWorldTransform(
            new Vector3(4, 0, -2),
            Quaternion.CreateFromAxisAngle(Vector3.UnitX, MathF.PI / 6),
            new Vector3(1.5f, 2.0f, 0.8f));
        var parent = ViewportTransformMath.Compose(root, new[]
        {
            1.0f, 1.0f, 1.0f, 0.0f, 30.0f, 0.0f, 1.0f, 1.0f, 1.0f
        });
        var leafLocal = new float[] { 0, 0, 0, 0, 0, 0, 1, 1, 1 };
        var leafWorld = ViewportTransformMath.Compose(parent, leafLocal);
        var movedLocal = ViewportGizmoMath.ApplyTranslateVector(
            parent, leafLocal, new Vector3(1, 2, -1));
        var movedWorld = ViewportTransformMath.Compose(parent, movedLocal);

        AssertVector(movedWorld.Position,
                     leafWorld.Position + new Vector3(1, 2, -1));
    }

    [TestMethod]
    public void GroupTransformKeepsMixedParentChildRelations()
    {
        var parent = new ViewportWorldTransform(
            new Vector3(2, 0, 1),
            Quaternion.CreateFromAxisAngle(Vector3.UnitY, MathF.PI / 3),
            new Vector3(2, 1, 0.5f));
        var parentLocal = new float[] { 2, 0, 1, 0, 60, 0, 2, 1, 0.5f };
        var childLocal = new float[] { 1, 1, 0, 0, 10, 0, 1, 1, 1 };
        var parentWorld = ViewportTransformMath.Compose(
            ViewportWorldTransform.Identity, parentLocal);
        var childWorld = ViewportTransformMath.Compose(parentWorld, childLocal);

        var movedParentLocal = ViewportGizmoMath.ApplyTranslateVector(
            ViewportWorldTransform.Identity,
            parentLocal, new Vector3(2, 0, 0));
        var movedParentWorld = ViewportTransformMath.Compose(
            ViewportWorldTransform.Identity, movedParentLocal);
        var movedChildWorld = ViewportTransformMath.Compose(
            movedParentWorld, childLocal);
        AssertVector(movedChildWorld.Position,
                     childWorld.Position + new Vector3(2, 0, 0));
    }

    private static void AssertVector(Vector3 actual, Vector3 expected)
    {
        Assert.AreEqual(expected.X, actual.X, 0.001f);
        Assert.AreEqual(expected.Y, actual.Y, 0.001f);
        Assert.AreEqual(expected.Z, actual.Z, 0.001f);
    }
}
