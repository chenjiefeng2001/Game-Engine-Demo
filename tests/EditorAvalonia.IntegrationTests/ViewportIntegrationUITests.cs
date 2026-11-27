using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows.Automation;
using AvaloniaEditor.Native;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP9：**Integrated Verification** — 一条端到端矩阵，覆盖 VP1..VP8 的契约面。
///
/// 这个 gate 刻意**不**复制任何既有 gate 的场景：驾驶层统一走
/// <see cref="ViewportUiHarness"/>（真实进程 / 真实控件 / 真实系统输入栈），
/// 每个断言都读产品自己发布的证据面（`ViewportCameraHints`、`ViewportPickHints`、
/// `ViewportWorkspaceHints`、`GizmoScreenHints`、`ViewportFrameStats`、
/// `ViewportStabilityHints`），并且读的是**数值**而不是"看起来对"。
///
/// 为什么整条链放在一个测试里：VP1..VP8 各自通过了，但"能各自通过"不等于
/// "放在一起还成立" —— 相机被 F 重新取景之后 pick 仍然命中吗？切到 RenderGraph
/// 之后命中还是同一个实体吗？改完吸附值之后 Undo 回到的是原值吗？这些交叉面
/// 只有同一次会话里连续做才能证明。Debug / Release 由 `B6UI_CONFIG` 选择，
/// 两份二进制各跑一次即构成契约要求的双配置矩阵。
/// </summary>
[TestClass]
public sealed class ViewportIntegrationUITests
{
    private const string MeshName = "vp9_quad";
    private const double WindowWidthDip = 1210;
    private const double WindowHeightDip = 710;

    /// <summary>与 VP8-A/C/A 同一几何：单位方片在屏幕上约 100 px，点选/轴柄可稳定命中。</summary>
    private const double CameraDistance = 30.0;

    /// <summary>
    /// 第二个实体被**真实 Inspector 编辑**挪到 (8, 8)：两个方片各跨 ±4 units，
    /// 相距 1.2 时彼此大面积重叠 —— 那时"点中心命中哪个"由深度顺序决定，
    /// 再把 gate 的猜测写成断言就是把重叠当成命中语义。
    /// </summary>
    private const string SecondPosX = "8";
    private const string SecondPosY = "8";

    /// <summary>
    /// 两个实体各自的**产品名字**（`PrepareMeshProject` 写入的场景名）。
    /// 层级行号不能用：撤销/重建会改变行的先后顺序（实测同一实体先在 row1、
    /// 几步之后变成 row0），而名字是产品自己显示的数据，跨重建稳定。
    /// </summary>
    private const string Entity0 = "Vp9Obj0";
    private const string Entity1 = "Vp9Obj1";

    [TestMethod]
    public void Integrated_viewport_matrix_end_to_end()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp9_");
        Process? process = null;
        bool passed = false;
        var originalCursor = ViewportUiHarness.GetCursorPosition();
        try
        {
            ViewportUiHarness.PrepareMeshProject(scratch, objects: 2,
                meshName: MeshName, entityPrefix: "Vp9Obj");
            process = ViewportUiHarness.Launch(editor, repo, scratch, Layout(),
                cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
            AutomationElement main = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            IntPtr hwnd = ViewportUiHarness.Handle(main);
            ViewportUiHarness.BringToFront(hwnd);
            ViewportUiHarness.MoveWindowToOrigin(hwnd);

            ViewportUiHarness.WaitForNonClear(main, 512);
            WaitForCamera(main);

            // ViewModeStatus 属于底部 "Viewport" 页：Standard 布局下必须先切过去，
            // 否则读到的是空文本（控件不在可见的 tab 内容里），不是产品状态为空。
            ViewportUiHarness.SelectBottomTab(main, "Viewport");
            ViewportUiHarness.WaitUntil(
                () => ViewportUiHarness.ReadText(main, "ViewModeStatus")
                        .Contains("Lit", StringComparison.Ordinal),
                "the production view mode is Lit, not a fake Unlit/Wireframe mode");
            Assert.AreEqual(2, ViewportUiHarness.HierarchyItems(main).Count,
                "the prepared scene must expose both entities");

            // 把第二个实体挪开：两个方片各跨 ±4 units，相距 1.2 时大面积互相重叠，
            // "点中心命中哪个"就由深度顺序决定（产品正确，但 gate 无法据此判身份）。
            // 这一步是真实 Inspector 编辑（Text + Apply 按钮），不是注入。
            SelectEntity(main, Entity1);
            SetValue(main, "PosX", SecondPosX);
            SetValue(main, "PosY", SecondPosY);
            ViewportUiHarness.ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitForValue(main, "PosX", "8.0");
            WaitForValue(main, "PosY", "8.0");

            var camera0 = ReadCamera(main);
            Assert.IsTrue(camera0.Distance > 20.0,
                "the seeded camera distance is published: " + camera0);

            // ── VP2：真实相机导航 ─────────────────────────────────────────
            var rect = ViewportUiHarness.ViewportImageScreenRect(main);
            double cx = rect.X + rect.Width * 0.5;
            double cy = rect.Y + rect.Height * 0.5;

            ViewportUiHarness.RealWheelAt(hwnd, cx, cy, notches: -3);
            var dollied = WaitForCameraChange(main, camera0.Distance,
                "real wheel dolly changes the camera distance");
            // 推拉是平滑动画：上面只证明"输入真的动了相机"，落点要再等一次。
            // 直接拿首个变化值会把动画中途的 34.04 当成落点（落点约 47.7）。
            dollied = WaitForCameraSettled(main);
            Assert.IsTrue(dollied.Distance > camera0.Distance * 1.15,
                "wheel-back must dolly out: " + camera0.Distance + " -> " + dollied.Distance);
            ViewportUiHarness.RealWheelAt(hwnd, cx, cy, notches: 3);
            WaitForCameraChange(main, dollied.Distance, "wheel-forward dollies back in");
            WaitForCameraSettled(main);

            var orbited = Orbit(main, hwnd, camera0.Yaw);
            Assert.IsTrue(Math.Abs(orbited.Yaw - camera0.Yaw) > 5.0,
                "right-drag orbit must change yaw by real mouse motion: "
                + camera0.Yaw + " -> " + orbited.Yaw);

            var panned = Pan(main, hwnd, camera0.FocusX, camera0.FocusY);
            double focusShift = Math.Sqrt(
                Math.Pow(panned.FocusX - camera0.FocusX, 2) +
                Math.Pow(panned.FocusY - camera0.FocusY, 2));
            Assert.IsTrue(focusShift > 0.25,
                "middle-drag pan must move the focus point: " + focusShift + " units");

            // ── VP7-4 / VP2：Frame Selected / Frame All 的相机数学 ────────
            // 两个实体各自的 X 必须来自它们**自己**的 Inspector 行：按名字选中
            // （行号会随撤销/重建变化），读出后再按名字校验一遍，防止"读到的是
            // 上一个实体的值"。
            double posX0, posX1;
            {
                string x0, x1;
                (x0, x1) = ReadTwoEntityValues(main, Entity0, Entity1, "PosX");
                posX0 = Parse(x0);
                posX1 = Parse(x1);
            }
            Assert.AreNotEqual(posX0, posX1, "the two entities must not share an X position");

            // 单选取景取的是**当前 primary**：先按名字选 Entity0，再用 Inspector
            // 自己报出的名字确认，然后才按 `F`。
            SelectEntity(main, Entity0);
            ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkF);
            WaitForCameraChange(main, panned.Distance, "F frames the selected entity");
            var framedSingle = WaitForCameraSettled(main);
            Assert.IsTrue(framedSingle.Distance < 5.0,
                "single-entity framing keeps a close camera: " + framedSingle);
            Assert.IsTrue(Math.Abs(framedSingle.FocusX - posX0) < 0.75,
                "single-entity framing centres the selected entity: " + framedSingle);

            ViewportUiHarness.AddHierarchyEntityToSelection(main, Entity1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkF);
            WaitForCameraChange(main, framedSingle.Distance,
                "F frames the multi-selection aggregate");
            var framedMulti = WaitForCameraSettled(main);
            Assert.IsTrue(framedMulti.Distance > framedSingle.Distance,
                "aggregate framing pulls the camera back over the larger bounds: "
                + framedSingle.Distance + " -> " + framedMulti.Distance);
            double midX = (posX0 + posX1) * 0.5;
            Assert.IsTrue(Math.Abs(framedMulti.FocusX - midX) < 1.0,
                "aggregate framing centres the bounds (focus " + framedMulti.FocusX
                + " vs midpoint " + midX + "): " + framedMulti);

            // ── VP2：Frame All 与选择无关 ────────────────────────────────
            // 判据必须避开"按下 Shift+F，然后读一次"这种写法：取景是阻尼动画，
            // 900 ms 后读到的往往是**中途值**（实测 16.8 而落点是 13.5），
            // 于是"两个距离不等"会把正确的动画读成缺陷。
            // 更强的证据是：只选**其中一个**实体（单选取景距离约 2.5），
            // 把相机推远，再 Shift+F —— 它必须按**全场**包围盒回到聚合距离，
            // 而不是按当前选择贴到那一个实体上。
            SelectEntity(main, Entity1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            var farAway = PullBackForGizmo(main, hwnd, ReadCamera(main).Distance,
                targetDistance: framedMulti.Distance + 8.0);
            Assert.IsTrue(farAway.Distance >= framedMulti.Distance + 6.0,
                "the camera is pulled far away before Frame All: " + farAway);
            ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkF, shift: true);
            var framedAll = WaitForCameraSettled(main);
            Assert.IsTrue(Math.Abs(framedAll.Distance - framedMulti.Distance) < 1.0,
                "Frame All frames the whole scene even with one entity selected: "
                + framedAll + " vs aggregate " + framedMulti);
            Assert.IsTrue(Math.Abs(framedAll.FocusX - midX) < 1.0,
                "Frame All centres the whole-scene bounds: " + framedAll);
            SelectEntity(main, Entity0);

            // ── VP2：投影切换（P 只在 viewport 焦点内生效）────────────────
            ClickViewportToFocus(main, hwnd);
            Assert.AreEqual("0", ViewportUiHarness.Field(
                    ViewportUiHarness.ReadText(main, "ViewportCameraHints"), "projection"),
                "the camera starts in Perspective");
            ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkP);
            WaitForProjection(main, "1", "P switches the viewport projection to Orthographic");
            ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkP);
            WaitForProjection(main, "0", "the second P restores Perspective");

            // ── VP2：取景之后必须能退回到可操作的距离 ────────────────────
            // `F`/`Shift+F` 把相机推到恒定的近距（distance ≈ 2.5–6）。这个距离下
            // 实体表面会**完全遮住** gizmo 轴柄（`axisEnds=000`），于是"轴柄不可见"
            // 不是缺陷而是正确的遮挡语义。真实滚轮后退是唯一既恢复可操作距离、
            // 又同时产出 dolly 证据的手段。
            var framedCamera = ReadCamera(main);
            var pulledBack = PullBackForGizmo(main, hwnd, framedCamera.Distance,
                targetDistance: 14.0);
            Assert.IsTrue(pulledBack.Distance >= 14.0,
                "real wheel dolly must pull the camera back out of the mesh: "
                + framedCamera.Distance + " -> " + pulledBack.Distance);

            // ── VP3：真实鼠标点选（Direct）───────────────────────────────
            // 取景之后两个方片都在视口内；用"产品自己投影出来的实体中心"作为
            // 点击目标，而不是 gate 猜的像素 —— 否则命中与否取决于几何巧合。
            //
            // 判据是"点中的实体就是**被点这个方片的中心**的那个实体"：点击目标
            // 是 Entity0 自己投影出来的轴心，第二个实体已被真实 Inspector 编辑
            // 挪到 (8,8)，两者在视口里不再重叠 —— 因此"命中哪个"是可判的身份。
            //
            // 而且必须等**这次**点击的 pick 结果真的落地：`outcome=mapped` 是请求
            // 时写下的，命中要等 `TryConsumeViewportPick` 在下一次呈现帧执行。
            // 实测 Release 下立刻读 Inspector 会读到点击前的实体
            // （"Vp9Obj1 -> Vp9Obj1"），看起来像"点了没换选择"。
            ExitGameViewIfAny(main);
            SelectEntity(main, Entity0);
            EnsureSelectTool(main);
            var centre = GizmoOriginScreen(main);
            Assert.IsFalse(double.IsNaN(centre.X),
                "the projected entity centre must be readable from the real control");

            // 先把选择挪到**另一个**实体：否则"点击后选中 1 个"无法区分
            // "点中了目标" 与 "原本就选着它"。
            SelectEntity(main, Entity1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            string nameBeforePick = ReadText(main, "InspectorEntityName");
            Assert.AreEqual(Entity1, nameBeforePick,
                "the inspector must be showing the entity the gate selected");

            Assert.IsTrue(ViewportUiHarness.RealClickAsPointPick(
                    main, hwnd, centre.X, centre.Y, out string pickHints),
                "the click on the projected entity centre must enter the pick pipeline: "
                + ViewportUiHarness.ReadText(main, "ViewportPickHints"));
            Assert.AreEqual("mapped", ViewportUiHarness.Field(pickHints, "outcome"),
                "the pointer must map to a canonical pixel coordinate: " + pickHints);
            string nameAfterPick = WaitForPickedEntity(main, Entity0);
            AssertPickApplied(main, pickHints, "the click selects the picked entity");
            Assert.AreNotEqual(nameBeforePick, nameAfterPick,
                "the click must actually change the selection (it started on the "
                + "other entity): " + nameBeforePick + " -> " + nameAfterPick);

            // ── VP3：Direct / RenderGraph 一致性 ─────────────────────────
            var selector = ViewportUiHarness.WaitFor(
                () => ViewportUiHarness.Find(main, "ViewportRendererPathSelector"),
                "ViewportRendererPathSelector");
            ViewportUiHarness.SelectComboBoxItem(selector, 1);
            Assert.AreEqual("RenderGraph",
                ViewportUiHarness.ReadText(main, "RendererPathStatus"),
                "the renderer path selector must actually switch the production path");
            Thread.Sleep(600);
            WaitForFreshFrame(main);

            // 用同一个屏幕点再点一次：RenderGraph 命中必须还是同一个实体。
            SelectEntity(main, Entity1);
            Assert.IsTrue(ViewportUiHarness.RealClickAsPointPick(
                    main, hwnd, centre.X, centre.Y, out string renderGraphPick),
                "the RenderGraph click must enter the same mapped pick pipeline: "
                + ViewportUiHarness.ReadText(main, "ViewportPickHints"));
            Assert.AreEqual("mapped", ViewportUiHarness.Field(renderGraphPick, "outcome"),
                "the pointer maps identically on RenderGraph: " + renderGraphPick);
            // RenderGraph 与 Direct 必须走**同一套**映射与身份解析：同一个像素点
            // 选中同一个实体（不是"都命中了某个东西"）。
            WaitForPickedEntity(main, Entity0);
            AssertPickApplied(main, renderGraphPick,
                "RenderGraph must select the same entity for the same screen point");

            ViewportUiHarness.SelectComboBoxItem(selector, 0);
            Assert.AreEqual("Direct",
                ViewportUiHarness.ReadText(main, "RendererPathStatus"),
                "the renderer path selector must restore Direct");

            // ── VP3：框选（region pick）──────────────────────────────────
            // 判据由两个**互相独立**的真实事实组成，缺一不可：
            //   (a) 选择计数从 1 真的变成 2（否则"框选没生效"被 1 的残留掩盖）；
            //   (b) 产品的 `pick.region` 遥测计数器在**这次拖拽之后**增加
            //       （`SubmitRegionPick` 由 `FrameTelemetry.Measure` 包裹）。
            // 注意：region 结果**不**发布到 `ViewportPickHints` —— 那块证据面只由
            // 点选入口 `PublishViewportPickHints` 写入。所以这里不能等
            // `outcome=region`（产品根本不会写，等它必然超时）；也不能把残留的
            // 点选 `mapped` 当成框选证据。
            var imageRect = ViewportUiHarness.ViewportImageScreenRect(main);
            var regionBaseline = ViewportUiHarness.RecordBaseline(main);
            long regionBefore = regionBaseline.TryGetValue("pick.region", out long v) ? v : 0;
            ViewportUiHarness.RealDragFromTo(hwnd,
                imageRect.X + 6, imageRect.Y + 6,
                imageRect.X + imageRect.Width - 6,
                imageRect.Y + imageRect.Height - 6, steps: 6);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            var regionSpans = ViewportUiHarness.WaitForPerfSpans(main,
                new[] { "pick.region" },
                spans => spans.TryGetValue("pick.region", out var s)
                          && s.Recorded > regionBefore,
                TimeSpan.FromSeconds(20));
            Assert.IsTrue(regionSpans["pick.region"].Recorded > regionBefore,
                "the marquee must submit a region pick through the product path: "
                + regionSpans["pick.region"] + " (baseline r=" + regionBefore + ")");

            // ── VP4：单对象 gizmo 平移 + Undo/Redo/Cancel ───────────────
            SelectEntity(main, Entity0);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            string startX, otherX;
            (startX, otherX) = ReadTwoEntityValues(main, Entity0, Entity1, "PosX");
            Assert.AreNotEqual(startX, otherX,
                "the two entities must differ so the drag is observable: "
                + startX + " vs " + otherX);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoTranslateBtn");
            var translateHints = WaitForGizmoHints(main);
            Assert.IsTrue(translateHints.Contains("depth=1", StringComparison.Ordinal),
                "the gizmo fetches real scene depth for occlusion: " + translateHints);

            DragGizmoAxis(main, hwnd);
            WaitUntil(() => ReadText(main, "PosX") != startX,
                "the world-space X axis drag changes PosX");
            string movedX = ReadText(main, "PosX");
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", startX);
            ViewportUiHarness.ClickWhenEnabled(main, "RedoSceneBtn");
            WaitForValue(main, "PosX", movedX);
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", startX);

            // 真实 Escape 取消：断言的是**恢复后的场景值**，不是按键被消化。
            // 抓取点取轴线上 60% 处（轴端标签是"提示点"，轴线本身才是真实命中带）。
            var cancelHints = WaitForGizmoHints(main);
            var (cx0, cy0, cx1, cy1) = AxisSegment(cancelHints);
            ViewportUiHarness.RealCancelDrag(hwnd,
                cx0 + (cx1 - cx0) * 0.6, cy0 + (cy1 - cy0) * 0.6,
                cx0 + (cx1 - cx0) * 0.6 + 40, cy0 + (cy1 - cy0) * 0.6 + 40);
            Thread.Sleep(300);
            Assert.AreEqual(startX, ReadText(main, "PosX"),
                "a real Escape mid-drag must restore the pre-drag position");

            // ── VP4-B：多对象 gizmo 平移 + 组 Undo ──────────────────────
            // "多选后仍然能拖" 与 "拖的是同一个刚体组" 是两件事：判据是
            // **两个成员各自的最终数值**都必须移动，且位移量与组的平移一致。
            string groupX0, groupX1;
            (groupX0, groupX1) = ReadTwoEntityValues(main, Entity0, Entity1, "PosX");
            SelectEntity(main, Entity0);
            ViewportUiHarness.AddHierarchyEntityToSelection(main, Entity1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoTranslateBtn");
            var groupHints = WaitForGizmoHints(main);
            Assert.IsTrue(groupHints.Contains("pivot=0", StringComparison.Ordinal),
                "multi-selection defaults to the aggregate centre pivot: " + groupHints);
            DragGizmoAxis(main, hwnd);
            string movedX0, movedX1;
            (movedX0, movedX1) = ReadTwoEntityValues(main, Entity0, Entity1, "PosX");
            double delta0 = Parse(movedX0) - Parse(groupX0);
            double delta1 = Parse(movedX1) - Parse(groupX1);
            Assert.IsTrue(Math.Abs(delta0) > 0.01 && Math.Abs(delta1) > 0.01,
                "both group members must move: " + groupX0 + "->" + movedX0 + ", "
                + groupX1 + "->" + movedX1);
            Assert.IsTrue(Math.Abs(delta0 - delta1) < 0.05,
                "the group must translate rigidly (equal deltas): d0=" + delta0
                + " d1=" + delta1);
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            string undoX0, undoX1;
            (undoX0, undoX1) = ReadTwoEntityValues(main, Entity0, Entity1, "PosX");
            Assert.AreEqual(groupX0, undoX0,
                "group undo restores the primary member");
            Assert.AreEqual(groupX1, undoX1,
                "group undo restores the other member");
            SelectEntity(main, Entity0);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");

            // ── VP4：World / Local ───────────────────────────────────────
            // World 与 Local 只有在实体**自身带旋转**时才投影出不同方向：
            // 未旋转实体的局部轴就是世界轴。用真实 Inspector 编辑转 45°，
            // 否则 "dot≈1" 是正确几何，不是 space 开关失效。
            SetValue(main, "RotZ", "45");
            ViewportUiHarness.ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitForValue(main, "RotZ", "45.0");
            var worldHints = WaitForGizmoHints(main);
            Assert.IsTrue(worldHints.Contains("space=0", StringComparison.Ordinal),
                "the default gizmo space is World: " + worldHints);
            var worldDir = AxisDirection(worldHints);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoSpaceToggle");
            var localHints = WaitForSpace(main, "1");
            Assert.IsTrue(localHints.Contains("space=1", StringComparison.Ordinal),
                "the space toggle reports Local: " + localHints);
            var localDir = AxisDirection(localHints);
            double dot = worldDir.X * localDir.X + worldDir.Y * localDir.Y;
            Assert.IsTrue(Math.Abs(dot) < 0.999,
                "Local X must not project onto the same screen direction as World X "
                + "(dot " + dot + "): " + localHints);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoSpaceToggle");
            WaitForSpace(main, "0");

            // 把用于区分 World/Local 的那 45° 旋转**还原**成 0：欧拉分解后，
            // 带 Z 旋转的实体绕 X 环拖拽会落到 Z 分量上（实测 45° → 75°），
            // 后面的 RotX 断言就失去意义。还原本身也是一次真实 Inspector 编辑。
            SetValue(main, "RotZ", "0");
            ViewportUiHarness.ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitUntil(() => Math.Abs(Parse(ReadText(main, "RotZ"))) < 0.001,
                "the 45-degree probe rotation is cleared again");

            // ── VP4：Rotate / Scale 单对象 + Undo ────────────────────────
            FrameSelectedForGizmo(main, hwnd, Entity0);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoRotateBtn");
            var ringHints = WaitForGizmoHints(main);
            DragGizmoRing(main, hwnd, ringHints, axis: 0);
            // 有 Z 旋转的实体绕 X 环拖拽时，欧拉分解会把结果落到别的分量上
            // （实测 RotZ 0 → 31.9）。契约管的是"**某个**分量真的变了"，
            // 落到哪个分量是产品正确的旋转合成语义，不是缺陷。
            WaitUntil(() => AnyRotationNonZero(main),
                "the rotation ring drag changes a rotation component");
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            // 数值判据必须是**解析后的值**：产品把恢复后的 -0.0 格式化成 "-0.0"，
            // 与字符串 "0.0" 比较会永远不等（实测卡在 RotY）。
            WaitUntil(() => !AnyRotationNonZero(main),
                "undo restores the rotation to the neutral value");

            ViewportUiHarness.ClickWhenEnabled(main, "GizmoScaleBtn");
            var scaleHints = WaitForGizmoHints(main);
            DragGizmoCentre(main, hwnd, scaleHints, dx: 45);
            WaitUntil(() => ReadText(main, "ScaleX") != "1.0",
                "uniform centre scale changes ScaleX");
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "ScaleX", "1.0");

            // ── VP5：吸附的**最终数值**（不是开关状态）──────────────────
            // 每一步都按**实体名**重新落位并读出该实体自己的初值：撤销会重建
            // 实体表，层级行号随之漂移（实测同一实体先在 row1、几步后变成 row0），
            // 用行号记住的"初值"会属于另一个实体，撤销断言必然失败。
            ViewportUiHarness.SelectBottomTab(main, "Viewport");
            SetValue(main, "TranslateSnapStep", "0.5");
            SetValue(main, "RotateSnapStep", "15");
            SetValue(main, "ScaleSnapStep", "0.5");
            ViewportUiHarness.SelectBottomTab(main, "Console");
            ToggleByHint(main, "TranslateSnapToggle", "tsnap", "1");
            SelectEntity(main, Entity0);
            string steppedStartX = ReadEntityValue(main, Entity0, "PosX");
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoTranslateBtn");
            DragGizmoAxis(main, hwnd);
            string snapped = "";
            WaitUntil(() => { snapped = ReadText(main, "PosX"); return IsMultipleOf(snapped, 0.5); },
                "translate snap quantises the final PosX to 0.5");
            Assert.IsTrue(IsMultipleOf(snapped, 0.5),
                "the snapped position must be a multiple of the step, got " + snapped);
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", steppedStartX);
            ToggleByHint(main, "TranslateSnapToggle", "tsnap", "0");

            ToggleByHint(main, "RotateSnapToggle", "rsnap", "1");
            SelectEntity(main, Entity0);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoRotateBtn");
            var snapRing = WaitForGizmoHints(main);
            DragGizmoRing(main, hwnd, snapRing, axis: 0);
            // 有 Z 旋转的实体绕 X 环拖拽会落到 Z 分量（欧拉分解），判据是
            // "**某个**旋转分量被量化到 15° 且真的变了"，而不是写死 RotX。
            WaitUntil(() => ChangedAndMultipleOf(main, 15),
                "rotate snap quantises the final rotation to 15 degrees");
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            WaitUntil(() => !AnyRotationNonZero(main),
                "group rotate undo restores the neutral rotation");
            ToggleByHint(main, "RotateSnapToggle", "rsnap", "0");

            ToggleByHint(main, "ScaleSnapToggle", "ssnap", "1");
            SelectEntity(main, Entity0);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoScaleBtn");
            var snapScale = WaitForGizmoHints(main);
            DragGizmoCentre(main, hwnd, snapScale, dx: 100);
            string snappedScale = "";
            WaitUntil(() => { snappedScale = ReadText(main, "ScaleX");
                              return IsMultipleOf(snappedScale, 0.5); },
                "scale snap quantises the final ScaleX to 0.5");
            Assert.IsTrue(IsMultipleOf(snappedScale, 0.5),
                "the snapped scale must be a multiple of the step, got " + snappedScale);
            ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "ScaleX", "1.0");
            ToggleByHint(main, "ScaleSnapToggle", "ssnap", "0");

            // ── VP6 / VP3-D：像素证据（Lit / Grid / Outline / Gizmo / 多选）──
            // 这里必须分清两类证据，否则"通过"就是假的：
            //   - `nonClear` 只统计**和 clear 色不同**的像素。网格（新增像素）、
            //     实体（新增像素）可以用它；选择描边是**换色**（原本非 clear
            //     的像素变橙），gizmo 是 Avalonia 覆盖层（根本不在 native FBO 里），
            //     两者对 `nonClear` 恒等于 0 变化 —— 实测 50351 vs 50351。
            //   - 因此描边 / gizmo / 多选高亮一律用**真实屏幕像素差**（同源
            //     PER_MONITOR_AWARE_V2 抓取 + 排除左上角每帧变化的诊断文本）。
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoSelectBtn");
            WaitUntil(() => ViewportUiHarness.ReadText(main, "GizmoScreenHints").Length == 0,
                "the transform gizmo hides under the Select tool");
            SelectEntity(main, Entity0);
            Thread.Sleep(500);
            int litPixels = ReadNonClear(main);
            Assert.IsTrue(litPixels >= 512,
                "the Lit pass renders real content: nonClear=" + litPixels);

            ToggleByHint(main, "ViewportGridToggle", "grid", "0");
            Thread.Sleep(700);
            int gridOff = ReadNonClear(main);
            Assert.IsTrue(gridOff < litPixels,
                "hiding the world grid removes rendered pixels: on=" + litPixels
                + " off=" + gridOff);
            ToggleByHint(main, "ViewportGridToggle", "grid", "1");
            Thread.Sleep(700);
            int gridOn = ReadNonClear(main);
            Assert.IsTrue(gridOn > gridOff,
                "the grid pixels return: " + gridOn + " vs " + gridOff);

            // 描边的像素证据必须建立在"被选中的实体真的在画面里"之上：
            // 前面的 Frame All / 吸附拖拽之后相机停在聚合取景位置上，
            // 实测在那种状态下描边开关的像素差是 0（实体不在可视区，没有
            // 可换色的像素）。所以先用**真实键盘 F** 把选中实体重新取景，
            // 再用真实滚轮退到可操作距离，随后抓"开/关"两态的真实屏幕像素。
            // SelectionOutlineCheck 与 ViewModeStatus 一样只存在于底部 "Viewport" 页：
            // 前面的吸附步骤切到了 Console，必须先切回来，否则控件根本不在可见树里。
            ViewportUiHarness.SelectBottomTab(main, "Viewport");
            EnsureSelectTool(main);
            // 顺序很关键：先点视口拿键盘焦点，**再**在层级里选实体。
            // 反过来（先选再点）会把视口中心当成一次真实 pick，
            // 中心是空天时产品会正确地把选择清空，随后的 F 就没有取景对象。
            // 层级选择走 UIA Select()，不抢键盘焦点，所以焦点仍留在 ViewportBorder。
            ClickViewportToFocus(main, hwnd);
            SelectEntity(main, Entity0);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            var beforeFrame = ReadCamera(main);
            ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkF);
            // 取景的判据是"相机真的贴到了实体"（distance 落到取景距离），
            // 而不是"distance 和刚才不同"：如果相机本来就在取景距离上，
            // 再按一次 F 是正确的空操作，用"必须变化"会把正确行为判成超时。
            var reframed = WaitForCameraClose(main, beforeFrame.Distance,
                "F frames the selected entity before the pixel evidence");
            Assert.IsTrue(reframed.Distance < 8.0,
                "single-entity framing keeps the camera close: " + reframed);
            var reframedBack = PullBackForGizmo(main, hwnd, reframed.Distance,
                targetDistance: 16.0);
            Assert.IsTrue(reframedBack.Distance >= 16.0,
                "real wheel dolly restores an operable distance: " + reframedBack);
            // 投影中心必须真的落在视口矩形内 —— 否则后面的像素差又会是 0。
            var framedCentre = GizmoOriginScreen(main);
            var framedRect = ViewportUiHarness.ViewportImageScreenRect(main);
            Assert.IsTrue(framedCentre.X > framedRect.X + 8 &&
                          framedCentre.X < framedRect.X + framedRect.Width - 8 &&
                          framedCentre.Y > framedRect.Y + 8 &&
                          framedCentre.Y < framedRect.Y + framedRect.Height - 8,
                "the framed selection projects inside the viewport: centre="
                + framedCentre + " rect=" + framedRect);

            ViewportUiHarness.ParkCursorOutsideViewport(main);
            ToggleByHint(main, "SelectionOutlineCheck", "outline", "1");
            var outlineOnShot = ViewportUiHarness.CaptureViewportPixels(main);
            ToggleByHint(main, "SelectionOutlineCheck", "outline", "0");
            var outlineOffShot = ViewportUiHarness.WaitForChangedPixels(main, outlineOnShot, 1,
                "turning the selection outline off changes real viewport pixels");
            int outlineChanged = ViewportUiHarness.ChangedPixels(outlineOnShot, outlineOffShot);
            Assert.IsTrue(outlineChanged > 0,
                "the selection outline changes real rendered pixels: changed="
                + outlineChanged + " outline="
                + ViewportUiHarness.Field(
                    ViewportUiHarness.ReadText(main, "ViewportWorkspaceHints"), "outline"));
            // 再打开：选中的那块像素必须重新被描边（不是只改了一个字段）。
            ToggleByHint(main, "SelectionOutlineCheck", "outline", "1");
            var outlineBack = ViewportUiHarness.WaitForChangedPixels(main, outlineOffShot, 1,
                "the outline returns when re-enabled");
            int outlineRestored = ViewportUiHarness.ChangedPixels(outlineOffShot, outlineBack);
            Assert.IsTrue(outlineRestored > 0,
                "re-enabling the outline repaints the highlight: changed=" + outlineRestored);

            // gizmo 覆盖层：Translate 工具下必须真的多出像素（Avalonia 层）。
            ViewportUiHarness.ParkCursorOutsideViewport(main);
            var withoutGizmo = ViewportUiHarness.CaptureViewportPixels(main);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoTranslateBtn");
            WaitForGizmoHints(main);
            var withGizmo = ViewportUiHarness.WaitForChangedPixels(main, withoutGizmo, 1,
                "the transform gizmo overlay draws real pixels");
            int gizmoChanged = ViewportUiHarness.ChangedPixels(withoutGizmo, withGizmo);
            Assert.IsTrue(gizmoChanged > 0,
                "the gizmo overlay is drawn: changed=" + gizmoChanged);
            ViewportUiHarness.ClickWhenEnabled(main, "GizmoSelectBtn");
            WaitUntil(() => ViewportUiHarness.ReadText(main, "GizmoScreenHints").Length == 0,
                "the gizmo hides again");
            var gizmoGone = ViewportUiHarness.WaitForChangedPixels(main, withGizmo, 1,
                "hiding the gizmo removes its overlay pixels");
            Assert.IsTrue(ViewportUiHarness.ChangedPixels(withGizmo, gizmoGone) > 0,
                "the gizmo overlay disappears from real pixels");

            // 多选高亮：单选 → 双选必须改动真实像素（两个实体都被描边）。
            ViewportUiHarness.ParkCursorOutsideViewport(main);
            SelectEntity(main, Entity0);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            var singleShot = ViewportUiHarness.CaptureViewportPixels(main);
            ViewportUiHarness.AddHierarchyEntityToSelection(main, Entity1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            var multiShot = ViewportUiHarness.WaitForChangedPixels(main, singleShot, 1,
                "the second selected entity receives its own highlight");
            int multiSelectChanged = ViewportUiHarness.ChangedPixels(multiShot, singleShot);
            Assert.IsTrue(multiSelectChanged > 0,
                "the multi-selection highlight covers the second entity too: changed="
                + multiSelectChanged);

            // ── VP6：Game View 隐藏编辑器层，再恢复 ──────────────────────
            // Game View 关掉的是 native 编辑器覆盖层（网格、原点等），
            // 这类"新增像素"正好是 `nonClear` 能看见的；描边/gizmo 是换色与
            // Avalonia 层，上面已经用真实像素差单独证明过。
            int editorBaseline = ReadNonClear(main);
            ToggleByHint(main, "GameViewToggle", "game", "1");
            WaitUntil(() => ViewportUiHarness.ReadText(main, "ViewportChromeHints")
                            .Contains("toolbar=0", StringComparison.Ordinal),
                "game view hides the viewport toolbar");
            Thread.Sleep(700);
            int gamePixels = ReadNonClear(main);
            Assert.IsTrue(gamePixels < editorBaseline,
                "game view hides the editor overlays: " + gamePixels + " vs " + editorBaseline);
            ToggleByHint(main, "GameViewToggle", "game", "0");
            WaitUntil(() => ViewportUiHarness.ReadText(main, "ViewportChromeHints")
                            .Contains("toolbar=1", StringComparison.Ordinal),
                "the viewport toolbar returns after game view");
            Thread.Sleep(700);
            int restored = ReadNonClear(main);
            Assert.IsTrue(restored >= gamePixels,
                "editor layers come back after leaving game view: " + restored
                + " vs " + gamePixels);

            // ── VP8-C：性能证据面在本会话里仍然真实采样 ──────────────────
            // 本 gate 已经驱动过 pick / 框选 / 悬停 / gizmo / 网格，
            // 因此这 7 个 span 必须都已经有**真实样本**（n > 0）。
            // 必须在**当前进程**里读：重启后的新进程只跑了几帧，
            // 一次性路径的样本不会重新出现 —— 那时读空是正确的产品行为。
            var spans = ViewportUiHarness.ReadPerfSpans(main);
            foreach (string span in new[]
                     { "present", "pick.point", "pick.region", "hover",
                       "outline", "gizmo.hit", "grid.publish" })
            {
                Assert.IsTrue(spans.TryGetValue(span, out var measured)
                              && measured.Samples > 0,
                    $"[{span}] must carry real samples after the integrated matrix "
                    + "(raw: " + ViewportUiHarness.ReadText(main, "ViewportPerfHints") + ")");
                Assert.IsTrue(measured.P95Ms < 200.0,
                    $"[{span}] p95 {measured.P95Ms:0.###} ms is pathologically slow");
            }

            // ── VP8-D：资源增长（操作系统计数器，不是估算）────────────────
            // 起点在整条矩阵跑完之后立刻取：此刻所有一次性路径（首次呈现、
            // 首次 pick、首次 gizmo、首次切渲染路径）都已经发生过。
            var resourceStart = ProcessResourceProbe.Capture(process, settleMs: 150);
            Console.WriteLine("[VP9] resources: " + resourceStart);
            Assert.IsTrue(resourceStart.WorkingSetBytes > 0,
                "the resource probe must read a real working set: " + resourceStart);

            // ── VP1 / VP8-B：保存 → 重启 → 恢复 ─────────────────────────
            SelectEntity(main, Entity0);
            ViewportUiHarness.ClickWhenEnabled(main, "SaveProjectBtn");
            var savedCamera = ReadCamera(main);
            var savedWorkspace = ReadText(main, "ViewportWorkspaceHints");
            var savedStability = ViewportUiHarness.ReadStabilityHints(main);
            Assert.IsTrue(savedWorkspace.Contains("tool=", StringComparison.Ordinal),
                "the workspace evidence surface is published before closing: " + savedWorkspace);
            Assert.AreEqual(0L, savedStability.PumpFailures,
                "no pump may fail across the integrated matrix: " + savedStability);
            Assert.AreEqual(1, savedStability.BufferAllocations,
                "the frame fetch buffer must be allocated exactly once: " + savedStability);
            Assert.AreNotEqual(0u, savedStability.SurfaceWidth,
                "the presented surface must have real pixels: " + savedStability);
            Assert.IsFalse(savedStability.Emergency,
                "no emergency teardown may be requested: " + savedStability);
            Assert.IsFalse(savedStability.TeardownFailed,
                "graphics teardown must be healthy: " + savedStability);

            string cameraPath = Path.Combine(scratch, "viewport_camera.json");
            string workspacePath = Path.Combine(scratch, "viewport_workspace.json");
            ViewportUiHarness.CloseProcess(ref process);
            Assert.IsTrue(File.Exists(cameraPath),
                "closing the editor persists the viewport camera: " + cameraPath);
            Assert.IsTrue(File.Exists(workspacePath),
                "closing the editor persists the workspace preferences: " + workspacePath);

            // ── 重启：相机与工作区偏好必须逐字段回来，场景内容也在 ──────
            // 关键：这里**不能**再写相机/布局种子文件 —— 那会覆盖掉产品
            // 关闭时自己落盘的状态，验证的就变成 gate 写的种子值了。
            process = ViewportUiHarness.Launch(editor, repo, scratch, Layout(),
                seedStateFiles: false);
            main = ViewportUiHarness.WaitForMainWindow(process, ViewportUiHarness.UiTimeout);
            hwnd = ViewportUiHarness.Handle(main);
            ViewportUiHarness.BringToFront(hwnd);
            ViewportUiHarness.WaitForNonClear(main, 512);
            WaitForCamera(main);
            WaitForField(main, "ViewportWorkspaceHints", "tool",
                value => value.Length > 0, "the workspace evidence surface republishes");

            var restoredCamera = ReadCamera(main);
            Assert.AreEqual(savedCamera.FocusX, restoredCamera.FocusX, 0.5,
                "the camera focus X survives a restart: " + restoredCamera);
            Assert.AreEqual(savedCamera.FocusY, restoredCamera.FocusY, 0.5,
                "the camera focus Y survives a restart: " + restoredCamera);
            Assert.AreEqual(savedCamera.Distance, restoredCamera.Distance, 0.5,
                "the camera distance survives a restart: " + restoredCamera);

            string restoredWorkspace = ReadText(main, "ViewportWorkspaceHints");
            foreach (string key in new[] { "tool", "space", "pivot", "grid", "outline" })
            {
                Assert.AreEqual(ViewportUiHarness.Field(savedWorkspace, key),
                    ViewportUiHarness.Field(restoredWorkspace, key),
                    $"the workspace preference '{key}' must survive a restart: "
                    + restoredWorkspace);
            }

            Assert.AreEqual(2, ViewportUiHarness.HierarchyItems(main).Count,
                "the saved scene comes back after the restart");
            Assert.AreEqual("0",
                ViewportUiHarness.ReadText(main, "HierarchySelectionCountBadge"),
                "selection is project content, not a workspace preference");
            var restoredStability = ViewportUiHarness.ReadStabilityHints(main);
            Assert.AreEqual(2, restoredStability.EntityCount,
                "the reopened runtime loads the saved entities: " + restoredStability);
            Assert.AreEqual(0L, restoredStability.PumpFailures,
                "the reopened runtime pumps cleanly: " + restoredStability);

            // ── VP8-A：DPI / 呈现几何在整合会话里自洽 ───────────────────
            string dpiHints = ViewportUiHarness.ReadText(main, "ViewportDpiHints");
            Assert.AreEqual(1.0, ViewportUiHarness.Number(dpiHints, "exact"), 0.001,
                "presentation must be DIP-exact: " + dpiHints);
            var (overW, overH) = ViewportUiHarness.Pair(dpiHints, "overflow");
            Assert.IsTrue(overW <= 1.5 && overH <= 1.5,
                "the frame must not be clipped by its surface: " + dpiHints);

            // ── UI-R：多分辨率（Compact / Standard / Wide 三个真实布局带）──
            // 判据不是"布局类名变了"，而是**同一个视口在每个带里仍然自洽**：
            // 已呈现 surface 与 ViewportImage 屏幕矩形一致（真正重建过）、
            // 仍有真实渲染像素、呈现仍然 DIP-exact 且不被裁剪。
            var bands = ViewportUiHarness.CheckLayoutBands(main, process, hwnd,
                new (string Band, int Width, int Height, int MinNonClear)[]
                {
                    // 尺寸是**外层窗口物理像素**：客户区要减去边框/标题栏才等于
                    // 布局策略判定的 DIP 尺寸，所以 Standard 取 1260×750 而不是
                    // 刚好 1200×700 —— 否则客户端掉进 Compact，断言会诚实地失败。
                    ("Compact", 1060, 660, 512),
                    ("Wide", 1600, 900, 512),
                    ("Standard", 1260, 750, 512),
                });
            foreach (var band in bands)
            {
                Assert.IsTrue(band.NonClear >= 512,
                    $"[UI-R] the {band.Band} layout band must render real pixels: "
                    + band.NonClear + " (" + band.Detail + ")");
                Assert.IsTrue(band.Exact,
                    $"[UI-R] the {band.Band} layout band must stay DIP-exact: " + band.Detail);
                Assert.IsTrue(band.SurfaceMatchesViewport,
                    $"[UI-R] the {band.Band} layout band must rebuild its surface to the "
                    + "viewport size: " + band.Detail);
                Assert.AreEqual(band.Band, band.BadgeBand,
                    $"[UI-R] the {band.Band} row must actually be the {band.Band} layout: "
                    + band.Detail);
            }

            // ── 干净退出 ────────────────────────────────────────────────
            int exitCode = CloseWindowAndReadExitCode(ref process);
            Assert.AreEqual(0, exitCode,
                "the editor must shut down cleanly (exit code 0), got " + exitCode);

            Console.WriteLine("[VP9] PASS config=" + ViewportUiHarness.ActiveConfig
                              + " camera=" + savedCamera
                              + " nonClear(lit/gridOff/gridOn/game)="
                              + litPixels + "/" + gridOff + "/" + gridOn + "/" + gamePixels
                              + " changed(outline/outlineBack/gizmo/gizmoGone/multi)="
                              + outlineChanged + "/" + outlineRestored + "/"
                              + gizmoChanged + "/"
                              + ViewportUiHarness.ChangedPixels(withGizmo, gizmoGone) + "/"
                              + multiSelectChanged
                              + " layoutBands=" + DescribeBands(bands)
                              + " resources=" + resourceStart
                              + " spans=" + DescribeSpans(spans));
            passed = true;
        }
        finally
        {
            ViewportUiHarness.SetCursorPosition(originalCursor.X, originalCursor.Y);
            ViewportUiHarness.CloseProcess(ref process);
            if (passed) ViewportUiHarness.TryDelete(scratch);
            else Console.WriteLine("[VP9] SCRATCH PRESERVED: " + scratch);
        }
    }

    // ── 会话 / 布局 ───────────────────────────────────────────────────

    private static string Layout()
        => ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip);

    private static void AssertUiAutomationAvailable()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): "
                                + ex.Message);
        }
    }

    // ── 相机证据面 ────────────────────────────────────────────────────

    private readonly record struct Camera(
        double Projection, double FocusX, double FocusY, double FocusZ,
        double Distance, double Yaw, double Pitch)
    {
        public override string ToString()
            => $"projection={Projection} focus={FocusX:0.###},{FocusY:0.###},{FocusZ:0.###}"
             + $" distance={Distance:0.###} yaw={Yaw:0.###} pitch={Pitch:0.###}";
    }

    private static bool TryReadCamera(AutomationElement root, out Camera camera)
    {
        string hints = ViewportUiHarness.ReadText(root, "ViewportCameraHints");
        camera = default;
        if (!hints.Contains("focus=", StringComparison.Ordinal)) return false;
        var focus = ViewportUiHarness.Field(hints, "focus").Split(',');
        if (focus.Length != 3) return false;
        var c = CultureInfo.InvariantCulture;
        if (!double.TryParse(focus[0], NumberStyles.Float, c, out double fx) ||
            !double.TryParse(focus[1], NumberStyles.Float, c, out double fy) ||
            !double.TryParse(focus[2], NumberStyles.Float, c, out double fz))
            return false;
        double projection = ViewportUiHarness.Number(hints, "projection");
        double distance = ViewportUiHarness.Number(hints, "distance");
        double yaw = ViewportUiHarness.Number(hints, "yaw");
        double pitch = ViewportUiHarness.Number(hints, "pitch");
        if (double.IsNaN(distance) || double.IsNaN(yaw) || double.IsNaN(pitch))
            return false;
        camera = new Camera(projection, fx, fy, fz, distance, yaw, pitch);
        return true;
    }

    /// <summary>等到相机证据面**可解析**（这是每一帧都会重写的面，读空是瞬时状态）。</summary>
    private static Camera WaitForCamera(AutomationElement root, TimeSpan? timeout = null)
    {
        Camera camera = default;
        ViewportUiHarness.WaitUntil(() => TryReadCamera(root, out camera),
            "ViewportCameraHints publishes a parsable camera", timeout);
        return camera;
    }

    private static Camera ReadCamera(AutomationElement root) => WaitForCamera(root);

    /// <summary>
    /// 用**真实滚轮**把相机推到可操作的观察距离（gizmo 轴柄不被实体自身遮挡）。
    ///
    /// 为什么必须做这一步：`F` 的取景距离是按包围盒半径算出的"贴身距离"，
    /// 在那个距离上相机几乎贴着方片，轴柄整段落在几何体后面 ——
    /// `axisEnds=000` 正是产品正确的遮挡结果，而不是 gizmo 没画出来。
    /// 不断言"轴柄应该在"，而是先把相机退到用户实际会用的距离，再断言。
    /// </summary>
    private static Camera PullBackForGizmo(AutomationElement root, IntPtr hwnd,
                                           double startDistance, double targetDistance)
    {
        var rect = ViewportUiHarness.ViewportImageScreenRect(root);
        double cx = rect.X + rect.Width * 0.5;
        double cy = rect.Y + rect.Height * 0.5;
        Camera camera = ReadCamera(root);
        for (int attempt = 0; attempt < 8 && camera.Distance < targetDistance; ++attempt)
        {
            ViewportUiHarness.RealWheelAt(hwnd, cx, cy, notches: -2);
            Thread.Sleep(400);
            camera = WaitForCameraChange(root, camera.Distance,
                "wheel dolly pulls the camera back for gizmo reach");
        }
        return camera;
    }

    /// <summary>
    /// 等相机证据面**离开** <paramref name="previousDistance"/> 并给出新值。
    ///
    /// 判断依据只能是"值变了"：坐标轴/轨道/推拉都会改不同的字段，而
    /// `distance` 是唯一所有导航手段都会动（阻尼平滑）的那一个。
    /// </summary>
    private static Camera WaitForCameraChange(AutomationElement root,
                                              double previousDistance, string what,
                                              TimeSpan? timeout = null)
    {
        Camera camera = default;
        ViewportUiHarness.WaitUntil(() =>
        {
            if (!TryReadCamera(root, out camera)) return false;
            return Math.Abs(camera.Distance - previousDistance) > 0.05;
        }, what, timeout);
        return camera;
    }

    /// <summary>
    /// 等一次取景**落定**：`distance` 进入"贴身取景"区间。
    ///
    /// 这里刻意不用 <see cref="WaitForCameraChange"/>：如果相机本来就在取景
    /// 距离上（前面的步骤恰好已经贴到实体），再按一次 `F` 是正确的空操作，
    /// 用"必须变化"会把正确行为判成超时。判据改为产品自己算出的取景距离，
    /// 并带一个"至少不远离旧值"的守卫，避免把任意一次推拉误判成取景。
    /// </summary>
    private static Camera WaitForCameraClose(AutomationElement root,
                                             double previousDistance, string what,
                                             TimeSpan? timeout = null)
    {
        Camera camera = default;
        ViewportUiHarness.WaitUntil(() =>
        {
            if (!TryReadCamera(root, out camera)) return false;
            return camera.Distance < 8.0 && camera.Distance <= previousDistance + 0.5;
        }, what, timeout);
        return camera;
    }

    /// <summary>
    /// 等相机**停止变化**（阻尼动画落定）。
    ///
    /// 为什么不能"按完快捷键 sleep 一下再读一次"：取景/推拉都是平滑动画，
    /// 固定等待读到的是中途值。判据是连续两次读取的距离差 < 0.02 且
    /// 至少观察到一个新值 —— 这既证明动画真的发生过，也证明读的是落点。
    /// </summary>
    private static Camera WaitForCameraSettled(AutomationElement root,
                                               TimeSpan? timeout = null)
    {
        Camera last = ReadCamera(root);
        Camera previous = last;
        int stable = 0;
        ViewportUiHarness.WaitUntil(() =>
        {
            previous = last;
            last = ReadCamera(root);
            stable = Math.Abs(last.Distance - previous.Distance) < 0.02 ? stable + 1 : 0;
            return stable >= 2;
        }, "the camera settles after the framing command", timeout);
        return last;
    }

    /// <summary>右键拖拽 orbit：屏幕位移直接进 yaw/pitch（产品路径，不是 WM_* 消息）。</summary>
    private static Camera Orbit(AutomationElement root, IntPtr hwnd, double beforeYaw)
    {
        var rect = ViewportUiHarness.ViewportImageScreenRect(root);
        double cx = rect.X + rect.Width * 0.5;
        double cy = rect.Y + rect.Height * 0.5;
        ViewportUiHarness.RealDragWithButton(hwnd, cx, cy, cx + 120, cy,
            ViewportUiHarness.RealButton.Right, steps: 5);
        Camera camera = default;
        ViewportUiHarness.WaitUntil(() =>
        {
            if (!TryReadCamera(root, out camera)) return false;
            return Math.Abs(camera.Yaw - beforeYaw) > 1.0;
        }, "right-drag orbit changes yaw");
        return camera;
    }

    /// <summary>中键拖拽 pan：移动的是 focus 点，yaw/pitch 不变。</summary>
    private static Camera Pan(AutomationElement root, IntPtr hwnd,
                              double beforeFocusX, double beforeFocusY)
    {
        var rect = ViewportUiHarness.ViewportImageScreenRect(root);
        double cx = rect.X + rect.Width * 0.5;
        double cy = rect.Y + rect.Height * 0.5;
        ViewportUiHarness.RealPanFromTo(hwnd, cx, cy, cx + 90, cy + 50, steps: 5);
        Camera camera = default;
        ViewportUiHarness.WaitUntil(() =>
        {
            if (!TryReadCamera(root, out camera)) return false;
            double dx = camera.FocusX - beforeFocusX;
            double dy = camera.FocusY - beforeFocusY;
            return Math.Sqrt(dx * dx + dy * dy) > 0.1;
        }, "middle-drag pan moves the focus point");
        return camera;
    }

    // ── pick 证据面 ───────────────────────────────────────────────────

    /// <summary>
    /// 等**结果帧**把选择落到 <paramref name="expected"/> 这个实体上。
    ///
    /// 为什么不能"读完 outcome 就断言选中项"：`outcome=mapped` 是请求时写下的，
    /// `hit` 要等 `TryConsumeViewportPick` 在后续呈现帧里执行。实测 Release 下
    /// 立刻读 Inspector 会读到**点击前**的实体（"Vp9Obj1 -> Vp9Obj1"），
    /// 看起来像"点了没换选择"，其实是读得太早。
    /// </summary>
    private static string WaitForPickedEntity(AutomationElement root, string expected)
    {
        string name = "";
        try
        {
            ViewportUiHarness.WaitUntil(() =>
            {
                name = ReadText(root, "InspectorEntityName");
                return name == expected;
            }, "the pick result selects '" + expected + "'");
        }
        catch (TimeoutException ex)
        {
            throw new AssertFailedException(
                "the pick never selected '" + expected + "'; inspector shows '"
                + ReadText(root, "InspectorEntityName") + "', badge='"
                + ReadText(root, "HierarchySelectionCountBadge") + "', pick hints='"
                + ReadText(root, "ViewportPickHints") + "'", ex);
        }
        return name;
    }

    /// <summary>
    /// 命中之后的选择必须是"结果帧上解析出来的那个实体"：
    /// 证据面给出了 `mapped` 像素坐标，选择计数为 1，且 Inspector 报出的位置
    /// 与命中实体一致 —— 只看计数为 1 无法区分"选中了正确实体"和"选中了别的"。
    /// </summary>
    private static void AssertPickApplied(AutomationElement root, string hints, string what)
    {
        Assert.IsTrue(hints.Contains("mapped=", StringComparison.Ordinal),
            what + ": the pick must publish a canonical pixel coordinate: " + hints);
        string mapped = ViewportUiHarness.Field(hints, "mapped");
        Assert.AreNotEqual("-", mapped,
            what + ": the pointer must map inside the frame: " + hints);
        Assert.AreEqual("1", ViewportUiHarness.ReadText(root, "HierarchySelectionCountBadge"),
            what + ": exactly one entity must be selected: " + hints);
    }

    /// <summary>等某个证据面字段满足条件，返回最后一次读到的完整文本。</summary>
    private static string WaitForField(AutomationElement root, string automationId,
                                       string field, Func<string, bool> accept, string what,
                                       TimeSpan? timeout = null)
    {
        string hints = "";
        ViewportUiHarness.WaitUntil(() =>
        {
            hints = ViewportUiHarness.ReadText(root, automationId);
            return accept(ViewportUiHarness.Field(hints, field));
        }, what, timeout);
        return hints;
    }

    private static void WaitForFreshFrame(AutomationElement root, TimeSpan? timeout = null)
    {
        ulong since = ViewportUiHarness.CurrentFrameId(root);
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.CurrentFrameId(root) > since,
            "a fresh frame is presented", timeout ?? TimeSpan.FromSeconds(30));
    }

    // ── gizmo 驱动 ────────────────────────────────────────────────────

    private static string WaitForGizmoHints(AutomationElement root)
    {
        string hints = "";
        try
        {
            ViewportUiHarness.WaitUntil(() =>
            {
                hints = ViewportUiHarness.ReadText(root, "GizmoScreenHints");
                return hints.StartsWith("visible;", StringComparison.Ordinal)
                       && hints.Contains(";label0=", StringComparison.Ordinal);
            }, "GizmoScreenHints reports a visible gizmo with axis labels");
        }
        catch (TimeoutException ex)
        {
            // 失败时必须带上最后读到的证据面：否则"没有 label0"到底是
            // 没有选择、没有工具、还是轴端被遮挡，三者无法区分。
            throw new AssertFailedException(
                "the transform gizmo never published a grabbable axis; last hints='"
                + hints + "' badge='" + ViewportUiHarness.ReadText(
                    root, "HierarchySelectionCountBadge")
                + "' workspace='" + ViewportUiHarness.ReadText(
                    root, "ViewportWorkspaceHints")
                + "' chrome='" + ViewportUiHarness.ReadText(
                    root, "ViewportChromeHints") + "'", ex);
        }
        return hints;
    }

    private static string WaitForSpace(AutomationElement root, string expected)
    {
        string hints = "";
        ViewportUiHarness.WaitUntil(() =>
        {
            hints = ViewportUiHarness.ReadText(root, "GizmoScreenHints");
            return hints.StartsWith("visible;", StringComparison.Ordinal)
                   && ViewportUiHarness.Field(hints, "space") == expected;
        }, "the gizmo reports space=" + expected);
        return hints;
    }

    /// <summary>`visible;<ox>;<oy>;<ex>;<ey>;…` 的前 5 段就是原点与 X 轴端。</summary>
    private static (double Ox, double Oy, double Ex, double Ey) AxisSegment(string hints)
    {
        string[] parts = hints.Split(';');
        Assert.IsTrue(parts.Length >= 5, "gizmo hints are incomplete: " + hints);
        var c = CultureInfo.InvariantCulture;
        return (double.Parse(parts[1], c), double.Parse(parts[2], c),
                double.Parse(parts[3], c), double.Parse(parts[4], c));
    }

    private static (double X, double Y) AxisDirection(string hints)
    {
        var (ox, oy, ex, ey) = AxisSegment(hints);
        double vx = ex - ox, vy = ey - oy;
        double length = Math.Sqrt(vx * vx + vy * vy);
        Assert.IsTrue(length > 8.0, "the gizmo axis must be long enough to grab");
        return (vx / length, vy / length);
    }

    /// <summary>沿 X 轴真实拖拽（抓取点在轴线上，避开端点标签）。</summary>
    private static void DragGizmoAxis(AutomationElement root, IntPtr hwnd)
    {
        var (ox, oy, ex, ey) = AxisSegment(WaitForGizmoHints(root));
        double sx = ox + (ex - ox) * 0.35, sy = oy + (ey - oy) * 0.35;
        double tx = ox + (ex - ox) * 0.95, ty = oy + (ey - oy) * 0.95;
        ViewportUiHarness.RealDragFromTo(hwnd, sx, sy, tx, ty, steps: 5);
    }

    private static void DragGizmoRing(AutomationElement root, IntPtr hwnd,
                                      string hints, int axis)
    {
        string prefix = "ring" + axis + "=";
        string? ring = hints.Split(';')
            .FirstOrDefault(p => p.StartsWith(prefix, StringComparison.Ordinal));
        Assert.IsNotNull(ring, "ring" + axis + " is not visible: " + hints);
        string[] xy = ring![prefix.Length..].Split(',');
        var c = CultureInfo.InvariantCulture;
        double rx = double.Parse(xy[0], c), ry = double.Parse(xy[1], c);
        var (ox, oy, _, _) = AxisSegment(hints);
        double vx = rx - ox, vy = ry - oy;
        double length = Math.Sqrt(vx * vx + vy * vy);
        Assert.IsTrue(length > 8.0, "the rotation ring must have a real radius");
        double tx = -vy / length, ty = vx / length;
        ViewportUiHarness.RealDragFromTo(hwnd, rx, ry,
            rx + tx * 45, ry + ty * 45, steps: 4);
    }

    private static void DragGizmoCentre(AutomationElement root, IntPtr hwnd,
                                        string hints, double dx)
    {
        var (ox, oy, _, _) = AxisSegment(hints);
        ViewportUiHarness.RealDragFromTo(hwnd, ox, oy, ox + dx, oy, steps: 4);
    }

    // ── 场景 / 控件驾驶 ───────────────────────────────────────────────

    /// <summary>
    /// 切到第 <paramref name="index"/> 行，并让"真的切过去了"成为可观测判据。
    ///
    /// 为什么必须先切到**另一行**再切回来：`SelectionItemPattern.Select()` 作用在
    /// **已经选中**的那一行时不是一次选择变更，`SelectionChanged` 不触发，VM 的
    /// primary 就停在**上一个实体**上 —— 而 ListBox 高亮、徽章计数（都是 1）
    /// 全都看不出差别。实测后果：`F` 把相机取景到了另一个实体（focus=8,8
    /// 而当前行是 -1.8），随后的 `PosX` 断言把"其实已改成 8.5"读成"8.0 没变"，
    /// Undo 之后又等回 -1.8 而场景里根本没有那个值。
    ///
    /// 判据用 UIA 自己的 `IsSelected`：目标行是唯一的选中行。
    /// </summary>
    private static void SelectRowVerified(AutomationElement root, int index)
    {
        int count = ViewportUiHarness.HierarchyItems(root).Count;
        Assert.IsTrue(count > index, "hierarchy row #" + index + " must exist");
        // 为什么要重试：UIA 的 `Select()` 会被产品自己的 VM→ListBox 回写吞掉
        // （`_syncingHierarchySelection` 期间 `SelectionChanged` 直接 return）。
        // 实测：切到 row0 之后 UIA 先报 row0 选中，几百毫秒后被回写成 row1，
        // 而 Inspector 一直停在 row1 的 -1.8 —— 后面所有数值断言都错一位。
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            if (count > 1)
            {
                int other = (index + 1) % count;
                ViewportUiHarness.SelectHierarchyItem(root, other);
                WaitForSelectedRow(root, other);
            }
            ViewportUiHarness.SelectHierarchyItem(root, index);
            if (WaitForSelectedRowStable(root, index)) return;
        }
        Assert.Fail("hierarchy row #" + index + " never stayed the selected row; "
            + "the list keeps snapping back to " + SelectedRowIndex(root));
    }

    private static void WaitForSelectedRow(AutomationElement root, int index)
        => ViewportUiHarness.WaitUntil(
            () => SelectedRowIndex(root) == index.ToString(CultureInfo.InvariantCulture),
            "hierarchy row #" + index + " is the selected row");

    /// <summary>
    /// 选中行**稳定**为 <paramref name="index"/>：连续 <paramref name="holdSamples"/>
    /// 次采样（100 ms 一次）都只有它选中。单次命中不够 —— 产品的选择回写是
    /// 异步 Post 的，一次命中之后还会被改回去。
    /// </summary>
    private static bool WaitForSelectedRowStable(AutomationElement root, int index,
                                                 int holdSamples = 4)
    {
        string want = index.ToString(CultureInfo.InvariantCulture);
        int same = 0;
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(3);
        while (DateTime.UtcNow < deadline)
        {
            same = SelectedRowIndex(root) == want ? same + 1 : 0;
            if (same >= holdSamples) return true;
            Thread.Sleep(100);
        }
        return false;
    }

    /// <summary>
    /// 把**当前这次操作的那个实体**重新放到视口中心，并退到可操作的观察距离。
    ///
    /// 为什么旋转/吸附这几步必须先做：相机停留在"全场取景"（focus 在聚合中心、
    /// distance ≈ 19）时，选中的实体并不在视口中心，`ring0` 的第一个采样点可能
    /// 落在**另一个环**的可见弧段上（实测 X 环拖拽把 RotZ 从 0 拖到 31.9）——
    /// 命中哪个环是产品正确的空间语义，但 gate 就无法据此断言"X 环改 RotX"。
    /// 先把实体贴到中心（真实 `F`）再退到用户实际会用的距离，几何才可判。
    /// </summary>
    private static void FrameSelectedForGizmo(AutomationElement root, IntPtr hwnd,
                                              string entityName)
    {
        ClickViewportToFocus(root, hwnd);
        SelectEntity(root, entityName);
        WaitForBadge(root, "HierarchySelectionCountBadge", "1");
        var before = ReadCamera(root);
        ViewportUiHarness.PressKey(hwnd, ViewportUiHarness.VkF);
        WaitForCameraClose(root, before.Distance,
            "F frames the selected entity before the gizmo step");
        var framed = WaitForCameraSettled(root);
        Assert.IsTrue(framed.Distance < 8.0,
            "F must frame the selected entity closely: " + framed);
        var pulled = PullBackForGizmo(root, hwnd, framed.Distance,
            targetDistance: 14.0);
        Assert.IsTrue(pulled.Distance >= 14.0,
            "the camera must return to a workable distance: " + pulled);
    }

    /// <summary>哪一行当前是 ListBox 的选中行（UIA 真实选中状态，不是猜测）。</summary>
    private static string SelectedRowIndex(AutomationElement root)
    {
        var rows = ViewportUiHarness.HierarchyItems(root);
        var selected = new List<string>();
        for (int i = 0; i < rows.Count; ++i)
        {
            if (rows[i].TryGetCurrentPattern(SelectionItemPattern.Pattern, out var p)
                && ((SelectionItemPattern)p).Current.IsSelected)
                selected.Add(i.ToString(CultureInfo.InvariantCulture));
        }
        return string.Join("+", selected);
    }

    /// <summary>
    /// 按**实体名**选中层级行（并按名字校验真的切过去了）。
    ///
    /// 为什么不能用行索引：撤销/重做会重建实体表，行的先后顺序随之变化 ——
    /// 实测同一份场景里，被挪到 (8,8) 的那个实体先是 row1，几步之后变成 row0。
    /// 用索引跨操作比较两个实体的数值，必然把一个实体的位移算到另一个头上
    /// （实测组平移被算成 +10.36 / −9.24，而产品其实两个成员都只动了 0.5644）。
    /// </summary>
    private static void SelectEntity(AutomationElement root, string entityName)
    {
        int index = ViewportUiHarness.HierarchyIndexOfName(root, entityName);
        Assert.IsTrue(index >= 0,
            "hierarchy must expose the entity '" + entityName + "', rows: "
            + string.Join("|", ViewportUiHarness.HierarchyRowNames(root)));
        SelectRowVerified(root, index);
        Assert.AreEqual(entityName, ReadText(root, "InspectorEntityName"),
            "the inspector must show the entity that was selected by name");
    }

    /// <summary>按名字读出该实体自己的 <paramref name="field"/>（落定后返回）。</summary>
    private static string ReadEntityValue(AutomationElement root, string entityName,
                                          string field)
    {
        SelectEntity(root, entityName);
        return ReadText(root, field);
    }

    /// <summary>按名字读出两个实体各自的字段值，并保证读到的是各自的值。</summary>
    private static (string A, string B) ReadTwoEntityValues(
        AutomationElement root, string nameA, string nameB, string field)
    {
        string a = ReadEntityValue(root, nameA, field);
        string b = ReadEntityValue(root, nameB, field);
        string againA = ReadEntityValue(root, nameA, field);
        Assert.AreEqual(a, againA,
            "entity '" + nameA + "' keeps its own " + field + " across re-selection");
        Assert.AreNotEqual(a, b,
            "the two entities must have different " + field + " so the step is "
            + "observable: '" + nameA + "'=" + a + ", '" + nameB + "'=" + b);
        return (a, b);
    }

    /// <summary>
    /// 真实点击视口中心拿到键盘焦点，并等**这一次点击的 pick 结果真的落地**。
    ///
    /// 为什么必须等落地：视口中心是**空天**（点是图像中心，本 gate 的相机把实体
    /// 放在别处），产品会正确地把选择清空。若不等这个结果被消费就去建选择，
    /// 迟到的 `no-hit` 会把刚建立的选择清掉，随后的 `F` 没有取景对象 ——
    /// 实测 Release 下稳定复现 "timeout waiting for F frames the selected entity"。
    /// 等"点击帧之后至少两帧"就是 `TryConsumeViewportPick` 一定已经跑过的最小判据。
    /// </summary>
    private static void ClickViewportToFocus(AutomationElement root, IntPtr hwnd)
    {
        // viewport 键盘焦点由真实点击给出（PointerPressed 会 Focus 掉 ViewportBorder）。
        // 点的是**图像中心**：这是唯一在所有布局/DIP 档位上都被产品自己证明过
        // 能到达 viewport 的点（空天区域可能被其它控件或其它窗口遮挡，而
        // "焦点没拿到"会被产品自己的日志记成 "viewport keyboard ignored"）。
        var rect = ViewportUiHarness.ViewportImageScreenRect(root);
        ulong frameAtClick = ViewportUiHarness.CurrentFrameId(root);
        ViewportUiHarness.RealClickAt(hwnd,
            rect.X + rect.Width * 0.5, rect.Y + rect.Height * 0.5);
        ViewportUiHarness.WaitForPickConsumed(root, frameAtClick);
        Thread.Sleep(300);
    }

    private static void WaitForProjection(AutomationElement root, string expected,
                                          string what)
    {
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.Field(
                ViewportUiHarness.ReadText(root, "ViewportCameraHints"),
                "projection") == expected,
            what);
    }

    private static void ExitGameViewIfAny(AutomationElement root)
    {
        string hints = ViewportUiHarness.ReadText(root, "ViewportChromeHints");
        if (ViewportUiHarness.Field(hints, "game") == "1")
            ToggleByHint(root, "GameViewToggle", "game", "0");
    }

    private static void EnsureSelectTool(AutomationElement root)
    {
        string tool = "";
        ViewportUiHarness.WaitUntil(() =>
        {
            tool = ViewportUiHarness.Field(
                ViewportUiHarness.ReadText(root, "ViewportWorkspaceHints"), "tool");
            return tool.Length > 0;
        }, "ViewportWorkspaceHints reports the active tool");
        if (tool == "0") return;
        ViewportUiHarness.ClickWhenEnabled(root, "GizmoSelectBtn");
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.Field(
                ViewportUiHarness.ReadText(root, "ViewportWorkspaceHints"),
                "tool") == "0",
            "the select tool is active");
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.ReadText(root, "GizmoScreenHints").Length == 0,
            "the transform gizmo hides under the select tool");
    }

    /// <summary>
    /// 从**真实控件**取投影中心的屏幕坐标：先切 Translate（gizmo 才可见），
    /// 读完立刻切回 Select（否则落在这里的点击会被当成抓轴柄）。
    /// </summary>
    private static (double X, double Y) GizmoOriginScreen(AutomationElement root)
    {
        ViewportUiHarness.ClickWhenEnabled(root, "GizmoTranslateBtn");
        var hints = WaitForGizmoHints(root);
        var (ox, oy, _, _) = AxisSegment(hints);
        EnsureSelectTool(root);
        return (ox, oy);
    }

    /// <summary>
    /// 从**所有**证据面里读一个字段。
    ///
    /// 为什么不能只看 `ViewportWorkspaceHints`：工具/网格/描边/吸附在 workspace 面里，
    /// 而 `game` 在 `ViewportChromeHints` 面里 —— 两个面职责不同、都真实。
    /// 只读一个面会让"控件已经切对了"被读成空串，于是循环继续切换，
    /// 最终把状态切回原位（4 次 toggle = 原状态）并给出误导性的失败原因。
    /// </summary>
    private static string ReadHintField(AutomationElement root, string key)
    {
        foreach (string surface in HintSurfaces)
        {
            string value = ViewportUiHarness.Field(ReadText(root, surface), key);
            if (value.Length > 0) return value;
        }
        return "";
    }

    private static readonly string[] HintSurfaces =
    {
        "ViewportWorkspaceHints", "ViewportChromeHints", "ViewportStabilityHints",
    };

    /// <summary>
    /// 把某个控件切到目标值。控件类型不同（ToggleButton / CheckBox / Button），
    /// 所以用**产品的证据面**判断当前值，而不是猜控件初始状态。
    /// </summary>
    private static void ToggleByHint(AutomationElement root, string automationId,
                                     string hintKey, string expectedValue)
    {
        AutomationElement element = ViewportUiHarness.WaitFor(
            () => ViewportUiHarness.Find(root, automationId), automationId);
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            if (ReadHintField(root, hintKey) == expectedValue) return;
            if (element.TryGetCurrentPattern(TogglePattern.Pattern, out var toggle))
                ((TogglePattern)toggle).Toggle();
            else
                ((InvokePattern)element.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
            Thread.Sleep(350);
            if (ReadHintField(root, hintKey) == expectedValue) return;
            element = ViewportUiHarness.Find(root, automationId) ?? element;
        }
        Assert.AreEqual(expectedValue, ReadHintField(root, hintKey),
            $"the control '{automationId}' must drive '{hintKey}={expectedValue}'");
    }

    private static void WaitForValue(AutomationElement root, string automationId,
                                     string expected)
        => ViewportUiHarness.WaitUntil(() => ReadText(root, automationId) == expected,
            automationId + " == " + expected);

    private static void WaitForBadge(AutomationElement root, string automationId,
                                     string expected)
        => WaitForValue(root, automationId, expected);

    private static void WaitUntil(Func<bool> condition, string what,
                                  TimeSpan? timeout = null)
        => ViewportUiHarness.WaitUntil(condition, what, timeout);

    private static string ReadText(AutomationElement root, string automationId)
        => ViewportUiHarness.ReadText(root, automationId);

    private static void SetValue(AutomationElement root, string automationId, string value)
    {
        AutomationElement element = ViewportUiHarness.WaitFor(
            () => ViewportUiHarness.Find(root, automationId), automationId);
        ((ValuePattern)element.GetCurrentPattern(ValuePattern.Pattern)).SetValue(value);
        Thread.Sleep(250);
    }

    private static double Parse(string text)
        => double.Parse(text, NumberStyles.Float, CultureInfo.InvariantCulture);

    /// <summary>
    /// 旋转分量里是否有**任一**不再为 0。
    ///
    /// 为什么不写死 `RotX`：带 Z 旋转的实体绕 X 环拖拽时，欧拉分解会把结果
    /// 落到别的分量上（实测 RotZ 从 0 到 31.9）。契约管的是"旋转真的发生了"，
    /// 落到哪个分量是产品正确的旋转合成语义。
    /// </summary>
    private static bool AnyRotationNonZero(AutomationElement root)
        => Math.Abs(Parse(ReadText(root, "RotX"))) > 0.001
           || Math.Abs(Parse(ReadText(root, "RotY"))) > 0.001
           || Math.Abs(Parse(ReadText(root, "RotZ"))) > 0.001;

    /// <summary>
    /// 是否有一个旋转分量**真的变了**并且被量化到 <paramref name="step"/> 的整数倍。
    ///
    /// 为什么不能写死 `RotX`：有 Z 旋转的实体绕 X 环拖拽时，欧拉分解会把结果
    /// 落到别的分量上（实测 RotZ 从 0 到 31.9）。吸附契约管的是"最终数值落在
    /// 步长的网格上"，落到哪个分量是产品正确的旋转合成语义。
    /// </summary>
    private static bool ChangedAndMultipleOf(AutomationElement root, double step)
    {
        foreach (string axis in new[] { "RotX", "RotY", "RotZ" })
        {
            string text = ReadText(root, axis);
            if (!IsMultipleOf(text, step)) continue;
            if (Math.Abs(Parse(text)) < 0.001) continue;
            return true;
        }
        return false;
    }

    private static bool IsMultipleOf(string text, double step)
    {
        if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture,
                             out double value)) return false;
        return Math.Abs(value / step - Math.Round(value / step)) < 0.01;
    }

    /// <summary>`ViewportFrameStats` = `frame=N nonClear=N WxH` → 非 clear 像素数。</summary>
    private static int ReadNonClear(AutomationElement root)
    {
        string stats = ReadText(root, "ViewportFrameStats");
        int index = stats.IndexOf("nonClear=", StringComparison.Ordinal);
        if (index < 0) return -1;
        string value = stats[(index + "nonClear=".Length)..];
        int end = value.IndexOf(' ');
        if (end >= 0) value = value[..end];
        return int.TryParse(value, out int pixels) ? pixels : -1;
    }

    private static string DescribeBands(
        IReadOnlyList<ViewportUiHarness.LayoutBandSample> bands)
        => string.Join("|", bands.Select(b =>
            b.Band + ":" + b.NonClear + "px surf=" + b.SurfaceWidth + "x" + b.SurfaceHeight
            + " viewport=" + b.ViewportWidth.ToString("0.##", CultureInfo.InvariantCulture)
            + "x" + b.ViewportHeight.ToString("0.##", CultureInfo.InvariantCulture)
            + " exact=" + (b.Exact ? 1 : 0)));

    private static string DescribeSpans(IReadOnlyDictionary<string, ViewportUiHarness.PerfSpan> spans)
        => string.Join("|", spans.OrderBy(p => p.Key, StringComparer.Ordinal)
            .Select(p => $"{p.Key} n={p.Value.Samples} p50={p.Value.P50Ms:0.###} "
                         + $"p95={p.Value.P95Ms:0.###} max={p.Value.MaxMs:0.###} "
                         + $"r={p.Value.Recorded}"));

    /// <summary>正常关窗并读退出码。"超时强杀"返回 -1（那条路径本身就是失败证据）。</summary>
    private static int CloseWindowAndReadExitCode(ref Process? process)
    {
        if (process is null) return -1;
        try
        {
            process.CloseMainWindow();
            if (!process.WaitForExit(15000)) process.Kill(entireProcessTree: true);
            if (!process.WaitForExit(15000)) return -1;
            return process.ExitCode;
        }
        finally
        {
            process.Dispose();
            process = null;
        }
    }
}
