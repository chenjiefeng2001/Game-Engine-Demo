using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Text;
using System.Text.Json;
using System.ComponentModel;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using Avalonia.Threading;
using Avalonia.Media;
using AvaloniaEditor.Hierarchy;
using AvaloniaEditor.Diagnostics;
using AvaloniaEditor.Viewport;
using ViewportProjectionType = AvaloniaEditor.Viewport.ViewportProjection;
using AvaloniaEditor.Native;
using AvaloniaEditor.Services;

namespace AvaloniaEditor.ViewModels;

/// <summary>GL 依赖编辑的异步状态机：submitted ≠ executed。</summary>
public enum PendingEditStatus
{
    /// <summary>没有在途的 pending edit。</summary>
    Idle,
    /// <summary>native 已受理，等待下一次 pump 帧内执行。</summary>
    Submitted,
    /// <summary>帧内执行成功（此时才允许报告“完成”）。</summary>
    Executed,
    /// <summary>帧内执行失败（诊断经 ScriptError / Console / StatusBar 呈现）。</summary>
    Failed,
}

/// <summary>P1-C 单向依赖：View → ViewModel → EditorHostService(Session ABI) → Engine。
/// 禁止 View 直接触碰 native 句柄或引擎对象。</summary>
public sealed class MainViewModel : INotifyPropertyChanged, IDisposable
{
    private readonly EditorHostService _host;

    internal EditorHostService Host => _host;
    public ViewportState Viewport { get; } = new();
    public ViewportInteractionState ViewportInteraction { get; } = new();
    public ViewportCapabilities ViewportCapabilitySet { get; } =
        ViewportCapabilities.Baseline;

    public ObservableCollection<EntityVm> Entities { get; } = new();
    public ObservableCollection<EntityVm> AllEntities { get; } = new();
    public ObservableCollection<HierarchyNodeVm> HierarchyRoots { get; } = new();
    private readonly HashSet<ulong> _collapsedHierarchy = new();
    public ObservableCollection<HierarchyNodeVm> HierarchyRows { get; } = new();
    public ObservableCollection<AssetVm> Assets { get; } = new();
    public ObservableCollection<string> ConsoleLines { get; } = new();

    // T-6-A/D-2/D-4：原始缓存有上限；UI 绑定的是过滤后的派生视图。
    internal const int ConsoleCapacity = 10_000;
    public ObservableCollection<string> ConsoleView { get; } = new();
    private string _consoleFilter = string.Empty;
    public string ConsoleFilter
    {
        get => _consoleFilter;
        set
        {
            string normalized = (value ?? string.Empty).Trim();
            if (!Set(ref _consoleFilter, normalized)) return;
            RebuildConsoleView();
        }
    }
    internal int ConsoleTrimmedCount { get; private set; }
    internal long EngineLogDroppedCount { get; private set; }

    public bool HasEntities => Entities.Count > 0;
    public bool HasAssets => Assets.Count > 0;
    public bool HasConsoleLines => ConsoleLines.Count > 0;

    private EntityVm? _selectedEntity;
    public EntityVm? SelectedEntity
    {
        get => _selectedEntity;
        set
        {
            if (!Set(ref _selectedEntity, value)) return;
            if (value is not null && value.SceneId != 0)
                SelectedHierarchyNode = FindNode(value.SceneId);
            RefreshInspectorFromSession();
            Raise(nameof(HasSelection));
        }
    }

    /// <summary>
    /// Commit C1：VM 内部（选择意图解析 / 集合刷新）改写选择的**唯一**入口。
    ///
    /// 之前这些路径直接写 <c>_selectedEntity</c> 字段，理由是"避免 SelectedEntity
    /// setter 重入刷新"（setter 会无条件 RefreshInspectorFromSession，而刷新路径
    /// 已经自己刷过）。代价是**不发 PropertyChanged**：模型选中了新实体，
    /// 而 OneWay 绑定的 Hierarchy 列表还高亮着旧项 —— 模型对、控件错。
    ///
    /// 这里把两件事分开：刷新由调用方决定（<paramref name="refreshInspector"/>），
    /// 通知由本方法统一负责。值相等（record 值语义）时不发通知，因此"同一次选择
    /// 变更"恰好一次通知，不会因为 ListBox 回写而产生风暴。
    /// </summary>
    private void SetSelectedEntityCore(EntityVm? hit, bool refreshInspector,
                                       bool forceNotify = false)
    {
        bool changed = forceNotify || !Equals(_selectedEntity, hit);
        _selectedEntity = hit;
        if (refreshInspector) RefreshInspectorFromSession();
        if (!changed) return;
        Raise(nameof(SelectedEntity));
        Raise(nameof(HasSelection));
    }

    public bool HasSelection => _selectedEntity is not null;
    private readonly HierarchySelectionService _hierarchySelection = new();
    public IReadOnlySet<ulong> SelectedSceneEntityIds => _hierarchySelection.SelectedEntityIds;
    public int HierarchySelectionCount => _hierarchySelection.SelectedEntityIds.Count;
    public bool HasMultipleSelection => HierarchySelectionCount > 1;
    public ulong PrimarySelectedSceneEntityId => _hierarchySelection.PrimaryEntityId;

    public bool TryGetEntityWorldTransform(
        ulong entityId, out ViewportWorldTransform world,
        out ViewportWorldTransform parentWorld)
        => TryGetEntityTransformContext(entityId, out _, out world, out parentWorld);

    public bool TryGetEntityTransformContext(
        ulong entityId, out float[] localTransform,
        out ViewportWorldTransform world,
        out ViewportWorldTransform parentWorld)
    {
        localTransform = Array.Empty<float>();
        world = ViewportWorldTransform.Identity;
        parentWorld = ViewportWorldTransform.Identity;
        if (entityId == 0) return false;
        localTransform = _host.GetEntityTransformById(entityId);
        if (localTransform.Length < 9) return false;
        ulong parentId = _host.GetEntityParentId(entityId);
        if (parentId != 0 && parentId != entityId)
            TryGetWorldTransform(parentId, out parentWorld, 0);
        world = ViewportTransformMath.Compose(parentWorld, localTransform);
        return true;
    }

    public IReadOnlyList<ulong> TopLevelSelectedSceneEntityIds()
        => ViewportGizmoMath.TopLevelSelection(
            _hierarchySelection.SelectedEntityIds,
            id => _host.GetEntityParentId(id));

    public void UpdateHierarchySelection(IReadOnlyList<HierarchyNodeVm> nodes,
                                          HierarchyNodeVm? primary)
    {
        var ids = nodes.Select(n => n.SceneId).Where(id => id != 0).ToList();
        _hierarchySelection.SetSelection(ids, primary?.SceneId ?? 0);
        SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
    }

    public void SelectViewportEntity(ulong sceneId, bool additive, bool toggle)
    {
        if (sceneId == 0) return;
        if (toggle) _hierarchySelection.Toggle(sceneId);
        else if (additive) _hierarchySelection.Add(sceneId);
        else _hierarchySelection.SelectSingle(sceneId);
        SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
    }

    private void OnHierarchySelectionChanged()
    {
        SyncViewportSelectionHighlight();
        Raise(nameof(SelectedSceneEntityIds));
        Raise(nameof(HierarchySelectionCount));
        Raise(nameof(HasMultipleSelection));
        if (_hierarchySelection.AnchorEntityId != 0)
            HierarchyAnchorChanged?.Invoke(_hierarchySelection.AnchorEntityId);
    }

    public void SelectAllHierarchy()
    {
        var ids = Entities.Where(e => e.SceneId != 0)
            .Select(e => e.SceneId).Distinct().ToList();
        _hierarchySelection.SelectAll(ids);
        SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
    }

    public void ClearHierarchySelection()
    {
        _hierarchySelection.Clear();
        SelectHierarchyNode(null);
    }

    public void SelectHierarchyRangeTo(ulong sceneEntityId)
    {
        if (sceneEntityId == 0) return;
        var visible = HierarchyRows.Select(n => n.SceneId).ToList();
        _hierarchySelection.SelectRange(visible, sceneEntityId);
        SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
    }


    public int SelectEntitiesInViewportRegion(
        IReadOnlyList<ulong> sceneEntityIds, bool additive, bool toggle)
    {
        var valid = new List<ulong>();
        foreach (ulong id in sceneEntityIds)
        {
            if (id == 0 || valid.Contains(id)) continue;
            if (Entities.Any(e => e.SceneId == id)) valid.Add(id);
        }
        var ordered = Entities
            .Where(e => valid.Contains(e.SceneId))
            .Select(e => e.SceneId)
            .Distinct()
            .ToList();

        if (ordered.Count == 0 && !additive && !toggle)
        {
            _hierarchySelection.Clear();
            SelectHierarchyNode(null);
            return 0;
        }
        if (!additive && !toggle)
            _hierarchySelection.SetSelection(ordered, ordered.Count > 0 ? ordered[^1] : 0);
        else
        {
            foreach (ulong id in ordered)
            {
                if (toggle) _hierarchySelection.Toggle(id);
                else _hierarchySelection.Add(id);
            }
        }
        SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
        return ordered.Count;
    }

    public int SelectEntitiesInViewportRect(
        float minX, float minY, float maxX, float maxY,
        int viewportWidth, int viewportHeight, bool additive, bool toggle)
    {
        if (viewportWidth <= 0 || viewportHeight <= 0) return 0;
        var matrix = _host.GetEditorViewProjection();
        if (matrix.Length < 16) return 0;
        var ids = new List<ulong>();
        int roots = _host.GetCounts().entities;
        for (int i = 0; i < roots; ++i)
        {
            ulong rootId = _host.GetEntitySceneId(i);
            if (rootId != 0)
                CollectEntitiesInRect(rootId, matrix, minX, minY, maxX, maxY,
                    viewportWidth, viewportHeight, ids, new HashSet<ulong>(), 0);
        }
        if (ids.Count == 0 && !additive && !toggle)
        {
            _hierarchySelection.Clear();
            SelectHierarchyNode(null);
            return 0;
        }
        if (!additive && !toggle)
            _hierarchySelection.SetSelection(ids, ids.Count > 0 ? ids[^1] : 0);
        else
        {
            foreach (ulong id in ids)
            {
                if (toggle) _hierarchySelection.Toggle(id);
                else _hierarchySelection.Add(id);
            }
        }
        SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
        return ids.Count;
    }

    private void CollectEntitiesInRect(ulong entityId, float[] matrix,
        float minX, float minY, float maxX, float maxY,
        int width, int height, List<ulong> ids, HashSet<ulong> seen, int depth)
    {
        if (entityId == 0 || depth > 32 || !seen.Add(entityId)) return;
        try
        {
            if (TryGetWorldTransform(entityId, out var world, 0))
            {
                double cx = matrix[0] * world.Position.X + matrix[4] * world.Position.Y +
                            matrix[8] * world.Position.Z + matrix[12];
                double cy = matrix[1] * world.Position.X + matrix[5] * world.Position.Y +
                            matrix[9] * world.Position.Z + matrix[13];
                double cw = matrix[3] * world.Position.X + matrix[7] * world.Position.Y +
                            matrix[11] * world.Position.Z + matrix[15];
                if (cw > 0.0001)
                {
                    double sx = (cx / cw * 0.5 + 0.5) * width;
                    double sy = (1.0 - (cy / cw * 0.5 + 0.5)) * height;
                    if (sx >= minX && sx <= maxX && sy >= minY && sy <= maxY)
                        ids.Add(entityId);
                }
            }
            int children = _host.GetEntityChildCount(entityId);
            for (int i = 0; i < children; ++i)
                CollectEntitiesInRect(_host.GetEntityChildId(entityId, i), matrix,
                    minX, minY, maxX, maxY, width, height, ids, seen, depth + 1);
        }
        catch (HostOperationException)
        {
        }
    }
    private HierarchyNodeVm? _selectedHierarchyNode;
    public HierarchyNodeVm? SelectedHierarchyNode
    {
        get => _selectedHierarchyNode;
        private set => Set(ref _selectedHierarchyNode, value);
    }
    public string[] ReparentModes { get; } = { "Keep World", "Keep Local" };
    public int ReparentModeIndex { get; set; } = 0;

    private int NativeReparentMode => ReparentModeIndex == 1 ? 0 : 1;
    public void SelectHierarchyNode(HierarchyNodeVm? node)
    {
        SelectedHierarchyNode = node;
        if (node is null) { SelectedEntity = null; return; }
        // F4-2：单节点选择也必须经过共享选择集；否则创建子实体 / 撤销重做等
        // 编程式选择只更新 Inspector 游标，选择集仍停留在旧实体上，下一次
        // ReconcileVisible 就会把选择错误地"修复"回旧实体。
        // 已经在集合内（多选、区域选择）时保持集合不变，只移动主项游标。
        if (node.SceneId != 0 && !_hierarchySelection.IsSelected(node.SceneId))
            _hierarchySelection.SelectSingle(node.SceneId);
        SelectedEntity = AllEntities.FirstOrDefault(e => e.SceneId == node.SceneId)
                         ?? new EntityVm(-1, node.Name, node.SceneId, node.ParentId);
    }
    public int SelectedEntityIndex => _selectedEntity?.Index ?? -1;
    public void RefreshSelectedTransform() => RefreshInspectorFromSession();
    public void RefreshAfterGizmoCommit()
    {
        RefreshInspectorFromSession();
        RefreshDirtyState();
    }

    // ── Inspector（Transform 冻结契约：仅 px/py/pz）──
    private string _selectedName = "(none)";
    public string SelectedName
    {
        get => _selectedName;
        private set => Set(ref _selectedName, value);
    }

    private string _posX = "0";
    public string PosX { get => _posX; set => Set(ref _posX, value); }
    private string _posY = "0";
    public string PosY { get => _posY; set => Set(ref _posY, value); }
    private string _posZ = "0";
    public string PosZ { get => _posZ; set => Set(ref _posZ, value); }
    private string _rotX = "0";
    public string RotX { get => _rotX; set => Set(ref _rotX, value); }
    private string _rotY = "0";
    public string RotY { get => _rotY; set => Set(ref _rotY, value); }
    private string _rotZ = "0";
    public string RotZ { get => _rotZ; set => Set(ref _rotZ, value); }
    private string _scaleX = "1";
    public string ScaleX { get => _scaleX; set => Set(ref _scaleX, value); }
    private string _scaleY = "1";
    public string ScaleY { get => _scaleY; set => Set(ref _scaleY, value); }
    private string _scaleZ = "1";
    public string ScaleZ { get => _scaleZ; set => Set(ref _scaleZ, value); }

    private string _statusText = "no project loaded";
    public string StatusText
    {
        get => _statusText;
        private set => Set(ref _statusText, value);
    }

    // ── A3/D2：选择意图（index 载体，刷新时解析）──────────────────────
    // 绝不持 EntityVm 引用：ReloadCollectionsFromSession 每次都会重建 record。
    private int? _pendingSelectionIndex;

    /// <summary>最近一次选择意图的解析结果（A3/D2 evidence；null = 已丢弃）。</summary>
    public int? SelectionIntentResolved { get; private set; }

    /// <summary>最近一次 create 登记的选择意图（A3 evidence）。</summary>
    public int? PendingSelectionIndex => _pendingSelectionIndex;

    /// <summary>
    /// A3/D2 evidence：create 登记意图时事件是否已经送达（即 create 走的是哪种时序）。
    /// <c>event-before-return</c> = 集合里已能看到新实体；<c>return-before-event</c> = 还看不到。
    /// 顺序不同，最终 selection 必须一致 —— 这正是 D2 要证明的不变量。
    /// </summary>
    public string LastCreateOrder { get; private set; } = "(none)";

    /// <summary>最近一次 create 回执（A3/D3 evidence）。</summary>
    public CreateEntityReceipt LastCreateReceipt { get; private set; }
        = new(CreateEntityOutcome.Refused, -1, string.Empty, "(no create yet)");

    private bool _isDirty;
    public bool IsDirty
    {
        get => _isDirty;
        private set => Set(ref _isDirty, value);
    }

    /// <summary>
    /// A3/D1：open 状态的**唯一**事实源是 Host（<c>IsOpen</c> + <c>State</c>）。
    /// 本地集合是 Host 状态的投影（见 <see cref="ReconcileWithHostState"/>），
    /// 不再由 <c>Entities.Count</c> 承担 open-state 语义。
    /// </summary>
    public bool IsOpen => _host.IsOpen && _host.State == HostRuntimeState.Ready;

    // P5-F1M: Renderer path selection
    public bool UseRenderGraph => _host.ProductionUseRenderGraph;

    public void SetRendererPath(bool useRenderGraph)
    {
        _host.SetProductionUseRenderGraph(useRenderGraph);
        Raise(nameof(UseRenderGraph));
    }

    /// <summary>A3/D1：Host 状态与本地投影最近一次对齐的原因（gate evidence）。</summary>
    public string LastReconcileReason { get; private set; } = "(none)";


    // ── P3-A Hierarchy：Search ──
    /// 主列表（会话事实源）；FilteredEntities 为视图消费的过滤视图。
    public ObservableCollection<EntityVm> FilteredEntities { get; } = new();

    private string _searchText = "";
    public string SearchText
    {
        get => _searchText;
        set
        {
            if (!Set(ref _searchText, value)) return;
            RebuildFilteredEntities();
        }
    }
    public bool HasFilter => _searchText.Length > 0;
    public int FilteredCount => FilteredEntities.Count;

    /// 过滤条件：空串=全显；否则大小写不敏感子串。
    private bool MatchesFilter(EntityVm e)
        => _searchText.Length == 0 ||
           e.Name.Contains(_searchText, StringComparison.OrdinalIgnoreCase);

    // ── P2-C2 实体回路 ──
    private string _renameInput = "";
    public string RenameInput
    {
        get => _renameInput;
        set => Set(ref _renameInput, value);
    }

    // ── P2-D Asset Browser ──
    private AssetVm? _selectedAsset;
    public AssetVm? SelectedAsset
    {
        get => _selectedAsset;
        set
        {
            if (!Set(ref _selectedAsset, value)) return;
            Raise(nameof(HasAssetSelection));
            Raise(nameof(CanAddSelectedMeshToScene));
            Raise(nameof(CanReimportSelectedMesh));
            Raise(nameof(CanInstantiateSelectedPrefab));
            RefreshMaterialInspector();
        }
    }
    public bool HasAssetSelection => _selectedAsset is not null;

    /// P3-C：按资产索引选中（gate / 双击等数据路径）
    public bool SelectAssetByIndex(int index)
    {
        var asset = Assets.FirstOrDefault(a => a.Index == index);
        if (asset is null) { LogToConsole($"select asset: no asset #{index}"); return false; }
        SelectedAsset = asset;
        return true;
    }

    // ── P3-C Asset Browser：类型过滤 + 搜索 + 过滤视图 ──
    public ObservableCollection<AssetVm> FilteredAssets { get; } = new();

    /// 过滤选项（C1）：All / Texture / Script
    public string[] AssetTypeOptions { get; } = { "All", "Texture", "Script", "Mesh", "Material", "Prefab" };

    /// 当前选中资产的裸文件名（不含扩展名）—— Rename 预填用
    public string AssetRenameBaseName
    {
        get
        {
            if (_selectedAsset is null) return "";
            var name = System.IO.Path.GetFileNameWithoutExtension(_selectedAsset.Path);
            return name ?? "";
        }
    }

    private string _assetTypeFilter = "All";
    /// "All" / "Texture" / "Script"
    public string AssetTypeFilter
    {
        get => _assetTypeFilter;
        set
        {
            if (!Set(ref _assetTypeFilter, value)) return;
            RebuildFilteredAssets();
        }
    }

    private string _assetSearchText = "";
    public string AssetSearchText
    {
        get => _assetSearchText;
        set
        {
            if (!Set(ref _assetSearchText, value)) return;
            RebuildFilteredAssets();
        }
    }

    private bool MatchesAssetFilter(AssetVm a)
    {
        if (_assetTypeFilter != "All" && a.TypeName != _assetTypeFilter)
            return false;
        return _assetSearchText.Length == 0 ||
               a.Path.Contains(_assetSearchText, StringComparison.OrdinalIgnoreCase);
    }

    private void RebuildFilteredAssets()
    {
        FilteredAssets.Clear();
        foreach (var a in Assets)
            if (MatchesAssetFilter(a)) FilteredAssets.Add(a);
        Raise(nameof(FilteredAssetCount));
    }

    public int FilteredAssetCount => FilteredAssets.Count;

    private string _selectedSprite = "(none)";
    public string SelectedSprite
    {
        get => _selectedSprite;
        private set => Set(ref _selectedSprite, value);
    }

    private string _selectedScript = "(none)";
    public string SelectedScript
    {
        get => _selectedScript;
        private set => Set(ref _selectedScript, value);
    }

    // ── F1 (Component Contract)：Camera Inspector（反射元数据驱动）──
    private bool _hasCamera;
    public bool HasCamera
    {
        get => _hasCamera;
        private set => Set(ref _hasCamera, value);
    }
    private string _cameraEnabled = "true";
    public string CameraEnabled { get => _cameraEnabled; set => Set(ref _cameraEnabled, value); }
    private string _cameraZoom = "1";
    public string CameraZoom { get => _cameraZoom; set => Set(ref _cameraZoom, value); }
    private string _cameraViewport = "0 0 1280 720";
    public string CameraViewport { get => _cameraViewport; set => Set(ref _cameraViewport, value); }
    private string _cameraBounds = "";
    public string CameraBounds { get => _cameraBounds; set => Set(ref _cameraBounds, value); }

    // ── F1 (Component Contract)：Camera Inspector 操作 ──
    public bool AddCameraToSelected()
    {
        if (_selectedEntity is null) { LogToConsole("add camera ignored: no selection"); return false; }
        if (!_host.BeginSceneEdit("add camera"))
        {
            LogToConsole("ADD CAMERA FAILED: " + _host.GetLastError());
            return false;
        }
        if (!_host.AddComponent(_selectedEntity.Index, "Camera"))
        {
            _host.CancelSceneEdit();
            LogToConsole("ADD CAMERA FAILED: " + _host.GetLastError());
            return false;
        }
        _host.CommitSceneEdit();
        LogToConsole($"camera added: {_selectedEntity.Name}");
        RefreshInspectorFromSession();
        RefreshDirtyState();
        return true;
    }

    public bool RemoveCameraFromSelected()
    {
        if (_selectedEntity is null) { LogToConsole("remove camera ignored: no selection"); return false; }
        if (!_host.BeginSceneEdit("remove camera"))
        {
            LogToConsole("REMOVE CAMERA FAILED: " + _host.GetLastError());
            return false;
        }
        if (!_host.RemoveComponent(_selectedEntity.Index, "Camera"))
        {
            _host.CancelSceneEdit();
            LogToConsole("REMOVE CAMERA FAILED: " + _host.GetLastError());
            return false;
        }
        _host.CommitSceneEdit();
        LogToConsole($"camera removed: {_selectedEntity.Name}");
        RefreshInspectorFromSession();
        RefreshDirtyState();
        return true;
    }

    /// 应用 Camera 属性（enabled/zoom/viewport/bounds）到选中实体
    public void ApplyCamera()
    {
        if (_selectedEntity is null || !HasCamera) return;
        var idx = _selectedEntity.Index;
        var enabled = CameraEnabled.Equals("true", StringComparison.OrdinalIgnoreCase) ? "true" : "false";
        if (!_host.BeginSceneEdit("apply camera"))
        {
            LogToConsole("CAMERA APPLY FAILED: " + _host.GetLastError());
            return;
        }
        if (!_host.SetComponentProperty(idx, "Camera", "enabled", enabled)
            || !_host.SetComponentProperty(idx, "Camera", "zoom", CameraZoom)
            || !_host.SetComponentProperty(idx, "Camera", "viewport", CameraViewport)
            || !_host.SetComponentProperty(idx, "Camera", "bounds", CameraBounds))
        {
            _host.CancelSceneEdit();
            LogToConsole("CAMERA APPLY FAILED: " + _host.GetLastError());
        }
        else
        {
            _host.CommitSceneEdit();
            LogToConsole($"camera applied: {_selectedEntity.Name} (zoom={CameraZoom})");
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
    }

    // ── T-1-E：RigidBody Inspector（复用通用组件通道，不接触物理后端）──
    private bool _hasRigidBody;
    public bool HasRigidBody
    {
        get => _hasRigidBody;
        private set => Set(ref _hasRigidBody, value);
    }
    public string[] RigidBodyMotionTypes { get; } = { "Static", "Kinematic", "Dynamic" };
    private string _rigidBodyMotionType = "Dynamic";
    public string RigidBodyMotionType { get => _rigidBodyMotionType; set => Set(ref _rigidBodyMotionType, value); }
    private string _rigidBodyLinearDamping = "0";
    public string RigidBodyLinearDamping { get => _rigidBodyLinearDamping; set => Set(ref _rigidBodyLinearDamping, value); }
    private string _rigidBodyAngularDamping = "0";
    public string RigidBodyAngularDamping { get => _rigidBodyAngularDamping; set => Set(ref _rigidBodyAngularDamping, value); }

    public bool AddRigidBodyToSelected()
    {
        if (_selectedEntity is null) { LogToConsole("add rigidbody ignored: no selection"); return false; }
        if (!_host.BeginSceneEdit("add rigidbody"))
        {
            LogToConsole("ADD RIGIDBODY FAILED: " + _host.GetLastError());
            return false;
        }
        if (!_host.AddComponent(_selectedEntity.Index, "RigidBody"))
        {
            _host.CancelSceneEdit();
            LogToConsole("ADD RIGIDBODY FAILED: " + _host.GetLastError());
            return false;
        }
        _host.CommitSceneEdit();
        LogToConsole($"rigidbody added: {_selectedEntity.Name}");
        RefreshInspectorFromSession();
        RefreshDirtyState();
        return true;
    }

    public bool RemoveRigidBodyFromSelected()
    {
        if (_selectedEntity is null) { LogToConsole("remove rigidbody ignored: no selection"); return false; }
        if (!_host.BeginSceneEdit("remove rigidbody"))
        {
            LogToConsole("REMOVE RIGIDBODY FAILED: " + _host.GetLastError());
            return false;
        }
        if (!_host.RemoveComponent(_selectedEntity.Index, "RigidBody"))
        {
            _host.CancelSceneEdit();
            LogToConsole("REMOVE RIGIDBODY FAILED: " + _host.GetLastError());
            return false;
        }
        _host.CommitSceneEdit();
        LogToConsole($"rigidbody removed: {_selectedEntity.Name}");
        RefreshInspectorFromSession();
        RefreshDirtyState();
        return true;
    }

    /// 应用 RigidBody 三字段；非法输入在 UI 侧拒绝，不触发部分写入。
    public bool ApplyRigidBody()
    {
        if (_selectedEntity is null || !HasRigidBody) return false;
        if (Array.IndexOf(RigidBodyMotionTypes, RigidBodyMotionType) < 0)
        {
            LogToConsole("RIGIDBODY APPLY FAILED: motionType must be Static/Kinematic/Dynamic");
            return false;
        }
        if (!TryParse(RigidBodyLinearDamping, out var linear)
            || !float.IsFinite(linear) || linear < 0.0f)
        {
            LogToConsole("RIGIDBODY APPLY FAILED: linearDamping must be finite and >= 0");
            return false;
        }
        if (!TryParse(RigidBodyAngularDamping, out var angular)
            || !float.IsFinite(angular) || angular < 0.0f)
        {
            LogToConsole("RIGIDBODY APPLY FAILED: angularDamping must be finite and >= 0");
            return false;
        }

        var idx = _selectedEntity.Index;
        if (!_host.BeginSceneEdit("apply rigidbody"))
        {
            LogToConsole("RIGIDBODY APPLY FAILED: " + _host.GetLastError());
            return false;
        }
        if (!_host.SetComponentProperty(idx, "RigidBody", "motionType", RigidBodyMotionType)
            || !_host.SetComponentProperty(idx, "RigidBody", "linearDamping", RigidBodyLinearDamping)
            || !_host.SetComponentProperty(idx, "RigidBody", "angularDamping", RigidBodyAngularDamping))
        {
            _host.CancelSceneEdit();
            LogToConsole("RIGIDBODY APPLY FAILED: " + _host.GetLastError());
            return false;
        }
        _host.CommitSceneEdit();
        LogToConsole($"rigidbody applied: {_selectedEntity.Name} ({RigidBodyMotionType})");
        RefreshInspectorFromSession();
        RefreshDirtyState();
        return true;
    }

    // ── Viewport（Phase 7）──

    /// 获取视口 FBO 颜色纹理的 OpenGL 句柄（用于 Avalonia 纹理互操作）
    // ── B6: MeshComponent inspector (read-only diagnostics) ──
    private bool _hasMesh;
    public bool HasMesh { get => _hasMesh; private set => Set(ref _hasMesh, value); }
    private string _meshGuid = "";
    public string MeshGuid { get => _meshGuid; private set => Set(ref _meshGuid, value); }
    private string _meshName = "";
    public string MeshName { get => _meshName; private set => Set(ref _meshName, value); }
    private string _meshSpanCount = "0";
    public string MeshSpanCount { get => _meshSpanCount; private set => Set(ref _meshSpanCount, value); }
    private string _meshMaterialSlotCount = "0";
    public string MeshMaterialSlotCount { get => _meshMaterialSlotCount; private set => Set(ref _meshMaterialSlotCount, value); }
    private string _meshStatus = "Unloaded";
    public string MeshStatus { get => _meshStatus; private set => Set(ref _meshStatus, value); }
    private string _meshError = "";
    private bool _isPrefabInstance;
    public bool IsPrefabInstance { get => _isPrefabInstance; private set => Set(ref _isPrefabInstance, value); }
    private string _prefabInstanceStatus = "";
    public string PrefabInstanceStatus { get => _prefabInstanceStatus; private set => Set(ref _prefabInstanceStatus, value); }
    private string _prefabOverrideFields = "";
    public string PrefabOverrideFields { get => _prefabOverrideFields; private set => Set(ref _prefabOverrideFields, value); }
    public ObservableCollection<PrefabOverrideVm> PrefabOverrides { get; } = new();
    private PrefabOverrideVm? _selectedPrefabOverride;
    public PrefabOverrideVm? SelectedPrefabOverride { get => _selectedPrefabOverride; set { if (!Set(ref _selectedPrefabOverride, value)) return; Raise(nameof(CanRevertPrefabOverride)); } }
    private ulong _prefabInstanceRoot;
    public bool CanRevertPrefabOverride => _prefabInstanceRoot != 0 && _selectedPrefabOverride is not null;
    public bool CanRevertPrefabInstance => _prefabInstanceRoot != 0 && PrefabOverrides.Count > 0;
    private string _prefabSyncState = "";
    private bool _prefabLegacySource;
    private string _prefabReconciliationStatus = "";
    public string PrefabReconciliationStatus { get => _prefabReconciliationStatus; private set => Set(ref _prefabReconciliationStatus, value); }
    private bool _prefabOutOfDate;
    private bool _prefabSourceUnavailable;
    private int _prefabPreviewConflictCount;
    private bool _prefabPreviewDone;
    public ObservableCollection<PrefabConflictVm> PrefabConflicts { get; } = new();
    private PrefabConflictVm? _selectedPrefabConflict;
    public PrefabConflictVm? SelectedPrefabConflict
    {
        get => _selectedPrefabConflict;
        set { if (!Set(ref _selectedPrefabConflict, value)) return; Raise(nameof(CanResolvePrefabConflict)); }
    }
    private string _prefabManualConflictValue = "0.0";
    public string PrefabManualConflictValue { get => _prefabManualConflictValue; set => Set(ref _prefabManualConflictValue, value); }
    public bool CanPreviewPrefabReconciliation => IsPrefabInstance && _prefabInstanceRoot != 0 &&
        !_prefabLegacySource && !_prefabSourceUnavailable;
    public bool CanApplyPrefabReconciliation => CanPreviewPrefabReconciliation &&
        _prefabOutOfDate && _prefabPreviewDone && _prefabPreviewConflictCount == 0;
    public bool CanResolvePrefabConflict => _prefabInstanceRoot != 0 &&
        SelectedPrefabConflict is not null && !_prefabSourceUnavailable;
    public bool CanApplyPrefabOverrides => IsPrefabInstance && _prefabInstanceRoot != 0 &&
        PrefabOverrides.Count > 0 && !_prefabLegacySource &&
        _prefabSyncState != "recovery_required" && _prefabSyncState != "conflict";
    public string MeshError { get => _meshError; private set => Set(ref _meshError, value); }
    public bool CanAddSelectedMeshToScene =>
        _selectedAsset is not null && _selectedAsset.TypeName == "Mesh";

    public bool CanInstantiateSelectedPrefab =>
        _selectedAsset is not null && _selectedAsset.TypeName == "Prefab";

    public bool InstantiateSelectedPrefab()
    {
        if (_selectedAsset is null || _selectedAsset.TypeName != "Prefab")
        {
            LogToConsole("instantiate prefab ignored: no Prefab selected");
            return false;
        }
        ulong root = _host.InstantiatePrefab(_selectedAsset.Index, 0);
        if (root == 0)
        {
            LogToConsole("INSTANTIATE PREFAB FAILED: " + _host.GetLastError());
            return false;
        }
        ReloadCollectionsFromSession();
        SelectedHierarchyNode = FindNode(root);
        SelectHierarchyNode(SelectedHierarchyNode);
        LogToConsole("prefab instantiated: #" + root);
        return true;
    }

    public bool AddSelectedMeshToScene()
    {
        if (_selectedAsset is null)
        {
            LogToConsole("add mesh ignored: no asset selected");
            return false;
        }
        if (_selectedAsset.TypeName != "Mesh")
        {
            LogToConsole("add mesh ignored: selected asset is not a Mesh");
            return false;
        }
        var status = _host.GetAssetStatus(_selectedAsset.Index);
        if (status != 0)
        {
            LogToConsole($"ADD MESH FAILED: asset unavailable (status={status})");
            return false;
        }
        if (!_host.BeginSceneEdit("add mesh to scene"))
        {
            LogToConsole("ADD MESH FAILED: " + _host.GetLastError());
            return false;
        }
        var entity = _host.CreateEntity("Mesh");
        if (entity < 0
            || !_host.AddComponent(entity, "Mesh")
            || !_host.SetComponentProperty(entity, "Mesh", "meshGuid",
                                           _selectedAsset.Guid))
        {
            LogToConsole("ADD MESH FAILED: " + _host.GetLastError());
            _host.CancelSceneEdit();
            return false;
        }
        _host.CommitSceneEdit();
        _pendingSelectionIndex = entity;
        ResolvePendingSelectionIntent(strict: false);
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole($"mesh added to scene: {_selectedAsset.Guid}");
        return true;
    }

    public void RefreshMeshRuntimeStatus()
    {
        if (_selectedEntity is not null) RefreshMesh(_selectedEntity.SceneId);
    }

    private void RefreshPrefabInstanceInfo(ulong sceneId)
    {
        IsPrefabInstance = false;
        PrefabInstanceStatus = "";
        PrefabOverrideFields = "";
        PrefabOverrides.Clear();
        SelectedPrefabOverride = null;
        PrefabConflicts.Clear();
        SelectedPrefabConflict = null;
        PrefabReconciliationStatus = "";
        _prefabOutOfDate = false;
        _prefabSourceUnavailable = false;
        _prefabPreviewConflictCount = 0;
        _prefabPreviewDone = false;
        _prefabInstanceRoot = 0;
        Raise(nameof(CanRevertPrefabInstance));
        Raise(nameof(CanApplyPrefabOverrides));
        Raise(nameof(CanPreviewPrefabReconciliation));
        Raise(nameof(CanApplyPrefabReconciliation));
        Raise(nameof(CanResolvePrefabConflict));
        if (sceneId == 0) return;
        string json = _host.GetPrefabInstanceJson(sceneId);
        if (string.IsNullOrWhiteSpace(json)) return;
        try
        {
            using var doc = System.Text.Json.JsonDocument.Parse(json);
            var root = doc.RootElement;
            if (!root.TryGetProperty("isInstance", out var isInstance) ||
                !isInstance.GetBoolean())
                return;
            IsPrefabInstance = true;
            _prefabInstanceRoot = root.TryGetProperty("rootSceneEntityId", out var r)
                ? r.GetUInt64() : 0;
            _prefabLegacySource = root.TryGetProperty("legacySourceIdentity", out var legacy) &&
                legacy.GetBoolean();
            string guid = root.TryGetProperty("prefabGuid", out var g)
                ? g.GetString() ?? "" : "";
            string state = root.TryGetProperty("syncState", out var s)
                ? s.GetString() ?? "" : "";
            _prefabSyncState = state;
            int count = root.TryGetProperty("overrideCount", out var c)
                ? c.GetInt32() : 0;
            int sourceRevision = root.TryGetProperty("sourceRevision", out var sr)
                ? sr.GetInt32() : -1;
            PrefabInstanceStatus = "Prefab " + (guid.Length >= 8 ? guid[..8] : guid) +
                " - " + state + " - " + count + " override(s)" +
                (sourceRevision >= 0 ? " - src rev " + sourceRevision : "");
            if (root.TryGetProperty("overrides", out var overrides) &&
                overrides.ValueKind == System.Text.Json.JsonValueKind.Array)
            {
                var fields = new System.Collections.Generic.List<string>();
                foreach (var item in overrides.EnumerateArray())
                {
                    string component = item.TryGetProperty("component", out var c1)
                        ? c1.GetString() ?? "" : "";
                    string field = item.TryGetProperty("field", out var f1)
                        ? f1.GetString() ?? "" : "";
                    if (component.Length > 0 && field.Length > 0)
                    {
                        ulong localId = item.TryGetProperty("localId", out var l)
                            ? l.GetUInt64() : 0;
                        fields.Add(component + "." + field);
                        PrefabOverrides.Add(new PrefabOverrideVm(localId, component, field));
                    }
                }
                PrefabOverrideFields = fields.Count == 0
                    ? "" : "Overrides: " + string.Join(", ", fields);
                if (PrefabOverrides.Count > 0)
                    SelectedPrefabOverride = PrefabOverrides[0];
            }
            Raise(nameof(CanRevertPrefabInstance));
            Raise(nameof(CanApplyPrefabOverrides));
            RefreshPrefabReconciliationStatus();
        }
        catch
        {
            IsPrefabInstance = false;
            PrefabInstanceStatus = "";
            PrefabOverrideFields = "";
            PrefabOverrides.Clear();
            SelectedPrefabOverride = null;
            PrefabConflicts.Clear();
            SelectedPrefabConflict = null;
            PrefabReconciliationStatus = "";
            _prefabInstanceRoot = 0;
        }
    }

    private void RefreshPrefabReconciliationStatus()
    {
        _prefabOutOfDate = false;
        _prefabSourceUnavailable = false;
        _prefabPreviewConflictCount = 0;
        _prefabPreviewDone = false;
        PrefabConflicts.Clear();
        SelectedPrefabConflict = null;
        PrefabReconciliationStatus = "";
        if (_prefabInstanceRoot == 0)
        {
            Raise(nameof(CanPreviewPrefabReconciliation));
            Raise(nameof(CanApplyPrefabReconciliation));
            Raise(nameof(CanResolvePrefabConflict));
            return;
        }
        string json = _host.GetPrefabReconciliationStatus(_prefabInstanceRoot);
        if (string.IsNullOrWhiteSpace(json))
        {
            Raise(nameof(CanPreviewPrefabReconciliation));
            Raise(nameof(CanApplyPrefabReconciliation));
            Raise(nameof(CanResolvePrefabConflict));
            return;
        }
        try
        {
            using var doc = System.Text.Json.JsonDocument.Parse(json);
            var root = doc.RootElement;
            _prefabOutOfDate = root.TryGetProperty("outOfDate", out var od) &&
                od.ValueKind == System.Text.Json.JsonValueKind.True;
            _prefabSourceUnavailable = root.TryGetProperty("sourceUnavailable", out var su) &&
                su.ValueKind == System.Text.Json.JsonValueKind.True;
            int persistedConflicts = root.TryGetProperty("persistedConflictCount", out var pc)
                ? pc.GetInt32() : 0;
            string unavailableReason = root.TryGetProperty("sourceUnavailableReason", out var ur)
                ? ur.GetString() ?? "" : "";
            if (_prefabSourceUnavailable)
            {
                PrefabReconciliationStatus = "Source unavailable" +
                    (unavailableReason.Length > 0 ? ": " + unavailableReason : "");
            }
            else
            {
                PrefabReconciliationStatus =
                    (_prefabOutOfDate ? "Out of date" : "Up to date") +
                    " - " + persistedConflicts + " conflict(s)";
            }
            if (root.TryGetProperty("conflicts", out var conflicts) &&
                conflicts.ValueKind == System.Text.Json.JsonValueKind.Array)
            {
                foreach (var item in conflicts.EnumerateArray())
                    AddPrefabConflict(item);
            }
            if (PrefabConflicts.Count > 0)
                SelectedPrefabConflict = PrefabConflicts[0];
        }
        catch
        {
            PrefabReconciliationStatus = "Reconciliation status unavailable";
        }
        Raise(nameof(CanPreviewPrefabReconciliation));
        Raise(nameof(CanApplyPrefabReconciliation));
        Raise(nameof(CanResolvePrefabConflict));
    }

    private void AddPrefabConflict(System.Text.Json.JsonElement item)
    {
        string id = item.TryGetProperty("id", out var i) ? i.GetString() ?? "" : "";
        string type = item.TryGetProperty("type", out var t) ? t.GetString() ?? "" : "";
        ulong localId = item.TryGetProperty("localId", out var l) ? l.GetUInt64() : 0;
        string component = item.TryGetProperty("component", out var c) ? c.GetString() ?? "" : "";
        string field = item.TryGetProperty("field", out var f) ? f.GetString() ?? "" : "";
        string detail = item.TryGetProperty("detail", out var d) ? d.GetString() ?? "" : "";
        if (id.Length == 0) return;
        PrefabConflicts.Add(new PrefabConflictVm(id, type, localId, component, field, detail));
    }

    public bool PreviewPrefabReconciliation()
    {
        if (!CanPreviewPrefabReconciliation)
        {
            LogToConsole("RECONCILE PREVIEW FAILED: no eligible Prefab instance");
            return false;
        }
        string json = _host.PreviewPrefabReconciliation(_prefabInstanceRoot);
        if (string.IsNullOrWhiteSpace(json))
        {
            LogToConsole("RECONCILE PREVIEW FAILED: " + _host.GetLastError());
            return false;
        }
        try
        {
            using var doc = System.Text.Json.JsonDocument.Parse(json);
            var root = doc.RootElement;
            _prefabOutOfDate = root.TryGetProperty("outOfDate", out var od) &&
                od.ValueKind == System.Text.Json.JsonValueKind.True;
            PrefabConflicts.Clear();
            SelectedPrefabConflict = null;
            if (root.TryGetProperty("plan", out var plan) &&
                plan.TryGetProperty("conflicts", out var conflicts) &&
                conflicts.ValueKind == System.Text.Json.JsonValueKind.Array)
            {
                foreach (var item in conflicts.EnumerateArray())
                    AddPrefabConflict(item);
            }
            _prefabPreviewDone = true;
            _prefabPreviewConflictCount = PrefabConflicts.Count;
            if (PrefabConflicts.Count > 0)
                SelectedPrefabConflict = PrefabConflicts[0];
            PrefabReconciliationStatus = _prefabOutOfDate
                ? "Out of date - preview: " + PrefabConflicts.Count + " conflict(s)"
                : "Up to date - preview: " + PrefabConflicts.Count + " conflict(s)";
            Raise(nameof(CanApplyPrefabReconciliation));
            Raise(nameof(CanResolvePrefabConflict));
            LogToConsole("prefab reconciliation preview: " + PrefabConflicts.Count + " conflict(s)");
            return true;
        }
        catch
        {
            _prefabPreviewDone = false;
            _prefabPreviewConflictCount = 0;
            Raise(nameof(CanApplyPrefabReconciliation));
            LogToConsole("RECONCILE PREVIEW FAILED: invalid JSON");
            return false;
        }
    }

    public bool ApplyPrefabReconciliation()
    {
        if (!CanApplyPrefabReconciliation)
        {
            LogToConsole("RECONCILE APPLY FAILED: preview required or conflicts remain");
            return false;
        }
        if (!_host.ApplyPrefabReconciliation(_prefabInstanceRoot))
        {
            LogToConsole("RECONCILE APPLY FAILED: " + _host.GetLastError());
            return false;
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole("prefab reconciliation applied");
        return true;
    }

    public bool ResolveSelectedPrefabConflict(string action)
    {
        if (!CanResolvePrefabConflict || SelectedPrefabConflict is null)
        {
            LogToConsole("RECONCILE RESOLVE FAILED: no conflict selected");
            return false;
        }
        var selected = SelectedPrefabConflict;
        string? value = action == "manual_edit" ? PrefabManualConflictValue : null;
        if (!_host.ResolvePrefabReconciliationConflict(_prefabInstanceRoot,
                                                       selected.Id, action, value))
        {
            LogToConsole("RECONCILE RESOLVE FAILED: " + _host.GetLastError());
            return false;
        }
        RefreshInspectorFromSession();
        _prefabPreviewConflictCount = PrefabConflicts.Count;
        _prefabPreviewDone = _prefabOutOfDate && PrefabConflicts.Count == 0;
        Raise(nameof(CanApplyPrefabReconciliation));
        Raise(nameof(CanResolvePrefabConflict));
        LogToConsole("prefab conflict resolved: " + selected.Id + " -> " + action);
        return true;
    }
    public bool ApplySelectedPrefabOverrides()
    {
        if (!CanApplyPrefabOverrides)
        {
            LogToConsole("APPLY FAILED: no applicable overrides");
            return false;
        }
        if (!_host.ApplyPrefabOverrides(_prefabInstanceRoot))
        {
            LogToConsole("APPLY FAILED: " + _host.GetLastError());
            return false;
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole("prefab overrides applied");
        return true;
    }

    public bool RevertSelectedPrefabOverride()
    {
        if (_prefabInstanceRoot == 0 || SelectedPrefabOverride is null)
        {
            LogToConsole("REVERT FAILED: no override selected");
            return false;
        }
        var selected = SelectedPrefabOverride;
        if (!_host.RevertPrefabOverride(_prefabInstanceRoot, selected.LocalId,
                                        selected.Component, selected.Field))
        {
            LogToConsole("REVERT FAILED: " + _host.GetLastError());
            return false;
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole("override reverted: " + selected.Display);
        return true;
    }

    public bool RevertSelectedPrefabInstance()
    {
        if (_prefabInstanceRoot == 0)
        {
            LogToConsole("REVERT FAILED: no Prefab instance selected");
            return false;
        }
        if (!_host.RevertPrefabInstance(_prefabInstanceRoot))
        {
            LogToConsole("REVERT FAILED: " + _host.GetLastError());
            return false;
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole("prefab instance reverted");
        return true;
    }

    private void RefreshMesh(ulong? entityId)
    {
        if (entityId is not ulong id
            || !TryHost("refresh mesh", () => HasComponentById(id, "Mesh"), out bool has)
            || !has)
        {
            HasMesh = false;
            return;
        }
        HasMesh = true;
        MeshGuid = _host.GetComponentPropertyById(id, "Mesh", "meshGuid") ?? string.Empty;
        MeshName = _host.GetComponentPropertyById(id, "Mesh", "meshName") ?? string.Empty;
        var span = _host.GetComponentPropertyById(id, "Mesh", "spanCount") ?? string.Empty;
        MeshSpanCount = span.Length == 0 ? "0" : span;
        var slots = _host.GetComponentPropertyById(id, "Mesh", "materialSlotCount") ?? string.Empty;
        MeshMaterialSlotCount = slots.Length == 0 ? "0" : slots;
        var status = _host.GetComponentPropertyById(id, "Mesh", "runtimeStatus") ?? string.Empty;
        MeshStatus = status.Length == 0 ? "Unloaded" : status;
        MeshError = _host.GetComponentPropertyById(id, "Mesh", "runtimeError") ?? string.Empty;
    }

    // P7-A: Material Inspector / dependency view / reimport.
    public ObservableCollection<DependencyVm> Dependencies { get; } = new();
    private bool _isDependencyViewVisible;
    public bool IsDependencyViewVisible { get => _isDependencyViewVisible; private set => Set(ref _isDependencyViewVisible, value); }
    private bool _isMaterialSelected;
    public bool IsMaterialSelected { get => _isMaterialSelected; private set => Set(ref _isMaterialSelected, value); }
    private string _materialAssetPath = "";
    public string MaterialAssetPath { get => _materialAssetPath; private set => Set(ref _materialAssetPath, value); }
    private string _materialBaseColorR = "1";
    public string MaterialBaseColorR { get => _materialBaseColorR; set => Set(ref _materialBaseColorR, value); }
    private string _materialBaseColorG = "1";
    public string MaterialBaseColorG { get => _materialBaseColorG; set => Set(ref _materialBaseColorG, value); }
    private string _materialBaseColorB = "1";
    public string MaterialBaseColorB { get => _materialBaseColorB; set => Set(ref _materialBaseColorB, value); }
    private string _materialBaseColorA = "1";
    public string MaterialBaseColorA { get => _materialBaseColorA; set => Set(ref _materialBaseColorA, value); }
    private string _materialMetallic = "1";
    public string MaterialMetallic { get => _materialMetallic; set => Set(ref _materialMetallic, value); }
    private string _materialRoughness = "1";
    public string MaterialRoughness { get => _materialRoughness; set => Set(ref _materialRoughness, value); }
    private string _materialEmissive = "0 0 0";
    public string MaterialEmissive { get => _materialEmissive; set => Set(ref _materialEmissive, value); }
    private string _materialAlphaCutoff = "0.5";
    public string MaterialAlphaCutoff { get => _materialAlphaCutoff; set => Set(ref _materialAlphaCutoff, value); }
    private string _materialAlphaMode = "OPAQUE";
    public string MaterialAlphaMode { get => _materialAlphaMode; set => Set(ref _materialAlphaMode, value); }
    private string _materialDiagnostic = "";
    public string MaterialDiagnostic { get => _materialDiagnostic; private set => Set(ref _materialDiagnostic, value); }
    public bool CanReimportSelectedMesh =>
        _selectedAsset is not null && _selectedAsset.TypeName == "Mesh";

    public void RefreshMaterialInspector()
    {
        IsMaterialSelected = false;
        MaterialDiagnostic = "";
        if (_selectedAsset is null || _selectedAsset.TypeName != "Material")
            return;
        var json = _host.GetMaterialJson(_selectedAsset.Index);
        if (string.IsNullOrWhiteSpace(json))
        {
            MaterialDiagnostic = "material JSON unavailable";
            return;
        }
        try
        {
            using var doc = JsonDocument.Parse(json);
            var root = doc.RootElement;
            var c = root.GetProperty("baseColorFactor");
            MaterialBaseColorR = c[0].GetSingle().ToString("R");
            MaterialBaseColorG = c[1].GetSingle().ToString("R");
            MaterialBaseColorB = c[2].GetSingle().ToString("R");
            MaterialBaseColorA = c[3].GetSingle().ToString("R");
            MaterialMetallic = root.GetProperty("metallicFactor").GetSingle().ToString("R");
            MaterialRoughness = root.GetProperty("roughnessFactor").GetSingle().ToString("R");
            var e = root.GetProperty("emissiveFactor");
            MaterialEmissive =
                $"{e[0].GetSingle():R} {e[1].GetSingle():R} {e[2].GetSingle():R}";
            MaterialAlphaCutoff = root.GetProperty("alphaCutoff").GetSingle().ToString("R");
            MaterialAlphaMode = root.GetProperty("alphaMode").GetString() ?? "OPAQUE";
            MaterialAssetPath = _selectedAsset.Path;
            IsMaterialSelected = true;
        }
        catch (Exception ex)
        {
            MaterialDiagnostic = "material JSON parse failed: " + ex.Message;
        }
    }

    public bool SaveMaterial()
    {
        if (_selectedAsset is null || _selectedAsset.TypeName != "Material")
            return false;
        if (!TryParse(MaterialBaseColorR, out var r) ||
            !TryParse(MaterialBaseColorG, out var g) ||
            !TryParse(MaterialBaseColorB, out var b) ||
            !TryParse(MaterialBaseColorA, out var a) ||
            !TryParse(MaterialMetallic, out var metallic) ||
            !TryParse(MaterialRoughness, out var roughness) ||
            !TryParse(MaterialAlphaCutoff, out var cutoff))
        {
            MaterialDiagnostic = "invalid numeric material value";
            return false;
        }
        float er = 0, eg = 0, eb = 0;
        var parts = MaterialEmissive.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        if (parts.Length != 3 ||
            !TryParse(parts[0], out er) || !TryParse(parts[1], out eg) ||
            !TryParse(parts[2], out eb))
        {
            MaterialDiagnostic = "emissiveFactor must be three numbers";
            return false;
        }
        if (!float.IsFinite(r) || !float.IsFinite(g) || !float.IsFinite(b) ||
            !float.IsFinite(a) || !float.IsFinite(metallic) ||
            !float.IsFinite(roughness) || !float.IsFinite(cutoff) ||
            !float.IsFinite(er) || !float.IsFinite(eg) || !float.IsFinite(eb))
        {
            MaterialDiagnostic = "material values must be finite";
            return false;
        }
        var patch = JsonSerializer.Serialize(new
        {
            baseColorFactor = new[] { r, g, b, a },
            metallicFactor = metallic,
            roughnessFactor = roughness,
            emissiveFactor = new[] { er, eg, eb },
            alphaCutoff = cutoff,
            alphaMode = MaterialAlphaMode,
        });
        if (!_host.UpdateMaterial(_selectedAsset.Index, patch))
        {
            MaterialDiagnostic = "material save failed: " + _host.GetLastError();
            LogToConsole("MATERIAL SAVE FAILED: " + MaterialDiagnostic);
            return false;
        }
        var index = _selectedAsset.Index;
        ReloadCollectionsFromSession();
        SelectedAsset = Assets.FirstOrDefault(x => x.Index == index) ?? SelectedAsset;
        RefreshMaterialInspector();
        LogToConsole("material saved");
        return true;
    }

    public void ShowSelectedAssetDependencies()
    {
        Dependencies.Clear();
        IsDependencyViewVisible = true;
        if (_selectedAsset is null) return;
        var json = _host.GetAssetDependencies(_selectedAsset.Index);
        if (string.IsNullOrWhiteSpace(json))
        {
            LogToConsole("dependencies unavailable");
            return;
        }
        try
        {
            using var doc = JsonDocument.Parse(json);
            foreach (var d in doc.RootElement.GetProperty("dependencies").EnumerateArray())
            {
                Dependencies.Add(new DependencyVm("->",
                    d.GetProperty("type").GetString() ?? "",
                    d.GetProperty("path").GetString() ?? "",
                    d.GetProperty("guid").GetString() ?? "",
                    d.GetProperty("resolved").GetBoolean(),
                    d.TryGetProperty("slot", out var slot) ? slot.GetString() ?? "" : ""));
            }
            foreach (var d in doc.RootElement.GetProperty("dependents").EnumerateArray())
            {
                Dependencies.Add(new DependencyVm("<-",
                    d.GetProperty("type").GetString() ?? "",
                    d.GetProperty("path").GetString() ?? "",
                    d.GetProperty("guid").GetString() ?? "",
                    true,
                    d.TryGetProperty("slot", out var slot) ? slot.GetString() ?? "" : ""));
            }
        }
        catch (Exception ex)
        {
            LogToConsole("dependencies parse failed: " + ex.Message);
        }
    }

    public bool ReimportSelectedMesh(bool discardLocalEdits)
    {
        if (_selectedAsset is null || _selectedAsset.TypeName != "Mesh")
            return false;
        var index = _host.ReimportAsset(_selectedAsset.Index, discardLocalEdits);
        if (index < 0)
        {
            LogToConsole("REIMPORT FAILED: " + _host.GetLastError());
            return false;
        }
        ReloadCollectionsFromSession();
        SelectedAsset = Assets.FirstOrDefault(x => x.Index == index) ?? SelectedAsset;
        LogToConsole("reimport completed");
        return true;
    }
    public uint ViewportTextureHandle => _host.GetViewportTextureHandle();

    /// 视口当前渲染尺寸
    public (int width, int height) ViewportSize => _host.GetViewportSize();

    /// 触发视口尺寸变化（Avalonia 控件 resize 时调用）
    public void SetViewportSize(int width, int height) => _host.SetViewportSize(width, height);

    /// 触发视口重绘（每帧调用）
    public void ViewportTick(float dt) => _host.ViewportTick(dt);

    private string _viewportStatusText = "viewport: (no frame yet)";
    /// <summary>
    /// 视口左下角叠加信息：真实呈现帧的凭据（帧号、尺寸、非清屏像素数）。
    /// 不显示 FPS：呈现节奏由 DispatcherTimer 决定，回显它只反映定时器频率。
    /// </summary>
    public string ViewportStatusText
    {
        get => _viewportStatusText;
        private set => Set(ref _viewportStatusText, value);
    }

    public void UpdateViewportStatus(ulong frameId, int width, int height, int nonClearPixels)
    {
        ViewportStatusText = string.Format(
            System.Globalization.CultureInfo.InvariantCulture,
            "frame {0}  {1}x{2}  non-clear {3} px", frameId, width, height, nonClearPixels);
    }

    // ── Viewport Camera ──

    private float _viewportCamX = 0f;
    private float _viewportCamY = 0f;
    private float _viewportCamZ = 5f;

    // 三个分量各自独立编辑；ABI 只有整三元组 setter，任意分量变化都推完整三元组。
    /// 视口相机 X
    public float ViewportCamX
    {
        get => _viewportCamX;
        set { if (Set(ref _viewportCamX, value)) PushViewportCameraPosition(); }
    }

    /// 视口相机 Y
    public float ViewportCamY
    {
        get => _viewportCamY;
        set { if (Set(ref _viewportCamY, value)) PushViewportCameraPosition(); }
    }

    /// 视口相机 Z
    public float ViewportCamZ
    {
        get => _viewportCamZ;
        set { if (Set(ref _viewportCamZ, value)) PushViewportCameraPosition(); }
    }

    private void PushViewportCameraPosition()
    {
        _host.SetViewportCameraPosition(_viewportCamX, _viewportCamY, _viewportCamZ);
    }

    /// 设置视口相机位置
    public void SetViewportCameraPosition(float x, float y, float z)
    {
        // 同步三个可绑定分量，否则 UI 文本框不会跟着这次程序化赋值更新
        Set(ref _viewportCamX, x);
        Set(ref _viewportCamY, y);
        Set(ref _viewportCamZ, z);
        _host.SetViewportCameraPosition(x, y, z);
    }

    /// 获取视口相机位置
    public (float x, float y, float z) GetViewportCameraPosition()
    {
        return _host.GetViewportCameraPosition();
    }

    /// 视口相机投影类型：0=Perspective, 1=Orthographic
    private uint _publishedCameraRevision;
    public uint PublishedCameraRevision => _publishedCameraRevision;

    public bool SubmitViewportCameraToHost()
    {
        if (!_host.IsEngineHost) return false;
        var c = Viewport.Camera;
        var state = new EditorBridgeApi.EditorCameraState
        {
            StructSize = (uint)Marshal.SizeOf<EditorBridgeApi.EditorCameraState>(),
            StateRevision = _publishedCameraRevision,
            Projection = c.Projection == ViewportProjectionType.Orthographic ? 1 : 0,
            PositionX = c.FocusX - MathF.Cos(c.Pitch * MathF.PI / 180.0f) * MathF.Cos(c.Yaw * MathF.PI / 180.0f) * c.Distance,
            PositionY = c.FocusY - MathF.Sin(c.Pitch * MathF.PI / 180.0f) * c.Distance,
            PositionZ = c.FocusZ - MathF.Cos(c.Pitch * MathF.PI / 180.0f) * MathF.Sin(c.Yaw * MathF.PI / 180.0f) * c.Distance,
            FocusX = c.FocusX, FocusY = c.FocusY, FocusZ = c.FocusZ,
            Yaw = c.Yaw, Pitch = c.Pitch, Distance = c.Distance,
            FieldOfView = c.FovDegrees, OrthographicSize = c.OrthoSize,
            NearPlane = c.NearPlane, FarPlane = c.FarPlane
        };
        return _host.SetEditorCameraState(state);
    }

    public bool FrameViewportSelected()
    {
        if (!_host.IsEngineHost) return false;
        // VP7-4：Frame Selected 使用共享选择 —— 多选框聚合包围盒，
        // 单选保持 VP2 的单实体行为（含子树）。
        var ids = TopLevelSelectedSceneEntityIds();
        if (ids.Count > 1)
        {
            if (!TryCollectCameraBounds(ids,
                    out float mx, out float my, out float mz, out float mradius))
                return false;
            ApplyViewportCamera(ViewportCameraCommands.FrameCenter(
                Viewport.Camera, mx, my, mz, mradius));
            return true;
        }
        if (_selectedEntity is null) return false;
        if (!TryCollectCameraBounds(_selectedEntity.SceneId,
                out float cx, out float cy, out float cz, out float radius))
            return false;
        ApplyViewportCamera(ViewportCameraCommands.FrameCenter(
            Viewport.Camera, cx, cy, cz, radius));
        return true;
    }

    public bool FrameViewportAll()
    {
        if (!_host.IsEngineHost) return false;
        float minX = float.PositiveInfinity, minY = float.PositiveInfinity,
              minZ = float.PositiveInfinity;
        float maxX = float.NegativeInfinity, maxY = float.NegativeInfinity,
              maxZ = float.NegativeInfinity;
        bool any = false;
        int roots = _host.GetCounts().entities;
        for (int i = 0; i < roots; ++i)
        {
            ulong id = _host.GetEntitySceneId(i);
            if (id != 0) AccumulateCameraBounds(
                id, ref minX, ref minY, ref minZ,
                ref maxX, ref maxY, ref maxZ, ref any, 0);
        }
        if (!any) return false;
        float radius = MathF.Max(1.0f, MathF.Max(
            maxX - minX, MathF.Max(maxY - minY, maxZ - minZ)) * 0.5f);
        ApplyViewportCamera(ViewportCameraCommands.FrameCenter(
            Viewport.Camera,
            (minX + maxX) * 0.5f, (minY + maxY) * 0.5f, (minZ + maxZ) * 0.5f,
            radius));
        return true;
    }

    public bool ApplyViewportStandardView(ViewportStandardView view)
    {
        if (!_host.IsEngineHost) return false;
        ApplyViewportCamera(ViewportCameraCommands.StandardView(Viewport.Camera, view));
        return true;
    }

    public void ToggleViewportProjection()
        => ViewportProjection = ViewportProjection == 1 ? 0 : 1;

    private void ApplyViewportCamera(ViewportCameraState camera)
    {
        Viewport.Camera = camera;
        SubmitViewportCameraToHost();
    }

    private bool TryCollectCameraBounds(ulong entityId,
        out float cx, out float cy, out float cz, out float radius)
    {
        cx = cy = cz = radius = 0.0f;
        float minX = float.PositiveInfinity, minY = float.PositiveInfinity,
              minZ = float.PositiveInfinity;
        float maxX = float.NegativeInfinity, maxY = float.NegativeInfinity,
              maxZ = float.NegativeInfinity;
        bool any = false;
        AccumulateCameraBounds(entityId, ref minX, ref minY, ref minZ,
            ref maxX, ref maxY, ref maxZ, ref any, 0);
        if (!any) return false;
        cx = (minX + maxX) * 0.5f;
        cy = (minY + maxY) * 0.5f;
        cz = (minZ + maxZ) * 0.5f;
        radius = MathF.Max(1.0f, MathF.Max(
            maxX - minX, MathF.Max(maxY - minY, maxZ - minZ)) * 0.5f);
        return true;
    }

    /// <summary>
    /// VP7-4：多选聚合包围盒。成员按稳定 ID 顺序累加；祖先覆盖的重复子树
    /// 只影响 min/max，不会放大包围盒。
    /// </summary>
    private bool TryCollectCameraBounds(IReadOnlyList<ulong> entityIds,
        out float cx, out float cy, out float cz, out float radius)
    {
        cx = cy = cz = radius = 0.0f;
        float minX = float.PositiveInfinity, minY = float.PositiveInfinity,
              minZ = float.PositiveInfinity;
        float maxX = float.NegativeInfinity, maxY = float.NegativeInfinity,
              maxZ = float.NegativeInfinity;
        bool any = false;
        foreach (ulong id in entityIds)
        {
            if (id == 0) continue;
            AccumulateCameraBounds(id, ref minX, ref minY, ref minZ,
                ref maxX, ref maxY, ref maxZ, ref any, 0);
        }
        if (!any) return false;
        cx = (minX + maxX) * 0.5f;
        cy = (minY + maxY) * 0.5f;
        cz = (minZ + maxZ) * 0.5f;
        radius = MathF.Max(1.0f, MathF.Max(
            maxX - minX, MathF.Max(maxY - minY, maxZ - minZ)) * 0.5f);
        return true;
    }

    private void AccumulateCameraBounds(ulong entityId,
        ref float minX, ref float minY, ref float minZ,
        ref float maxX, ref float maxY, ref float maxZ,
        ref bool any, int depth)
    {
        if (entityId == 0 || depth > 32) return;
        try
        {
            if (TryGetWorldTransform(entityId, out var world, 0))
            {
                float extent = MathF.Max(0.5f, MathF.Max(
                    MathF.Abs(world.Scale.X),
                    MathF.Max(MathF.Abs(world.Scale.Y),
                              MathF.Abs(world.Scale.Z))) * 0.5f);
                minX = MathF.Min(minX, world.Position.X - extent);
                minY = MathF.Min(minY, world.Position.Y - extent);
                minZ = MathF.Min(minZ, world.Position.Z - extent);
                maxX = MathF.Max(maxX, world.Position.X + extent);
                maxY = MathF.Max(maxY, world.Position.Y + extent);
                maxZ = MathF.Max(maxZ, world.Position.Z + extent);
                any = true;
            }
            int children = _host.GetEntityChildCount(entityId);
            for (int i = 0; i < children; ++i)
                AccumulateCameraBounds(_host.GetEntityChildId(entityId, i),
                    ref minX, ref minY, ref minZ,
                    ref maxX, ref maxY, ref maxZ, ref any, depth + 1);
        }
        catch (HostOperationException)
        {
        }
    }

    private bool TryGetWorldTransform(ulong entityId,
        out ViewportWorldTransform world, int depth)
    {
        world = ViewportWorldTransform.Identity;
        if (entityId == 0 || depth > 32) return false;
        float[] local = _host.GetEntityTransformById(entityId);
        ulong parentId = _host.GetEntityParentId(entityId);
        ViewportWorldTransform parent = ViewportWorldTransform.Identity;
        if (parentId != 0 && parentId != entityId &&
            TryGetWorldTransform(parentId, out var parentWorld, depth + 1))
            parent = parentWorld;
        world = ViewportTransformMath.Compose(parent, local);
        return true;
    }
    public bool SyncViewportCameraFromHost()
    {
        if (!_host.TryGetEditorCameraState(out var state)) return false;
        if (state.StateRevision <= _publishedCameraRevision &&
            _publishedCameraRevision != 0) return true;
        _publishedCameraRevision = state.StateRevision;
        Viewport.Camera = new ViewportCameraState(
            state.Projection == 1 ? ViewportProjectionType.Orthographic
                                  : ViewportProjectionType.Perspective,
            state.FocusX, state.FocusY, state.FocusZ,
            state.Yaw, state.Pitch, state.Distance,
            state.FieldOfView, state.OrthographicSize,
            state.NearPlane, state.FarPlane);
        Raise(nameof(PublishedCameraRevision));
        return true;
    }
    public int ViewportProjection
    {
        get => Viewport.Camera.Projection == ViewportProjectionType.Orthographic ? 1 : 0;
        set
        {
            var projection = value == 1
                ? ViewportProjectionType.Orthographic
                : ViewportProjectionType.Perspective;
            if (Viewport.Camera.Projection == projection) return;
            Viewport.Camera = Viewport.Camera with { Projection = projection };
            Raise(nameof(ViewportProjection));
            if (_host.IsEngineHost)
            {
                SubmitViewportCameraToHost();
            }
            else
            {
                _host.SetViewportCameraProjection(value);
            }
        }
    }

    /// 视口相机缩放
    private float _viewportZoom = 1.0f;
    public float ViewportZoom
    {
        get => _viewportZoom;
        set
        {
            if (Set(ref _viewportZoom, value))
                _host.SetViewportCameraZoom(value);
        }
    }

    // ── Viewport Input ──

    /// 转发鼠标移动事件到视口
    public void ViewportMouseMove(float x, float y) => _host.ViewportMouseMove(x, y);

    /// 转发鼠标按钮事件到视口
    public void ViewportMouseButton(int button, bool pressed) => _host.ViewportMouseButton(button, pressed);

    /// 转发鼠标滚轮事件到视口
    public void ViewportScroll(float delta) => _host.ViewportScroll(delta);

    /// 转发键盘按键事件到视口
    public void ViewportKeyDown(int key) => _host.ViewportKeyDown(key);

    /// 转发键盘释放事件到视口
    public void ViewportKeyUp(int key) => _host.ViewportKeyUp(key);

    /// 视口鼠标拾取：返回实体索引（>=0），无命中返回 -1
    public int ViewportPick(float ndcX, float ndcY) => _host.ViewportPick(ndcX, ndcY);

    // ── Gizmo ──

    public int GizmoMode
    {
        get => (int)Viewport.Tool;
        set
        {
            var tool = (ViewportTool)Math.Clamp(value, 0, 3);
            if (Viewport.Tool == tool) return;
            Viewport.Tool = tool;
            Raise(nameof(GizmoMode));
            RaiseWorkspaceHints();
            if (!_host.IsEngineHost) _host.SetGizmoMode((int)tool);
        }
    }

    public int GizmoSpace
    {
        get => Viewport.CoordinateSpace == ViewportCoordinateSpace.Local ? 1 : 0;
        set
        {
            var space = value == 1
                ? ViewportCoordinateSpace.Local
                : ViewportCoordinateSpace.World;
            if (Viewport.CoordinateSpace == space) return;
            Viewport.CoordinateSpace = space;
            Raise(nameof(GizmoSpace));
            Raise(nameof(GizmoSpaceLocal));
            RaiseWorkspaceHints();
            if (!_host.IsEngineHost) _host.SetGizmoSpace(value);
        }
    }

    /// Gizmo 空间的布尔视图：XAML ToggleButton 只能绑 bool，而 GizmoSpace 是 int，
    /// 故显式提供布尔面；写入仍经 GizmoSpace 推 host 一次。
    public bool GizmoSpaceLocal
    {
        get => GizmoSpace == 1;
        set => GizmoSpace = value ? 1 : 0;
    }

    public bool GizmoSnapEnabled
    {
        get => Viewport.GridSnap.TranslateSnap;
        set
        {
            if (Viewport.GridSnap.TranslateSnap == value) return;
            Viewport.GridSnap = Viewport.GridSnap with { TranslateSnap = value };
            Raise(nameof(GizmoSnapEnabled));
            RaiseWorkspaceHints();
            if (!_host.IsEngineHost)
                _host.SetGizmoSnap(value, Viewport.GridSnap.TranslateStep);
        }
    }

    public float GizmoSnapValue
    {
        get => Viewport.GridSnap.TranslateStep;
        set
        {
            if (!float.IsFinite(value) || value <= 0 ||
                Math.Abs(Viewport.GridSnap.TranslateStep - value) < 0.00001f)
                return;
            Viewport.GridSnap = Viewport.GridSnap with { TranslateStep = value };
            Raise(nameof(GizmoSnapValue));
            RaiseWorkspaceHints();
            if (!_host.IsEngineHost)
                _host.SetGizmoSnap(Viewport.GridSnap.TranslateSnap, value);
        }
    }

    public bool GizmoRotateSnapEnabled
    {
        get => Viewport.GridSnap.RotateSnap;
        set
        {
            if (Viewport.GridSnap.RotateSnap == value) return;
            Viewport.GridSnap = Viewport.GridSnap with { RotateSnap = value };
            Raise(nameof(GizmoRotateSnapEnabled));
            RaiseWorkspaceHints();
        }
    }

    public float GizmoRotateSnapValue
    {
        get => Viewport.GridSnap.RotateStepDegrees;
        set
        {
            if (!float.IsFinite(value) || value <= 0 ||
                Math.Abs(Viewport.GridSnap.RotateStepDegrees - value) < 0.00001f)
                return;
            Viewport.GridSnap = Viewport.GridSnap with { RotateStepDegrees = value };
            Raise(nameof(GizmoRotateSnapValue));
            RaiseWorkspaceHints();
        }
    }

    public bool GizmoScaleSnapEnabled
    {
        get => Viewport.GridSnap.ScaleSnap;
        set
        {
            if (Viewport.GridSnap.ScaleSnap == value) return;
            Viewport.GridSnap = Viewport.GridSnap with { ScaleSnap = value };
            Raise(nameof(GizmoScaleSnapEnabled));
            RaiseWorkspaceHints();
        }
    }

    public float GizmoScaleSnapValue
    {
        get => Viewport.GridSnap.ScaleStep;
        set
        {
            if (!float.IsFinite(value) || value <= 0 ||
                Math.Abs(Viewport.GridSnap.ScaleStep - value) < 0.00001f)
                return;
            Viewport.GridSnap = Viewport.GridSnap with { ScaleStep = value };
            Raise(nameof(GizmoScaleSnapValue));
            RaiseWorkspaceHints();
        }
    }

    // ── Viewport Grid ──

    public bool ViewportGridVisible
    {
        get => Viewport.GridSnap.GridVisible;
        set
        {
            if (Viewport.GridSnap.GridVisible == value) return;
            Viewport.GridSnap = Viewport.GridSnap with { GridVisible = value };
            Raise(nameof(ViewportGridVisible));
            RaiseWorkspaceHints();
            PublishViewportGridConfig();
        }
    }

    /// <summary>
    /// VP8-B：pivot 模式的可绑定面。
    ///
    /// XAML 与 UIA gate 都经这里改 pivot：直接写 <c>Viewport.PivotMode</c>
    /// 会绕过 <see cref="RaiseWorkspaceHints"/>，证据面就停在旧值上 ——
    /// 那等于让持久化验证读到一份假快照。
    /// </summary>
    public bool GizmoPivotAtPivotMode
    {
        get => Viewport.PivotMode == ViewportPivotMode.Pivot;
        set
        {
            var mode = value ? ViewportPivotMode.Pivot : ViewportPivotMode.Center;
            if (Viewport.PivotMode == mode) return;
            Viewport.PivotMode = mode;
            Raise(nameof(GizmoPivotAtPivotMode));
            RaiseWorkspaceHints();
        }
    }

    /// <summary>
    /// VP8-B：工作区偏好的诊断面（gate 读这一行，不读私有字段）。
    ///
    /// 它是一个**派生**字符串，不会自动跟随 <see cref="Viewport"/> 变化：
    /// 每个耐久字段的 setter 都必须显式调用 <see cref="RaiseWorkspaceHints"/>，
    /// 否则证据面会停在"上一次 ApplyPersistedWorkspaceState 之后的快照"——
    /// 那会让 gate 读到已经过期的值，也会让用户看到过期的诊断。
    /// </summary>
    public string ViewportWorkspaceHints
        => $"tool={(int)Viewport.Tool};space={(int)Viewport.CoordinateSpace};"
           + $"pivot={(int)Viewport.PivotMode};"
           + $"grid={(Viewport.GridSnap.GridVisible ? 1 : 0)}"
           + $";gridSize={Invariant(Viewport.GridSnap.GridSize)}"
           + $";gridOpacity={Invariant(Viewport.GridSnap.GridOpacity)}"
           + $";tsnap={(Viewport.GridSnap.TranslateSnap ? 1 : 0)}"
           + $";tstep={Invariant(Viewport.GridSnap.TranslateStep)}"
           + $";rsnap={(Viewport.GridSnap.RotateSnap ? 1 : 0)}"
           + $";rstep={Invariant(Viewport.GridSnap.RotateStepDegrees)}"
           + $";ssnap={(Viewport.GridSnap.ScaleSnap ? 1 : 0)}"
           + $";sstep={Invariant(Viewport.GridSnap.ScaleStep)}"
           + $";origin={(Viewport.Display.OriginOverlay ? 1 : 0)}"
           + $";outline={(Viewport.Display.SelectionOutline ? 1 : 0)}"
           + $";gizmo={(Viewport.Display.TransformGizmo ? 1 : 0)}"
           + $";camgizmo={(Viewport.Display.CameraGizmo ? 1 : 0)}"
           + $";bounds={(Viewport.Display.BoundsOverlay ? 1 : 0)}"
           + $";collider={(Viewport.Display.ColliderOverlay ? 1 : 0)}";

    private static string Invariant(float value)
        => value.ToString("0.###", System.Globalization.CultureInfo.InvariantCulture);

    /// <summary>
    /// VP8-B：重算 <see cref="ViewportWorkspaceHints"/> 诊断面。
    ///
    /// 所有耐久偏好字段的 setter 都调用它（包括 <see cref="ApplyPersistedWorkspaceState"/>）。
    /// 漏掉一个 setter 的后果是证据面读到**过期快照**：gate 会因此得出"偏好没保存"
    /// 的结论，而用户看到的是另一份过时的诊断 —— 两种都是假证据。
    /// </summary>
    private void RaiseWorkspaceHints()
        => Raise(nameof(ViewportWorkspaceHints));

    /// <summary>
    /// VP8-B：把已持久化的工作区偏好写进状态，并**逐项**发通知。
    ///
    /// 为什么必须逐项 Raise：XAML 绑定在 DataContext 赋值时读值。只在构造里改
    /// <see cref="Viewport"/>（不 Raise）会让复选框显示默认值、而实际状态是已保存值 ——
    /// 那就是"看起来还原了、其实没有"的假持久化。
    ///
    /// 这里**只**触碰耐久字段；相机、选择、game view、hover 都不动。
    /// </summary>
    public void ApplyPersistedWorkspaceState(ViewportWorkspaceState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        state.ApplyTo(Viewport);
        Raise(nameof(GizmoMode));
        Raise(nameof(GizmoSpace));
        Raise(nameof(GizmoPivotAtPivotMode));
        Raise(nameof(GizmoSnapEnabled));
        Raise(nameof(GizmoSnapValue));
        Raise(nameof(GizmoRotateSnapEnabled));
        Raise(nameof(GizmoRotateSnapValue));
        Raise(nameof(GizmoScaleSnapEnabled));
        Raise(nameof(GizmoScaleSnapValue));
        Raise(nameof(ViewportGridVisible));
        Raise(nameof(ViewportGridSize));
        Raise(nameof(ViewportGridOpacity));
        Raise(nameof(ViewportOriginOverlay));
        Raise(nameof(ViewportSelectionOutline));
        Raise(nameof(ViewportTransformGizmo));
        Raise(nameof(ViewportCameraGizmo));
        Raise(nameof(ViewportBoundsOverlay));
        Raise(nameof(ViewportColliderOverlay));
        Raise(nameof(ViewportWorkspaceHints));
    }

    /// <summary>VP8-B：把当前工作区偏好落盘（窗口关闭时调用；返回是否成功）。</summary>
    public bool SavePersistedWorkspaceState()
        => ViewportWorkspaceStateStore.Save(Viewport);

    public float ViewportGridSize
    {
        get => Viewport.GridSnap.GridSize;
        set
        {
            if (!float.IsFinite(value) || value <= 0 ||
                Math.Abs(Viewport.GridSnap.GridSize - value) < 0.00001f)
                return;
            Viewport.GridSnap = Viewport.GridSnap with { GridSize = value };
            Raise(nameof(ViewportGridSize));
            RaiseWorkspaceHints();
            PublishViewportGridConfig();
        }
    }

    public float ViewportGridOpacity
    {
        get => Viewport.GridSnap.GridOpacity;
        set
        {
            float clamped = float.IsFinite(value)
                ? Math.Clamp(value, 0.0f, 1.0f)
                : 1.0f;
            if (Math.Abs(Viewport.GridSnap.GridOpacity - clamped) < 0.00001f)
                return;
            Viewport.GridSnap = Viewport.GridSnap with { GridOpacity = clamped };
            Raise(nameof(ViewportGridOpacity));
            RaiseWorkspaceHints();
            PublishViewportGridConfig();
        }
    }

    private void PublishViewportGridConfig()
    {
        if (!_host.IsEngineHost) return;
        try
        {
            using (FrameTelemetry.Measure("grid.publish"))
                _host.SetViewportGridConfig(
                    Viewport.GridSnap.GridVisible && !Viewport.GameViewActive,
                    Viewport.GridSnap.GridSize,
                    Viewport.GridSnap.GridOpacity);
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException)
        {
        }
    }

    private void PublishViewportOverlays()
    {
        if (!_host.IsEngineHost) return;
        int mask = 0;
        if (!Viewport.GameViewActive)
        {
            if (Viewport.Display.OriginOverlay) mask |= 1;
            if (Viewport.Display.BoundsOverlay) mask |= 2;
            if (Viewport.Display.ColliderOverlay) mask |= 4;
        }
        try
        {
            _host.SetViewportOverlays(mask);
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException)
        {
        }
    }

    private void SyncViewportSelectionHighlight()
    {
        var ids = !Viewport.GameViewActive && Viewport.Display.SelectionOutline
            ? _hierarchySelection.OrderedEntityIds
            : Array.Empty<ulong>();
        using (FrameTelemetry.Measure("outline"))
            _host.SetViewportSelection(ids);
    }

    public bool ViewportOriginOverlay
    {
        get => Viewport.Display.OriginOverlay;
        set
        {
            if (Viewport.Display.OriginOverlay == value) return;
            Viewport.Display = Viewport.Display with { OriginOverlay = value };
            Raise(nameof(ViewportOriginOverlay));
            RaiseWorkspaceHints();
            PublishViewportOverlays();
        }
    }

    public bool ViewportSelectionOutline
    {
        get => Viewport.Display.SelectionOutline;
        set
        {
            if (Viewport.Display.SelectionOutline == value) return;
            Viewport.Display = Viewport.Display with { SelectionOutline = value };
            Raise(nameof(ViewportSelectionOutline));
            RaiseWorkspaceHints();
            SyncViewportSelectionHighlight();
        }
    }

    public bool ViewportTransformGizmo
    {
        get => Viewport.Display.TransformGizmo;
        set
        {
            if (Viewport.Display.TransformGizmo == value) return;
            Viewport.Display = Viewport.Display with { TransformGizmo = value };
            Raise(nameof(ViewportTransformGizmo));
            RaiseWorkspaceHints();
        }
    }

    public bool ViewportCameraGizmo
    {
        get => Viewport.Display.CameraGizmo;
        set
        {
            if (Viewport.Display.CameraGizmo == value) return;
            Viewport.Display = Viewport.Display with { CameraGizmo = value };
            Raise(nameof(ViewportCameraGizmo));
            RaiseWorkspaceHints();
        }
    }

    public bool ViewportBoundsOverlay
    {
        get => Viewport.Display.BoundsOverlay;
        set
        {
            if (Viewport.Display.BoundsOverlay == value) return;
            Viewport.Display = Viewport.Display with { BoundsOverlay = value };
            Raise(nameof(ViewportBoundsOverlay));
            RaiseWorkspaceHints();
            PublishViewportOverlays();
        }
    }

    public bool ViewportColliderOverlay
    {
        get => Viewport.Display.ColliderOverlay;
        set
        {
            if (Viewport.Display.ColliderOverlay == value) return;
            Viewport.Display = Viewport.Display with { ColliderOverlay = value };
            Raise(nameof(ViewportColliderOverlay));
            RaiseWorkspaceHints();
            PublishViewportOverlays();
        }
    }

    public bool ViewportGameView
    {
        get => Viewport.GameViewActive;
        set
        {
            if (Viewport.GameViewActive == value) return;
            Viewport.GameViewActive = value;
            Raise(nameof(ViewportGameView));
            PublishViewportGridConfig();
            PublishViewportOverlays();
            SyncViewportSelectionHighlight();
        }
    }

    // ── P2-F Script Editor ──
    private string _scriptText = "";
    public string ScriptText
    {
        get => _scriptText;
        set => Set(ref _scriptText, value);
    }
    private string _scriptTitle = "(no script)";
    public string ScriptTitle
    {
        get => _scriptTitle;
        private set => Set(ref _scriptTitle, value);
    }
    private int _scriptAssetIndex = -1;
    private bool _scriptDirty;
    public bool ScriptDirty
    {
        get => _scriptDirty;
        private set => Set(ref _scriptDirty, value);
    }

    // ── P3-D Script Editor：空态 + 运行时 ──
    /// 是否已打开脚本（ScriptTitle != "(no script)"）。空态驱动用。
    public bool HasScriptOpen => ScriptTitle != "(no script)";

    private bool _isRunning;
    public bool IsRunning
    {
        get => _isRunning;
        private set => Set(ref _isRunning, value);
    }

    private string _scriptError = "";
    /// P3-D D4：最近一次运行时/保存的 Lua 诊断文本（成功时空串）
    public string ScriptError
    {
        get => _scriptError;
        private set => Set(ref _scriptError, value);
    }

    // ── Pending edit（assigned ≠ executed）的 UI 状态 ──
    private string _pendingEditDescription = "";
    private PendingEditStatus _pendingEditState = PendingEditStatus.Idle;

    /// <summary>当前 GL 依赖编辑的异步状态；只有 Executed 才能被呈现为“完成”。</summary>
    public PendingEditStatus PendingEditState
    {
        get => _pendingEditState;
        private set => Set(ref _pendingEditState, value);
    }

    /// 供外部（gate）在会话事件之外强制重算派生状态
    public event Action? DerivedStateChanged;

    public MainViewModel(EditorHostService host)
    {
        _host = host ?? throw new ArgumentNullException(nameof(host));
        _hierarchySelection.Changed += OnHierarchySelectionChanged;
        _host.NativeEvent += OnNativeEvent;
        // A2/F2-05：pump/runtime �� typed failure �����Ϊ�ɹ۲� UI ״̬��
        _host.RuntimeFaulted += OnRuntimeFaulted;
        // T-6-B B4：引擎日志 poll 回调
        _host.EngineLogsPolled += OnEngineLogsPolled;
    }

    // ── A3/D1：Host 状态 → UI 投影的唯一对齐入口 ──────────────────
    // 契约：Host 是唯一事实源；集合/选择/状态栏都是它的投影。
    // usable  → 重新从 Host 拉取集合（投影对齐）
    // 不可用  → 清空投影（Closed / Fault 都不得呈现 stale state）
    private void ReconcileWithHostState(string reason)
    {
        LastReconcileReason = reason;
        if (_host.IsDisposed)
        {
            // A2/F2-08 契约：终态 Dispose 之后 view model **保留最后一帧状态**，
            // 不得再驱动或清空投影 —— host 已经不存在，投影只是快照。
            // D1 的四态不变式只适用于 host 存活期间（Closed/Opening/Fault）。
            return;
        }
        if (_host.IsOpen && _host.State == HostRuntimeState.Ready)
        {
            ReloadCollectionsFromSession();
            return;
        }
        ClearProjectProjection(reason);
    }

    /// <summary>
    /// 清空"当前 project"投影。幂等：已经是空投影时直接返回（不刷屏）。
    /// 关键：Fault 走这里，**不是**只把 <c>IsOpen</c> 置 false（A3/D1）。
    /// </summary>
    private void ClearProjectProjection(string reason)
    {
        _pendingSelectionIndex = null;
        SelectionIntentResolved = null;      // D2：意图必须随投影一起丢弃
        // teardown/fault 会作废所有在途 pending edit：不得继续显示 Submitted。
        ResetPendingEditState();
        // Slice D：在途 pick 同样随投影作废（teardown 后旧结果不得回流）。
        ResetPickState(reason);
        if (Entities.Count == 0 && Assets.Count == 0
            && HierarchyRows.Count == 0
            && _selectedEntity is null && _selectedAsset is null)
        {
            return;
        }
        int dropped = Entities.Count;
        Entities.Clear();
        Assets.Clear();
        SelectedEntity = null;
        SelectedAsset = null;
        // VP7-8：会话关闭/故障后共享选择集不得留下悬空 ID 与陈旧高亮。
        _hierarchySelection.Clear();
        SelectedHierarchyNode = null;
        HierarchyPrefabSummary = "";
        // VP7-8：Hierarchy 行是 project 的投影，必须与 Entities 一起清空；
        // 只清 Entities 会留下"没有工程却仍有树"的分叉。
        HierarchyRows.Clear();
        HierarchyRoots.Clear();
        AllEntities.Clear();
        _collapsedHierarchy.Clear();
        HierarchyProjectionChanged?.Invoke();
        RebuildFilteredEntities();
        RebuildFilteredAssets();
        Raise(nameof(HasEntities));
        Raise(nameof(HasAssets));
        HasCamera = false;
        HasRigidBody = false;
        IsRunning = false;
        StatusText = $"no project loaded ({reason})";
        LogToConsole($"project projection cleared: {reason} (dropped {dropped} local entities)");
        DerivedStateChanged?.Invoke();
    }

    // ── 会话生命周期（P1-B）────────────────────────────────
    public bool OpenProject(string manifestPath, string scenePath)
        => OpenProjectCore("open project", manifestPath,
                           () => _host.OpenProject(manifestPath, scenePath));

    /// <summary>M1-A：显式 ProjectRoot 打开（不依赖进程 CWD）。</summary>
    public bool OpenProjectRooted(string projectRoot, string manifestPath, string scenePath)
        => OpenProjectCore("open project (rooted)", manifestPath,
                           () => _host.OpenProjectRooted(projectRoot, manifestPath, scenePath));

    private bool OpenProjectCore(string operation, string manifestPath, Func<bool> open)
    {
        // A2/F2-05：bootstrap / open 的 native typed failure 在此转成可观测状态，
        // 绝不让异常逃进 XAML handler（否则会被反射派发包成 TargetInvocationException 并丢失诊断）。
        if (!TryHost(operation, open, out bool opened))
        {
            // D-5：native 工程切换已提交但整个调用失败（GL 初始化）时，
            // 边界反映实际状态，不伪装成完全成功，也不回退代次。
            var outcome = _host.LastOpenOutcome;
            if (outcome is { NativeCommitted: true })
            {
                string reason = outcome.Status == AvaloniaEditor.Native.EditorBridgeApi.EngineHostStatusGlFailed
                                || outcome.Stage == AvaloniaEditor.Native.EditorBridgeApi.EngineHostStageGlContext
                    ? "GL initialization failed"
                    : "open failed after native commit";
                LogToConsole($"[project] active: {manifestPath} — {reason}");
            }
            ReconcileWithHostState("open failed");   // A3/D1：消除"旧集合 + host 已关闭"分叉
            return false;
        }
        if (!opened)
        {
            LogToConsole("OPEN FAILED: " + _host.GetLastError());
            StatusText = "open failed (see console)";
            ReconcileWithHostState("open rejected");
            return false;
        }
        LogToConsole($"[project] opened: {manifestPath}");
        // E3 负路径：契约内缺失 GUID 资产的非致命告警（实体保留）入 Console
        var warns = _host.GetWarnings();
        if (warns.Length > 0)
            foreach (var w in warns.Split('\n'))
                if (w.Length > 0) LogToConsole("[WARN] " + w);
        ReconcileWithHostState("open succeeded");   // 集合是 Host 的投影
        PublishViewportGridConfig();
        PublishViewportOverlays();
        SyncViewportSelectionHighlight();
        // 打开 project 不继承上一代的 pending edit 结果。
        ResetPendingEditState();
        return true;
    }

    public bool SaveProject()
    {
        if (!IsOpen)
        {
            LogToConsole("Save ignored: no project");
            return false;
        }
        bool ok = _host.SaveProject();
        LogToConsole(ok ? "project saved" : "SAVE FAILED: " + _host.GetLastError());
        RefreshDirtyState();   // Save → Clean（EV_PROJECT_SAVED 亦会刷新）
        return ok;
    }

    /// P2-E 配套：清空当前会话（不落盘）。关闭工程用；丢弃未保存编辑。
    public void ResetSession()
    {
        _host.CloseProject();
        // A3/D1：关闭工程走同一个投影清理入口（A1 的 Filtered* 重建语义保留在其中）。
        ClearProjectProjection("session closed");
        _scriptAssetIndex = -1;
        ScriptTitle = "(no script)";
        ScriptText = "";
        ScriptDirty = false;
        ScriptError = "";
        IsRunning = false;
        HasCamera = false;
        HasRigidBody = false;
        Raise(nameof(HasScriptOpen));
        IsDirty = false;
        StatusText = "no project loaded";
        LogToConsole("session closed");
        DerivedStateChanged?.Invoke();
    }

    /// <summary>A3/D3：create 统一入口（生产 handler 与 gate 共用同一份语义）。</summary>
    public CreateEntityReceipt CreateEntity(string? name = null)
    {
        // D1：可执行性判断只看 Host 事实源。
        if (!_host.IsOpen || _host.State != HostRuntimeState.Ready)
        {
            // 文案"A no project"是 A1(PP-01)/A2 冻结的断言内容，不得改写。
            var refused = CreateEntityReceipt.Refused("no project");

            LogToConsole("+ Entity ignored: " + refused.Diagnostic);
            LastCreateReceipt = refused;
            return refused;
        }

        if (!_host.BeginSceneEdit("create entity"))
        {
            var failed = CreateEntityReceipt.Failed(_host.GetLastError());
            LastCreateReceipt = failed;
            return failed;
        }
        if (!TryHost("create entity", () => _host.CreateEntity(name), out int idx) || idx < 0)
        {
            _host.CancelSceneEdit();
            // host ��ʧ�ܣ���ϱ���ɼ���typed failure ���� TryHost ��¼�����ﲹ�ṹ����ִ��
            var failed = CreateEntityReceipt.Failed(_host.GetLastError());
            LogToConsole("CREATE FAILED: " + failed.Diagnostic);
            LastCreateReceipt = failed;
            return failed;
        }
        _host.CommitSceneEdit();

        string created = _host.GetEntityName(idx) ?? $"#{idx}";
        // D2：只登记索引意图；不解析事件 payload，不假设事件到达时机。
        LastCreateOrder = Entities.Any(e => e.Index == idx)
            ? "event-before-return"      // 事件已送达：集合里能看到新实体
            : "return-before-event";     // 事件尚未送达（生产路径的常态）
        _pendingSelectionIndex = idx;
        // 顺序无关性由设计保证：解析点有两个 ——
        //   strict=false：create 返回后立刻试解（legacy 顺序，事件已先到，集合已是最新）；
        //   strict=true ：集合真正刷新时试解（EngineHost 顺序，事件后到）。
        // 两种顺序最终收敛到同一 selection，不依赖时序假设。
        ResolvePendingSelectionIntent(strict: false);
        RefreshDirtyState();
        LastCreateReceipt = CreateEntityReceipt.Created(idx, created);
        return LastCreateReceipt;
    }

    private string _prefabNameInput = "";
    public string PrefabNameInput { get => _prefabNameInput; set => Set(ref _prefabNameInput, value); }
    public string PrefabTargetPath => "assets/prefabs";
    private string _prefabDiagnostic = "";
    public string PrefabDiagnostic { get => _prefabDiagnostic; private set => Set(ref _prefabDiagnostic, value); }

    public bool CreatePrefabFromSelectedEntity()
    {
        if (SelectedHierarchyNode is null && _selectedEntity is not null &&
            _selectedEntity.SceneId != 0)
            SelectedHierarchyNode = new HierarchyNodeVm(
                _selectedEntity.SceneId, _selectedEntity.Name, _selectedEntity.ParentId);
        if (SelectedHierarchyNode is null)
        {
            PrefabDiagnostic = "no entity selected";
            LogToConsole("CREATE PREFAB FAILED: no entity selected");
            return false;
        }
        if (!_host.IsOpen || _host.State != HostRuntimeState.Ready)
        {
            PrefabDiagnostic = "no project";
            LogToConsole("CREATE PREFAB FAILED: no project");
            return false;
        }
        string name = PrefabNameInput.Trim();
        if (name.Length == 0) name = SelectedHierarchyNode.Name;
        int index = _host.CreatePrefabFromEntity(
            SelectedHierarchyNode.SceneId, name);
        if (index < 0)
        {
            PrefabDiagnostic = _host.GetLastError();
            if (PrefabDiagnostic.Length == 0)
                PrefabDiagnostic = "create prefab failed";
            LogToConsole("CREATE PREFAB FAILED: " + PrefabDiagnostic);
            return false;
        }
        PrefabDiagnostic = "";
        ReloadCollectionsFromSession();
        var asset = Assets.FirstOrDefault(a => a.Index == index);
        if (asset is not null) SelectedAsset = asset;
        LogToConsole("prefab created: " + name);
        return true;
    }

    public bool DuplicateSelectedEntity(bool includeSubtree)
    {
        if (SelectedHierarchyNode is null && _selectedEntity is not null &&
            _selectedEntity.SceneId != 0)
            SelectedHierarchyNode = new HierarchyNodeVm(
                _selectedEntity.SceneId, _selectedEntity.Name, _selectedEntity.ParentId);
        if (SelectedHierarchyNode is null)
        {
            LogToConsole("DUPLICATE REFUSED: no entity selection");
            return false;
        }
        if (!_host.IsOpen || _host.State != HostRuntimeState.Ready)
        {
            LogToConsole("DUPLICATE REFUSED: no project");
            return false;
        }
        ulong created = _host.DuplicateEntity(SelectedHierarchyNode.SceneId, includeSubtree);
        if (created == 0)
        {
            LogToConsole("DUPLICATE FAILED: " + _host.GetLastError());
            return false;
        }
        ReloadCollectionsFromSession();
        var node = FindNode(created);
        if (node is not null) SelectHierarchyNode(node);
        LogToConsole("duplicated: " + (includeSubtree ? "subtree" : "entity") +
                     " #" + created);
        return true;
    }

    public CreateEntityReceipt CreateChildEntity(string? name = null)
    {
        if (SelectedHierarchyNode is null && _selectedEntity is not null &&
            _selectedEntity.SceneId != 0)
            SelectedHierarchyNode = new HierarchyNodeVm(
                _selectedEntity.SceneId, _selectedEntity.Name, _selectedEntity.ParentId);
        if (SelectedHierarchyNode is null)
        {
            var refused = CreateEntityReceipt.Refused("no parent selection");
            LastCreateReceipt = refused;
            return refused;
        }
        if (!_host.IsOpen || _host.State != HostRuntimeState.Ready)
        {
            var refused = CreateEntityReceipt.Refused("no project");
            LastCreateReceipt = refused;
            return refused;
        }
        if (!_host.BeginSceneEdit("create child"))
        {
            var failed = CreateEntityReceipt.Failed(_host.GetLastError());
            LastCreateReceipt = failed;
            return failed;
        }
        int idx = _host.CreateEntity(name);
        if (idx < 0)
        {
            _host.CancelSceneEdit();
            var failed = CreateEntityReceipt.Failed(_host.GetLastError());
            LastCreateReceipt = failed;
            return failed;
        }
        ulong id = _host.GetEntitySceneId(idx);
        if (!_host.SetEntityParent(id, SelectedHierarchyNode.SceneId, NativeReparentMode))
        {
            _host.CancelSceneEdit();
            var failed = CreateEntityReceipt.Failed(_host.GetLastError());
            LastCreateReceipt = failed;
            return failed;
        }
        _host.CommitSceneEdit();
        string created = _host.GetEntityName(idx) ?? $"#{idx}";
        ReloadCollectionsFromSession();
        SelectedHierarchyNode = FindNode(id);
        SelectHierarchyNode(SelectedHierarchyNode);
        LastCreateReceipt = CreateEntityReceipt.Created(idx, created);
        LogToConsole("child entity created: " + created);
        return LastCreateReceipt;
    }

    public bool MoveSelectedSibling(int delta)
    {
        if (SelectedHierarchyNode is null) return false;
        return MoveSiblingTo(SelectedHierarchyNode, delta);
    }

    public bool SetSelectedSiblingEdge(bool first)
    {
        if (SelectedHierarchyNode is null) return false;
        var node = SelectedHierarchyNode;
        ulong parent = node.ParentId;
        int count = parent == 0 ? _host.GetCounts().entities
                                : _host.GetEntityChildCount(parent);
        int target = first ? 0 : Math.Max(0, count - 1);
        string error;
        if (!_host.BeginSceneEdit("set sibling edge")) return false;
        if (!_host.MoveEntitySibling(node.SceneId, target))
        {
            _host.CancelSceneEdit();
            return false;
        }
        _host.CommitSceneEdit();
        RebuildHierarchy();
        var kept = FindNode(node.SceneId);
        if (kept is not null) SelectHierarchyNode(kept);
        RefreshDirtyState();
        return true;
    }

    private bool MoveSiblingTo(HierarchyNodeVm node, int delta)
    {
        ulong parent = node.ParentId;
        int count = parent == 0 ? _host.GetCounts().entities
                                : _host.GetEntityChildCount(parent);
        int index = -1;
        for (int i = 0; i < count; i++)
        {
            ulong id = parent == 0 ? _host.GetEntitySceneId(i)
                                   : _host.GetEntityChildId(parent, i);
            if (id == node.SceneId) { index = i; break; }
        }
        if (index < 0) return false;
        int target = Math.Clamp(index + delta, 0, Math.Max(0, count - 1));
        if (target == index) return true;
        if (!_host.MoveEntitySibling(node.SceneId, target) )
            return false;
        RebuildHierarchy();
        var kept = FindNode(node.SceneId);
        if (kept is not null) SelectHierarchyNode(kept);
        RefreshDirtyState();
        return true;
    }
    public bool ReparentSelectedToRoot()
    {
        if (SelectedHierarchyNode is null) return false;
        return ReparentNode(SelectedHierarchyNode, null);
    }

    public bool ReparentNode(HierarchyNodeVm? child, HierarchyNodeVm? parent)
    {
        if (child is null) return false;
        ulong parentId = parent?.SceneId ?? 0;
        if (!_host.BeginSceneEdit("reparent entity"))
        {
            LogToConsole("REPARENT FAILED: " + _host.GetLastError());
            return false;
        }
        if (!_host.SetEntityParent(child.SceneId, parentId, NativeReparentMode))
        {
            _host.CancelSceneEdit();
            LogToConsole("REPARENT FAILED: " + _host.GetLastError());
            return false;
        }
        _host.CommitSceneEdit();
        ReloadCollectionsFromSession();
        SelectedHierarchyNode = FindNode(child.SceneId);
        SelectHierarchyNode(SelectedHierarchyNode);
        LogToConsole("reparented: " + child.Name);
        return true;
    }
    private HierarchyNodeVm? FindNode(ulong sceneId)
    {
        HierarchyNodeVm? Find(IEnumerable<HierarchyNodeVm> nodes)
        {
            foreach (var node in nodes)
            {
                if (node.SceneId == sceneId) return node;
                var hit = Find(node.Children);
                if (hit is not null) return hit;
            }
            return null;
        }
        return HierarchyRows.FirstOrDefault(n => n.SceneId == sceneId)
               ?? Find(HierarchyRoots);
    }

    private void RebuildHierarchy()
    {
        ulong keepId = _selectedHierarchyNode?.SceneId ?? 0;
        var source = new HostHierarchySource(_host);
        var projection = HierarchyProjectionBuilder.Build(
            source, _collapsedHierarchy, _searchText);
        HierarchyRoots.Clear();
        HierarchyRows.Clear();
        AllEntities.Clear();
        var rootIndexById = new Dictionary<ulong, int>();
        int rootCount = _host.GetCounts().entities;
        for (int i = 0; i < rootCount; i++)
            rootIndexById[_host.GetEntitySceneId(i)] = i;

        var seen = new HashSet<ulong>();
        void AddAllEntities(HierarchyProjectionNode node, int rootIndex)
        {
            if (!seen.Add(node.Identity.EntityId)) return;
            AllEntities.Add(new EntityVm(rootIndex, node.Name,
                node.Identity.EntityId, node.ParentEntityId));
            foreach (var child in node.Children)
                AddAllEntities(child, -1);
        }
        foreach (var root in projection.Roots)
            AddAllEntities(root, rootIndexById.TryGetValue(
                root.Identity.EntityId, out var index) ? index : -1);

        foreach (var row in projection.VisibleRows)
        {
            var node = new HierarchyNodeVm(
                row.Identity.EntityId, row.Name, row.ParentEntityId,
                row.Depth, row.HasChildren, row.IsExpanded,
                HierarchyIcons.ForKind(row.Presentation.ComponentSummary),
                row.Presentation.PrefabBadge);
            HierarchyRows.Add(node);
            if (row.ParentEntityId == 0) HierarchyRoots.Add(node);
        }

        // VP7-6：Hierarchy 抬头显示的是**本投影**统计出来的实例状态，
        // 不是 Inspector 里“当前选中实例”的那条字符串。
        HierarchyPrefabSummary = source.InstanceCount == 0
            ? ""
            : source.AttentionCount > 0
                ? $"{source.InstanceCount} prefab instance(s) - {source.AttentionCount} need attention"
                : $"{source.InstanceCount} prefab instance(s) - all up to date";

        if (keepId != 0)
        {
            var kept = FindNode(keepId);
            if (kept is not null)
            {
                SelectedHierarchyNode = kept;
                SetSelectedEntityCore(
                    AllEntities.FirstOrDefault(e => e.SceneId == keepId),
                    refreshInspector: false, forceNotify: false);
            }
        }

        // VP7-3：投影重建后必须把控件的可视选择重新对齐到共享选择集，
        // 否则 Ctrl+A/删除/撤销后行高亮会停留在旧实例上。
        HierarchyProjectionChanged?.Invoke();
    }

    /// <summary>VP7-3：投影（行集合）已重建，View 需按共享选择集重新同步可视选择。</summary>
    public event Action? HierarchyProjectionChanged;

    private string _hierarchyPrefabSummary = "";
    public string HierarchyPrefabSummary
    {
        get => _hierarchyPrefabSummary;
        private set => Set(ref _hierarchyPrefabSummary, value);
    }

    private static bool SameHierarchyRow(HierarchyNodeVm a, HierarchyNodeVm b)
        => a.SceneId == b.SceneId && a.Name == b.Name &&
           a.ParentId == b.ParentId && a.Depth == b.Depth &&
           a.HasChildren == b.HasChildren && a.IsExpanded == b.IsExpanded &&
           a.Badge == b.Badge && ReferenceEquals(a.IconGeometry, b.IconGeometry);

    private void ApplyHierarchyRows(IReadOnlyList<HierarchyNodeVm> next)
    {
        var wanted = next.Select(n => n.SceneId).ToHashSet();
        for (int i = HierarchyRows.Count - 1; i >= 0; --i)
            if (!wanted.Contains(HierarchyRows[i].SceneId)) HierarchyRows.RemoveAt(i);

        for (int i = 0; i < next.Count; i++)
        {
            if (i < HierarchyRows.Count &&
                SameHierarchyRow(HierarchyRows[i], next[i]))
                continue;

            int existing = -1;
            for (int j = i; j < HierarchyRows.Count; j++)
                if (HierarchyRows[j].SceneId == next[i].SceneId) { existing = j; break; }
            if (existing >= 0)
            {
                if (existing != i) HierarchyRows.Move(existing, i);
                if (!SameHierarchyRow(HierarchyRows[i], next[i]))
                    HierarchyRows[i] = next[i];
            }
            else
            {
                HierarchyRows.Insert(i, next[i]);
            }
        }
        while (HierarchyRows.Count > next.Count)
            HierarchyRows.RemoveAt(HierarchyRows.Count - 1);
    }

    public event Action<ulong>? HierarchyAnchorChanged;
    private sealed class HostHierarchySource : IHierarchySceneSource
    {
        private readonly EditorHostService _host;
        private readonly Dictionary<ulong, PrefabRowState> _reconcileCache = new();
        public HostHierarchySource(EditorHostService host) => _host = host;

        /// <summary>VP7-5/VP7-6：本次投影扫描中真实存在的 Prefab 实例数。</summary>
        public int InstanceCount { get; private set; }

        /// <summary>需要用户注意（冲突/恢复/源不可用/过期）的实例数。</summary>
        public int AttentionCount { get; private set; }

        private readonly record struct PrefabRowState(
            bool OutOfDate, bool SourceUnavailable);

        public IReadOnlyList<ulong> RootEntityIds
        {
            get
            {
                var roots = new List<ulong>();
                int count = _host.GetCounts().entities;
                for (int i = 0; i < count; i++)
                {
                    ulong id = _host.GetEntitySceneId(i);
                    if (id != 0) roots.Add(id);
                }
                return roots;
            }
        }
        public IReadOnlyList<ulong> ChildrenOf(ulong entityId)
        {
            var children = new List<ulong>();
            int count = _host.GetEntityChildCount(entityId);
            for (int i = 0; i < count; i++)
            {
                ulong id = _host.GetEntityChildId(entityId, i);
                if (id != 0) children.Add(id);
            }
            return children;
        }
        public string NameOf(ulong entityId)
            => _host.GetEntityNameById(entityId) ?? $"?{entityId}";
        public HierarchyNodePresentation PresentationOf(ulong entityId)
        {
            string summary = "Entity";
            int count = _host.GetComponentCountById(entityId);
            for (int i = 0; i < count; i++)
            {
                string type = _host.GetComponentTypeAtById(entityId, i);
                if (type == "Camera") { summary = "Camera"; break; }
                if (type == "Mesh") summary = "Mesh";
                if (type == "RigidBody") summary = "Physics";
            }
            string json = _host.GetPrefabInstanceJson(entityId);
            if (string.IsNullOrWhiteSpace(json)) return new HierarchyNodePresentation(summary, "");
            try
            {
                using var doc = JsonDocument.Parse(json);
                var root = doc.RootElement;
                if (!root.TryGetProperty("isInstance", out var inst) ||
                    !inst.GetBoolean())
                    return new HierarchyNodePresentation(summary, "");
                summary = "Prefab";
                ++InstanceCount;
                ulong rootId = root.TryGetProperty("rootSceneEntityId", out var r)
                    ? r.GetUInt64() : 0;
                string state = root.TryGetProperty("syncState", out var s)
                    ? s.GetString() ?? "" : "";
                bool legacySource = root.TryGetProperty("legacySourceIdentity", out var l) &&
                    l.GetBoolean();
                int conflictCount = root.TryGetProperty("conflictCount", out var cc)
                    ? cc.GetInt32() : 0;
                var reconcile = QueryReconcileState(rootId, legacySource);
                string badge = PrefabBadge(state, legacySource, conflictCount,
                                           reconcile.OutOfDate, reconcile.SourceUnavailable);
                if (badge is "CONFLICT" or "RECOVERY" or "NO-SRC" or "OUTDATED")
                    ++AttentionCount;
                return new HierarchyNodePresentation(
                    summary, badge, HasPrefabInstance: true);
            }
            catch
            {
                return new HierarchyNodePresentation(summary, "");
            }
        }

        private PrefabRowState QueryReconcileState(ulong rootId, bool legacySource)
        {
            if (rootId == 0 || legacySource) return default;
            if (_reconcileCache.TryGetValue(rootId, out var cached)) return cached;
            var state = default(PrefabRowState);
            string json = _host.GetPrefabReconciliationStatus(rootId);
            if (!string.IsNullOrWhiteSpace(json))
            {
                try
                {
                    using var doc = JsonDocument.Parse(json);
                    var root = doc.RootElement;
                    state = new PrefabRowState(
                        root.TryGetProperty("outOfDate", out var od) &&
                            od.ValueKind == JsonValueKind.True,
                        root.TryGetProperty("sourceUnavailable", out var su) &&
                            su.ValueKind == JsonValueKind.True);
                }
                catch { }
            }
            _reconcileCache[rootId] = state;
            return state;
        }

        /// <summary>
        /// VP7-5 冻结优先级：
        /// CONFLICT &gt; NO-SRC &gt; RECOVERY &gt; OUTDATED &gt; OVR &gt; PENDING &gt; PFX。
        /// 只有后端真实返回的状态才产生徽标，绝不伪造。
        /// </summary>
        private static string PrefabBadge(string syncState, bool legacySource,
                                          int conflictCount, bool outOfDate,
                                          bool sourceUnavailable)
        {
            if (syncState == "conflict" || conflictCount > 0) return "CONFLICT";
            if (sourceUnavailable && !legacySource) return "NO-SRC";
            if (syncState == "recovery_required") return "RECOVERY";
            if (outOfDate) return "OUTDATED";
            if (syncState == "overrides") return "OVR";
            if (syncState == "apply_pending") return "PENDING";
            return "PFX";
        }
    }

    public void ToggleHierarchyNode(HierarchyNodeVm? node)
    {
        if (node is null || !node.HasChildren) return;
        if (!_collapsedHierarchy.Remove(node.SceneId))
            _collapsedHierarchy.Add(node.SceneId);
        RebuildHierarchy();
        var kept = FindNode(node.SceneId);
        if (kept is not null) SelectHierarchyNode(kept);
    }

    private HierarchyNodeVm? BuildHierarchyNode(ulong sceneId, string name,
                                                ulong parentId,
                                                HashSet<ulong> seen,
                                                int rootIndex = -1, int depth = 0)
    {
        int childCount = _host.GetEntityChildCount(sceneId);
        var node = new HierarchyNodeVm(sceneId, name, parentId, depth,
            childCount > 0, !_collapsedHierarchy.Contains(sceneId));
        AllEntities.Add(new EntityVm(rootIndex, name, sceneId, parentId));
        HierarchyRows.Add(node);
        if (childCount <= 0) return node;
        if (!node.IsExpanded) return node;
        for (int i = 0; i < childCount; i++)
        {
            ulong childId = _host.GetEntityChildId(sceneId, i);
            if (childId == 0 || !seen.Add(childId)) continue;
            string childName = _host.GetEntityNameById(childId) ?? $"?{childId}";
            var child = BuildHierarchyNode(childId, childName, sceneId, seen, -1, depth + 1);
            if (child is not null) node.Children.Add(child);
        }
        return node;
    }

    /// <summary>
    /// A3/D2：解析并消费选择意图。幂等；**不伪造选择**。
    /// <paramref name="strict"/> 区分两个调用点的语义：
    /// <list type="bullet">
    /// <item>false（create 返回后）：集合可能仍是旧快照，目标暂时不在其中
    ///       —— 这是 EngineHost 的常态，意图必须**保留**给随后的刷新。</item>
    /// <item>true（刷新时）：集合已是最新，此时目标仍不存在说明意图确实不可满足
    ///       —— 丢弃，绝不落到无关实体上。</item>
    /// </list>
    /// </summary>
    private void ResolvePendingSelectionIntent(bool strict)
    {
        if (_pendingSelectionIndex is not int wanted) return;
        var hit = Entities.FirstOrDefault(e => e.Index == wanted);
        if (hit is null)
        {
            if (strict)
            {
                _pendingSelectionIndex = null;
                SelectionIntentResolved = null;   // 不可满足的意图被丢弃
                return;
            }
            return;                              // 保留意图，等真实刷新
        }
        _pendingSelectionIndex = null;
        // The resolved intent is a real selection, not just an inspector cursor:
        // feed the authority first so the badge and viewport highlight publish
        // from the actual service state instead of guessing from the pending id.
        if (hit.SceneId != 0)
            PendingSelectionResolution.Apply(hit.SceneId, _hierarchySelection);
        SelectedHierarchyNode = FindNode(hit.SceneId);
        // C1：选择意图解析必须**通知**控件（否则列表仍高亮旧项）。
        // 刷新由本方法显式完成，因此 core 不再重复刷新 Inspector。
        SetSelectedEntityCore(hit, refreshInspector: false);
        RefreshInspectorFromSession();
        SelectionIntentResolved = wanted;
    }

    /// <summary>P2-C2 兼容入口（HRC-1 gate 使用）；语义已收敛到 <see cref="CreateEntity"/>。</summary>
    public bool CreateEntityFromVm(string? name = null) => CreateEntity(name).Succeeded;

    // ── P2-C2 实体回路：Rename / Delete ──
    public bool RenameSelected(string newName)
    {
        if (_selectedEntity is null || string.IsNullOrWhiteSpace(newName))
        {
            LogToConsole("rename ignored: no selection or empty name");
            return false;
        }
        bool ok = _selectedEntity.SceneId != 0
            ? _host.RenameEntityById(_selectedEntity.SceneId, newName)
            : _host.RenameEntity(_selectedEntity.Index, newName);
        LogToConsole(ok ? $"renamed: {_selectedEntity.Name} -> {newName}"
                        : "RENAME FAILED: " + _host.GetLastError());
        if (ok) ReloadCollectionsFromSession();   // 事件也会触发，双保险
        return ok;
    }

    public bool DeleteSelected()
    {
        // VP7-2：删除作用于共享选择集，而不是 legacy 单实体槽位。
        // 祖先覆盖后代（与 Gizmo/多选变换同一规则），整批在一个事务内提交。
        var ids = TopLevelSelectedSceneEntityIds();
        if (ids.Count == 0)
        {
            if (_selectedEntity is null)
            {
                LogToConsole("delete ignored: no selection");
                return false;
            }
            return DeleteEntitiesCore(new[] { _selectedEntity.SceneId != 0
                ? _selectedEntity.SceneId : 0 }, _selectedEntity);
        }
        return DeleteEntitiesCore(ids, _selectedEntity);
    }

    /// <summary>
    /// 批量删除：一次 Begin/Commit，任一失败则整批 Cancel，Undo 为一步。
    /// 删除后选择推进到最近一个存活的兄弟/父节点，绝不落到被删实体上。
    /// </summary>
    private bool DeleteEntitiesCore(IReadOnlyList<ulong> sceneIds, EntityVm? legacy)
    {
        string label = sceneIds.Count == 1 ? "delete entity" : "delete entities";
        // VP7-2/VP7-10：先按当前投影算好"下一个存活邻居"，删除并重建后再按 ID 定位。
        ulong neighbourId = FindNeighbourSceneId(sceneIds);
        if (!_host.BeginSceneEdit(label))
        {
            LogToConsole("DELETE FAILED: " + _host.GetLastError());
            return false;
        }
        int deleted = 0;
        string firstName = "";
        bool ok = true;
        foreach (ulong id in sceneIds)
        {
            if (id == 0) continue;
            string name = _host.GetEntityNameById(id) ?? "#" + id;
            if (deleted == 0) firstName = name;
            if (!_host.DeleteEntityById(id))
            {
                LogToConsole("DELETE FAILED: " + _host.GetLastError());
                ok = false;
                break;
            }
            ++deleted;
        }
        if (ok && deleted == 0 && legacy is not null)
        {
            // legacy 索引通道（SceneId 未知的旧投影）
            string name = legacy.Name;
            if (!_host.DeleteEntity(legacy.Index))
            {
                LogToConsole("DELETE FAILED: " + _host.GetLastError());
                ok = false;
            }
            else
            {
                deleted = 1;
                firstName = name;
            }
        }
        if (!ok || deleted == 0)
        {
            _host.CancelSceneEdit();
            RefreshDirtyState();
            return false;
        }
        _host.CommitSceneEdit();
        RefreshDirtyState();
        LogToConsole($"deleted: {firstName}" +
            (deleted > 1 ? $" (+{deleted - 1} more)" : ""));

        // A3/D2：删除成功即失效任何待解析的意图，避免旧意图落到新实体上。
        _pendingSelectionIndex = null;
        SelectionIntentResolved = null;
        SelectedEntity = null;
        SelectedHierarchyNode = null;
        _hierarchySelection.Clear();
        ReloadCollectionsFromSession();
        var neighbour = FindNode(neighbourId)
                         ?? HierarchyRows.FirstOrDefault();
        if (neighbour is not null)
            _hierarchySelection.SelectSingle(neighbour.SceneId);
        SelectHierarchyNode(neighbour);
        return true;
    }

    /// <summary>
    /// VP7-2：删除前按当前可见顺序算出最近存活邻居 —— 取集合中最后一行的
    /// 下一个可见行，没有则取上一行，都没有则用首个非选中行。
    /// </summary>
    private ulong FindNeighbourSceneId(IReadOnlyList<ulong> removedIds)
    {
        var removed = removedIds.Where(id => id != 0).ToHashSet();
        int lastIndex = -1;
        for (int i = 0; i < HierarchyRows.Count; i++)
            if (removed.Contains(HierarchyRows[i].SceneId)) lastIndex = i;
        if (lastIndex >= 0)
        {
            for (int i = lastIndex + 1; i < HierarchyRows.Count; i++)
                if (!removed.Contains(HierarchyRows[i].SceneId))
                    return HierarchyRows[i].SceneId;
            for (int i = lastIndex - 1; i >= 0; i--)
                if (!removed.Contains(HierarchyRows[i].SceneId))
                    return HierarchyRows[i].SceneId;
        }
        return HierarchyRows.FirstOrDefault(r => !removed.Contains(r.SceneId))
                   ?.SceneId ?? 0;
    }

    private bool _canUndoScene;
    public bool CanUndoScene { get => _canUndoScene; private set => Set(ref _canUndoScene, value); }
    private bool _canRedoScene;
    public bool CanRedoScene { get => _canRedoScene; private set => Set(ref _canRedoScene, value); }

    public bool UndoScene()
    {
        var name = _selectedEntity?.Name;
        ulong sceneId = _selectedEntity?.SceneId ?? 0;
        if (!_host.UndoSceneEdit())
        {
            LogToConsole("undo ignored: " + _host.GetLastError());
            return false;
        }
        ReloadCollectionsFromSession();
        // VP7-10：撤销/重做保持共享选择集按稳定 Scene Entity ID 恢复，
        // 批删撤销后原选择集重新出现，不再退化成单实体。
        if (_hierarchySelection.SelectedEntityIds.Count > 0)
        {
            ulong primary = _hierarchySelection.PrimaryEntityId;
            _hierarchySelection.ReconcileVisible(
                Entities.Where(e => e.SceneId != 0).Select(e => e.SceneId).ToHashSet());
            var primaryNode = FindNode(_hierarchySelection.PrimaryEntityId != 0
                ? _hierarchySelection.PrimaryEntityId : primary);
            if (primaryNode is not null) SelectHierarchyNode(primaryNode);
        }
        else if (!string.IsNullOrEmpty(name))
        {
            if (sceneId != 0)
            {
                var node = FindNode(sceneId);
                if (node is null) { RebuildHierarchy(); node = FindNode(sceneId); }
                if (node is not null)
                {
                    _hierarchySelection.SelectSingle(sceneId);
                    SelectHierarchyNode(node);
                }
            }
            else SelectedEntity = AllEntities.FirstOrDefault(e => e.Name == name);
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole("undo applied");
        return true;
    }

    public bool RedoScene()
    {
        var name = _selectedEntity?.Name;
        ulong sceneId = _selectedEntity?.SceneId ?? 0;
        if (!_host.RedoSceneEdit())
        {
            LogToConsole("redo ignored: " + _host.GetLastError());
            return false;
        }
        ReloadCollectionsFromSession();
        if (_hierarchySelection.SelectedEntityIds.Count > 0)
        {
            _hierarchySelection.ReconcileVisible(
                Entities.Where(e => e.SceneId != 0).Select(e => e.SceneId).ToHashSet());
            var primaryNode = FindNode(_hierarchySelection.PrimaryEntityId);
            if (primaryNode is not null) SelectHierarchyNode(primaryNode);
        }
        else if (!string.IsNullOrEmpty(name))
        {
            if (sceneId != 0)
            {
                var node = FindNode(sceneId);
                if (node is null) { RebuildHierarchy(); node = FindNode(sceneId); }
                if (node is not null)
                {
                    _hierarchySelection.SelectSingle(sceneId);
                    SelectHierarchyNode(node);
                }
            }
            else SelectedEntity = AllEntities.FirstOrDefault(e => e.Name == name);
        }
        RefreshInspectorFromSession();
        RefreshDirtyState();
        LogToConsole("redo applied");
        return true;
    }

    private void RefreshUndoRedoState()
    {
        CanUndoScene = _host.CanUndoSceneEdit();
        CanRedoScene = _host.CanRedoSceneEdit();
    }

    // ── P2-D Asset Browser：Assign Sprite 到选中实体 ──
    public bool AssignSpriteToSelected()
    {
        if (_selectedEntity is null || _selectedAsset is null)
        {
            LogToConsole("assign ignored: need entity + asset selection");
            return false;
        }
        // accepted ≠ executed：在上一笔 pending edit 尚未结算前不再排队，
        // 否则 managed 侧的单笔回执跟踪会丢失前一笔的执行结果。
        if (PendingEditState == PendingEditStatus.Submitted)
        {
            LogToConsole("assign ignored: a pending edit is already awaiting its frame result");
            return false;
        }

        int assetIndex = _selectedAsset.Index;
        string assetPath = _selectedAsset.Path;
        int entityIndex = _selectedEntity.Index;
        string entityName = _selectedEntity.Name;

        bool accepted = _host.AssignSprite(assetIndex, entityIndex);
        if (!accepted)
        {
            LogToConsole("ASSIGN REJECTED: " + _host.GetLastError());
            return false;
        }

        // 只报告“已受理”。成功/失败必须等帧内执行回执（PendingEditCompleted）。
        NotePendingEditSubmitted($"assign sprite {assetPath} -> {entityName}");
        return true;
    }

    // ── M1-E：资产导入（统一 native 导入服务 → RevisionStore）──
    /// path 为源文件绝对路径（或工程内相对路径，供无头/门禁使用）；
    /// 拷贝、目标目录、冲突、GUID 与 revision 提交由 native 负责。type 0=Texture 1=Script。
    public bool ImportAssetFromPath(string path, int type)
    {
        if (!IsOpen)
        {
            LogToConsole("import ignored: no project");
            return false;
        }
        int idx = _host.ImportAsset(path, type);
        if (idx < 0)
        {
            LogToConsole("IMPORT FAILED: " + _host.GetLastError());
            return false;
        }
        ReloadCollectionsFromSession();   // EV_ASSET_IMPORTED 亦触发，双保险
        LogToConsole($"asset imported: {path} (#{idx})");
        return true;
    }

    // ── P3-C：资产重命名（GUID 不变 → 绑定稳定）──
    public bool RenameAssetFromVm(int assetIndex, string newName)
    {
        if (!IsOpen)
        {
            LogToConsole("rename asset ignored: no project");
            return false;
        }
        bool ok = _host.RenameAsset(assetIndex, newName);
        LogToConsole(ok ? $"asset renamed: {newName}"
                        : "RENAME ASSET FAILED: " + _host.GetLastError());
        if (ok) ReloadCollectionsFromSession();
        return ok;
    }

    // ── P3-B：Assign Script 到选中实体（契约内实体级脚本绑定）──
    public bool AssignScriptToSelected()
    {
        if (_selectedEntity is null || _selectedAsset is null)
        {
            LogToConsole("assign script ignored: need entity + asset selection");
            return false;
        }
        bool ok = _host.AssignScript(_selectedAsset.Index, _selectedEntity.Index);
        LogToConsole(ok ? $"assigned script {_selectedAsset.Path} -> {_selectedEntity.Name}"
                        : "ASSIGN SCRIPT FAILED: " + _host.GetLastError());
        if (ok) RefreshInspectorFromSession();   // 刷新 SelectedScript
        return ok;
    }

    // ── P2-F Script Editor：装载 / 保存游戏脚本 ──
    public bool OpenScript(int assetIndex)
    {
        var title = Assets.FirstOrDefault(a => a.Index == assetIndex)?.Path ?? "?";
        string text = _host.ScriptRead(assetIndex);
        if (text.Length == 0 && _host.GetLastError().Length > 0)
        {
            LogToConsole("SCRIPT READ FAILED: " + _host.GetLastError());
            return false;
        }
        _scriptAssetIndex = assetIndex;
        ScriptTitle = title;
        ScriptText = text;
        ScriptDirty = false;
        ScriptError = "";
        Raise(nameof(HasScriptOpen));
        LogToConsole($"script loaded: {title} ({text.Length} chars)");
        return true;
    }

    public bool SaveScript()
    {
        if (_scriptAssetIndex < 0)
        {
            LogToConsole("script save ignored: no script open");
            return false;
        }
        bool ok = _host.ScriptSave(_scriptAssetIndex, ScriptText);
        LogToConsole(ok ? $"script saved: {ScriptTitle}"
                        : "SCRIPT SAVE FAILED: " + _host.GetLastError());
        if (ok) ScriptDirty = false;
        return ok;
    }

    public void MarkScriptEdited() => ScriptDirty = true;

    // ── P3-D 运行时：Play / Reload / Stop（D3 保存→重载生效 + _PERSIST；D4 错误恢复）──

    /// 从指定脚本资产启动运行时；assetIndex<0 = 项目 director。
    public bool PlayScript(int assetIndex = -1)
    {
        if (!IsOpen)
        {
            LogToConsole("Play ignored: no project");
            return false;
        }
        // D4：若脚本还有未保存编辑，先落盘再 Play，避免运行陈旧内容
        if (ScriptDirty && _scriptAssetIndex >= 0)
        {
            LogToConsole("Play: saving unsaved script edits first");
            SaveScript();
        }
        // A2/F2-05：Play 的 native typed failure 不得逃出 handler；失败已由 TryHost 呈现为 UI 状态。
        if (!TryHost("play", () => _host.Play(assetIndex), out bool ok))
        {
            IsRunning = false;
            return false;
        }
        if (ok)
        {
            IsRunning = true;
            ScriptError = "";
            LogToConsole($"PLAY started (script asset#{(assetIndex < 0 ? "<director>" : assetIndex.ToString())})");
        }
        else
        {
            ScriptError = _host.GetRuntimeError();
            if (ScriptError.Length == 0) ScriptError = _host.GetLastError();
            LogToConsole("PLAY FAILED: " + _host.GetRuntimeError() + " | " + _host.GetLastError());
        }
        return ok;
    }

    /// 热重载当前运行脚本：保留 _PERSIST，随后重新 OnCreate。
    public bool ReloadActiveScript()
    {
        if (!IsRunning)
        {
            LogToConsole("Reload ignored: not playing");
            return false;
        }
        if (!TryHost("reload", () => _host.Reload(), out bool ok))
        {
            IsRunning = false;
            return false;
        }
        if (ok)
        {
            ScriptError = "";
            LogToConsole("RELOAD ok (persist preserved)");
        }
        else
        {
            ScriptError = _host.GetRuntimeError();
            LogToConsole("RELOAD FAILED: " + _host.GetRuntimeError());
        }
        return ok;
    }

    public void StopPlaying()
    {
        if (!IsRunning) return;
        // A2/F2-05：faulted host 上 Stop 会返回 typed ShutdownFailed；
        // 失败也必须结束"运行中"的 UI 状态（runtime 已不可用），并显式上报。
        if (!TryHost("stop", _host.Stop))
        {
            IsRunning = false;
            return;
        }
        IsRunning = false;
        ScriptError = "";
        LogToConsole("STOP -> edit state restored");
    }

    /// P3-D D3b：运行态 `_PERSIST[key]` 整型探针（非运行/取不到返回 default）
    public int RuntimePersistInt(string key, int defaultVal)
    {
        if (!IsRunning) return defaultVal;
        return _host.GetRuntimePersistInt(key, defaultVal);
    }

    public void ApplyInspectorPosition()
    {
        if (_selectedEntity is null) return;
        if (!TryParse(PosX, out var x) || !TryParse(PosY, out var y) ||
            !TryParse(PosZ, out var z))
        {
            LogToConsole("invalid transform input");
            return;
        }
        if (!TryParse(RotX, out var rx) || !TryParse(RotY, out var ry) ||
            !TryParse(RotZ, out var rz) || !TryParse(ScaleX, out var sx) ||
            !TryParse(ScaleY, out var sy) || !TryParse(ScaleZ, out var sz))
        {
            return;
        }
            LogToConsole("invalid rotation/scale input");
        bool set = _selectedEntity.SceneId != 0
            ? _host.SetEntityTransformById(_selectedEntity.SceneId,
                                           new[] { x, y, z, rx, ry, rz, sx, sy, sz })
            : _host.SetEntityTransform(_selectedEntity.Index,
                                       new[] { x, y, z, rx, ry, rz, sx, sy, sz });
        if (set)
        {
            RefreshInspectorFromSession();
            RefreshDirtyState();
            LogToConsole($"transform applied: {_selectedEntity.Name}");
        }
        else
            LogToConsole("SET FAILED: " + _host.GetLastError());
    }

    // ── Session 事件订阅（P1-B 事件流：Pane 不互相调用）─────

    /// <summary>A7-C04/G2-05：事件必须已在 UI 线程消费；越界即视为契约违例。</summary>
    public int OffUiThreadEventCount { get; private set; }
    public int ConsumedEventCount { get; private set; }

    /// <summary>C1：请求已受理（尚未执行）。不得在此处报告成功。</summary>
    public void NotePendingEditSubmitted(string description)
    {
        _pendingEditDescription = description;
        PendingEditState = PendingEditStatus.Submitted;
        LogToConsole($"PENDING EDIT SUBMITTED: {description} "
                     + "(accepted; execution result arrives on a later frame)");
    }

    /// <summary>
    /// C2：帧内执行回执。只有 executed=true 才更新为“已完成”；
    /// 失败时诊断进入 ScriptError / Console，并由 View 同步到状态栏。
    /// </summary>
    public void CompletePendingEdit(bool executed, string diagnostic)
    {
        string description = _pendingEditDescription.Length > 0
            ? _pendingEditDescription
            : "pending edit";
        _pendingEditDescription = "";

        if (executed)
        {
            PendingEditState = PendingEditStatus.Executed;
            // 不清空 ScriptError：它可能属于无关的 Lua / Play 诊断，不能被一次成功覆盖。
            StatusText = $"pending edit executed: {description}";
            LogToConsole($"PENDING EDIT EXECUTED: {description}");
            return;
        }

        PendingEditState = PendingEditStatus.Failed;
        string text = string.IsNullOrWhiteSpace(diagnostic)
            ? "native execution failed without a diagnostic"
            : diagnostic;
        ReportPendingEditFailure($"{description}: {text}");
    }

    /// <summary>A7-C03：GL 依赖 edit 在帧内失败时的对外报告入口。</summary>
    public void ReportPendingEditFailure(string diagnostic)
    {
        PendingEditState = PendingEditStatus.Failed;
        ScriptError = diagnostic;
        StatusText = "pending edit failed (see console)";
        LogToConsole("PENDING EDIT FAILED: " + diagnostic);
    }

    private void ResetPendingEditState()
    {
        _pendingEditDescription = "";
        PendingEditState = PendingEditStatus.Idle;
    }

    // ── Slice D：production viewport pick 投影（D-C4）───────────────
    //
    // 与 B 的四态同构：**受理 ≠ 选中**。D3 的 PICK 是 request → 下一帧 → fetch，
    // 因此"Dispatch 返回 Accepted" 只能把状态推到 Pending，绝不能改选中。

    /// <summary>D-C4：pick 的在途状态。</summary>
    public enum PickRequestState
    {
        /// <summary>没有在途请求。</summary>
        Idle,
        /// <summary>native 已受理，结果将在下一次 pump 帧之后产出。</summary>
        Pending,
        /// <summary>已有在途请求，本次点击被 native 拒绝（PICK_BUSY），在途请求不被替换。</summary>
        Busy,
    }

    /// <summary>D-C5：身份解析 seam（v1.4 起由 native <c>entity_index</c> 驱动）。</summary>
    public IPickIdentityResolver PickIdentity { get; set; } = new PacketPickIdentityResolver();

    private bool _pendingPickAdditive;
    private bool _pendingPickToggle;
    private bool _pendingPickIsRegion;
    private PickRequestState _pickState = PickRequestState.Idle;
    public PickRequestState PickState
    {
        get => _pickState;
        private set => Set(ref _pickState, value);
    }

    /// <summary>在途请求的配对键（native <c>operation_id</c>）；Idle 时为 0。</summary>
    public ulong PendingPickRequestId { get; private set; }

    /// <summary>最近一次被消费的 pick 结果所属帧（D3-C4 的 frame identity）。</summary>
    public ulong LastPickFrameId { get; private set; }

    /// <summary>最近一次 pick 的结果分类，供 gate / 诊断机械断言。</summary>
    public string PickOutcome { get; private set; } = "(no pick yet)";

    /// <summary>最近一次命中的 native entity id（= <c>GameObject::ID</c>），未命中为 null。</summary>
    public int? LastPickedEntityId { get; private set; }

    /// <summary>
    /// 最近一次命中结果里 native 解析出的**场景索引**（v1.4 <c>entity_index</c>）。
    /// 未命中 / 无法解析时为 -1。它与 <see cref="LastPickedEntityId"/> 是**不同的身份空间**，
    /// 刻意分开暴露，使 gate 能断言"ID 不变而索引变了"。
    /// </summary>
    public int LastPickEntityIndex { get; private set; } = -1;

    /// <summary>成功把 "hit" 落到选中项上的次数（仅当身份 seam 可用时才能增长）。</summary>
    public int PickHitsApplied { get; private set; }

    /// <summary>
    /// D-C4：提交一次 pick 请求。canonical 像素坐标由 <see cref="ViewportPickMapper"/> 产出，
    /// 本方法**不**做坐标变换。
    /// </summary>
    public bool RequestViewportPick(float x, float y,
        bool additive = false, bool toggle = false)
    {
        if (!IsOpen)
        {
            LogToConsole("pick ignored: no project");
            return false;
        }
        // PICK 是 EngineHost 能力。legacy 后端上 `RequestPick` 会抛
        // HostCapabilityNotAvailableException（NotSupportedException），
        // 那不是 TryHost 捕获的宿主失败类型 —— 在入口就显式拒绝，
        // 绝不让它从 pointer handler 逃进 XAML 反射派发。
        if (_host.Backend != HostBackend.EngineHost)
        {
            LogToConsole("pick ignored: PICK is an EngineHost capability (legacy backend has no pick pass)");
            return false;
        }
        if (PickState == PickRequestState.Pending)
        {
            // 单笔在途：不排队、不替换（与 assign 的单笔回执同一纪律）。
            LogToConsole($"pick ignored: request #{PendingPickRequestId} is still awaiting its frame result");
            return false;
        }

        PickRequestResult request;
        using (FrameTelemetry.Measure("pick.point"))
        {
            if (!TryHost("request pick", () => _host.RequestPick(x, y), out request))
            {
                PickOutcome = "request failed";
                return false;
            }
        }

        if (request.Busy)
        {
            PickState = PickRequestState.Busy;
            PickOutcome = "busy";
            LogToConsole("PICK BUSY: an outstanding request was not replaced");
            return false;
        }
        if (!request.Accepted)
        {
            PickOutcome = "rejected";
            LogToConsole($"PICK REJECTED (status={request.Status})");
            return false;
        }

        _pendingPickAdditive = additive;
        _pendingPickToggle = toggle;
        _pendingPickIsRegion = false;
        PickState = PickRequestState.Pending;
        PendingPickRequestId = request.RequestId;
        PickOutcome = "accepted";
        // 只报告“已受理”。选中变化必须等帧内结果（D-C4）。
        LogToConsole($"PICK SUBMITTED: ({x:0.##},{y:0.##}) -> request #{request.RequestId} "
                     + "(accepted; selection is unchanged until the frame result arrives)");
        return true;
    }

    public bool RequestViewportRegionPick(float x0, float y0, float x1, float y1,
        bool additive = false, bool toggle = false)
    {
        if (!IsOpen)
        {
            LogToConsole("region pick ignored: no project");
            return false;
        }
        if (_host.Backend != HostBackend.EngineHost)
        {
            LogToConsole("region pick ignored: REGION PICK is an EngineHost capability");
            return false;
        }
        if (PickState == PickRequestState.Pending)
        {
            LogToConsole($"region pick ignored: request #{PendingPickRequestId} is still awaiting its frame result");
            return false;
        }

        PickRequestResult request;
        using (FrameTelemetry.Measure("pick.region"))
        {
            if (!TryHost("request region pick", () => _host.RequestRegionPick(x0, y0, x1, y1),
                         out request))
            {
                PickOutcome = "region request failed";
                return false;
            }
        }
        if (request.Busy)
        {
            PickState = PickRequestState.Busy;
            PickOutcome = "busy";
            LogToConsole("PICK BUSY: region request was not accepted");
            return false;
        }
        if (!request.Accepted)
        {
            PickOutcome = "region rejected";
            LogToConsole($"REGION PICK REJECTED (status={request.Status})");
            return false;
        }

        _pendingPickAdditive = additive;
        _pendingPickToggle = toggle;
        _pendingPickIsRegion = true;
        PickState = PickRequestState.Pending;
        PendingPickRequestId = request.RequestId;
        PickOutcome = "region accepted";
        LogToConsole($"REGION PICK SUBMITTED: ({x0:0.##},{y0:0.##})-({x1:0.##},{y1:0.##}) "
                     + $"-> request #{request.RequestId}");
        return true;
    }
    /// <summary>
    /// D-C4：在 pump 发布的帧上取回 pick 结果。
    /// <paramref name="presentedFrameId"/> 用于 D3-C4 的 stale-frame 判别（0 = 尚无可比帧）。
    /// 返回 <c>true</c> 表示**确实消费了一个结果**（不论命中与否）。
    /// </summary>
    public bool TryConsumeViewportPick(ulong presentedFrameId)
    {
        if (PickState != PickRequestState.Pending) return false;
        if (_pendingPickIsRegion)
            return TryConsumeViewportRegionPick(presentedFrameId);

        PickFetchResult fetch;
        if (!TryHost("fetch pick result", () => _host.TryFetchPickResult(), out fetch))
        {
            return false;
        }

        if (!fetch.HasResult)
        {
            if (fetch.IsInvalidatedByTeardown)
            {
                // 依冻结契约：teardown 后不产生 packet，且旧结果不得回流。
                ResetPickState("invalidated by teardown");
                LogToConsole("PICK DROPPED: the outstanding request was invalidated by teardown");
                return true;
            }
            // 已受理但尚未产出：继续保持 Pending（不阻塞 UI、不轮询等待）。
            return false;
        }

        var result = fetch.Result!;
        PickState = PickRequestState.Idle;
        PendingPickRequestId = 0;
        LastPickFrameId = result.FrameId;
        LastPickEntityIndex = result.HasResolvedIndex ? (int)result.EntityIndex : -1;

        // D3-C4：stale 结果必须显式区分，不得当当前帧用。
        if (presentedFrameId != 0 && result.FrameId < presentedFrameId)
        {
            PickOutcome = "stale-frame";
            LogToConsole($"PICK STALE: result frame {result.FrameId} < presented frame {presentedFrameId}"
                         + " (rejected, the selection is unchanged)");
            return true;
        }

        if (result.IsHit)
        {
            ApplyPickHit(result);
            return true;
        }

        if (result.IsNoHit)
        {
            PickOutcome = "no-hit";
            LastPickedEntityId = null;
            if (!_pendingPickAdditive && !_pendingPickToggle)
            {
                _hierarchySelection.Clear();
                SelectHierarchyNode(null);
                LogToConsole($"PICK NO HIT (frame {result.FrameId}): clicked empty space, selection cleared");
            }
            else
            {
                LogToConsole($"PICK NO HIT (frame {result.FrameId}): clicked empty space, selection preserved");
            }
            return true;
        }

        // ��ѯ��Ч / δ���� / fault����**����**�ı�ѡ�У�D-C4����
        PickOutcome = DescribePickFailure(result);
        LastPickedEntityId = null;
        LogToConsole($"PICK NOT APPLIED: {PickOutcome} (frame {result.FrameId}; the selection is unchanged)");
        return true;
    }
    private bool TryConsumeViewportRegionPick(ulong presentedFrameId)
    {
        RegionPickFetchResult fetch;
        if (!TryHost("fetch region pick result", () => _host.TryFetchRegionPickResult(), out fetch))
            return false;

        if (!fetch.HasResult)
        {
            if (fetch.IsInvalidatedByTeardown)
            {
                _pendingPickIsRegion = false;
                ResetPickState("region invalidated by teardown");
                LogToConsole("REGION PICK DROPPED: invalidated by teardown");
                return true;
            }
            return false;
        }

        var result = fetch.Result!;
        PickState = PickRequestState.Idle;
        PendingPickRequestId = 0;
        _pendingPickIsRegion = false;
        LastPickFrameId = result.FrameId;
        LastPickEntityIndex = -1;

        if (presentedFrameId != 0 && result.FrameId < presentedFrameId)
        {
            PickOutcome = "region-stale-frame";
            LogToConsole($"REGION PICK STALE: result frame {result.FrameId} < presented frame {presentedFrameId}");
            return true;
        }
        if (result.IsOverflow)
        {
            PickOutcome = "region-overflow";
            LogToConsole("REGION PICK OVERFLOW: result exceeded the entity safety cap; selection unchanged");
            return true;
        }
        if (!result.IsCompleted)
        {
            PickOutcome = result.IsStale ? "region-stale"
                : result.IsFailed ? "region-failed"
                : $"region-status-{result.Status}";
            LogToConsole($"REGION PICK NOT APPLIED: {PickOutcome} (frame {result.FrameId}; selection unchanged)");
            return true;
        }

        int applied = SelectEntitiesInViewportRegion(
            result.EntityIds, _pendingPickAdditive, _pendingPickToggle);
        PickHitsApplied += applied;
        PickOutcome = "region";
        LogToConsole($"REGION PICK HIT: {applied} entit{(applied == 1 ? "y" : "ies")} "
                     + $"(frame {result.FrameId}, request {result.RequestSequence})");
        return true;
    }

    private void ApplyPickHit(PickResult result)
    {
        uint entityId = result.EntityId;

        // D3-C2：有效 id 恒 >= 1。0 是 reserved，命中 0 属协议违例。
        if (entityId < 1)
        {
            PickOutcome = "protocol-violation";
            LastPickedEntityId = null;
            LogToConsole($"PICK PROTOCOL VIOLATION: hit with entity id {entityId} (valid ids are >= 1)");
            return;
        }

        LastPickedEntityId = (int)entityId;

        // D-C5：身份解析只经 seam。v1.4 起索引来自 packet（native 在该帧用
        // Scene::FindByID 解析），**不再**用 entityId - 1 推导。
        if (!PickIdentity.TryResolve(result, out int sceneIndex, out string diagnostic))
        {
            PickOutcome = "hit-unresolved";
            LogToConsole($"PICK HIT UNRESOLVED: {diagnostic} (the selection is unchanged)");
            return;
        }

        var hit = Entities.FirstOrDefault(e => e.Index == sceneIndex);
        if (hit is null)
        {
            // D3-C6 StaleEntity：帧与结果之间实体被删除，或投影尚未追上。
            // 索引是"结果产生时"的快照位置，因此这里必须按当前投影再校验一次。
            PickOutcome = "stale-entity";
            LogToConsole($"PICK STALE ENTITY: id {entityId} -> index {sceneIndex}, "
                         + "which is not in the current projection (the selection is unchanged)");
            return;
        }

        SelectViewportEntity(hit.SceneId, _pendingPickAdditive, _pendingPickToggle);
        PickHitsApplied++;
        PickOutcome = "hit";
        LogToConsole($"PICK HIT: id {entityId} -> index {sceneIndex} '{hit.Name}' "
                     + $"(frame {result.FrameId}, selected)");
    }

    private static string DescribePickFailure(PickResult result)
        => result.IsOutsideViewport ? "outside-viewport"
         : result.IsInvalidCoordinate ? "invalid-coordinate"
         : result.IsNotReady ? "not-ready"
         : result.IsFault ? "fault"
         : $"unknown-status-{result.Status}";

    private void ResetPickState(string reason)
    {
        PickState = PickRequestState.Idle;
        PendingPickRequestId = 0;
        _pendingPickIsRegion = false;
        LastPickedEntityId = null;
        LastPickEntityIndex = -1;
        PickOutcome = $"idle ({reason})";
    }

    // ── A2/F2-05：host 失败 → 可观测 UI 状态 ─────────────────

    /// <summary>
    /// 把 host 侧的显式失败（typed native failure / 三态 gate / 已释放）转成 Console + 状态栏。
    /// 绝不向上抛：View 边界不允许异常逃进 XAML 反射派发。
    /// 返回 <c>false</c> 表示调用失败，调用方据此走自己的失败分支。
    /// </summary>
    private bool TryHost<T>(string operation, Func<T> call, out T value)
    {
        try
        {
            value = call();
            return true;
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException
                                       or ObjectDisposedException)
        {
            ReportHostFailure(operation, ex);
            value = default!;
            return false;
        }
    }

    private bool TryHost(string operation, Action call)
    {
        try
        {
            call();
            return true;
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException
                                       or ObjectDisposedException)
        {
            ReportHostFailure(operation, ex);
            return false;
        }
    }

    /// <summary>A2/F2-05：结构化失败在 UI 上的唯一呈现点（Console + 状态栏 + ScriptError）。</summary>
    public void ReportHostFailure(string operation, Exception error)
    {
        string text = error is HostOperationException typed
            ? $"{operation} failed: {HostOperationException.StatusText(typed.Status)}"
              + $" / {HostOperationException.StageText(typed.Stage)}"
              + (typed.Diagnostic.Length > 0 ? $" — {typed.Diagnostic}" : string.Empty)
            : $"{operation} failed: {error.Message}";
        LogToConsole(text);
        StatusText = $"{operation} failed (see console)";
        ScriptError = text;
    }

    /// <summary>pump/runtime 故障：runtime 已不可用，UI 必须停止假装在运行。</summary>
    private void OnRuntimeFaulted(HostOperationException failure)
    {
        LogToConsole("RUNTIME FAULTED: " + failure.Message);
        ScriptError = failure.Message;      // 诊断必须保留（D1：清投影 ≠ 吞诊断）
        IsRunning = false;
        // A3/D1：Fault → 投影清空，不得把已失效 project 呈现为"当前"。
        ReconcileWithHostState("runtime faulted");
    }

    /// <summary>会触发 host 查询的事件类型；project 未打开时必须跳过。</summary>
    private static bool RequiresOpenProject(int type) => type switch
    {
        EditorBridgeApi.EvProjectLoaded => false,
        EditorBridgeApi.EvPlayStarted => false,
        EditorBridgeApi.EvPlayStopped => false,
        _ => true,
    };

    private void OnNativeEvent(int type, string payload)
    {
        if (!Dispatcher.UIThread.CheckAccess())
        {
            OffUiThreadEventCount++;
            LogToConsole("EVENT OFF UI THREAD (A7-C04 violation): " + type);
            return;
        }
        // A7-C04：teardown / 未打开 project 时到达的刷新类事件不得触碰 runtime。
        // A2/F2-05：runtime 已 fault 时同样不得刷新（host 会显式拒绝，且会把 UI 清空成假状态）。
        // 这里显式记录而不是让三态 gate 的异常冒泡到 UI 线程（不得静默 no-op）。
        if (RequiresOpenProject(type) && (!_host.IsOpen || _host.State != HostRuntimeState.Ready))
        {
            LogToConsole($"EV {type} ignored: no usable project (host state={_host.State}, open={_host.IsOpen})");
            // A3/D1：忽略事件的同时保证投影已经是空的（幂等）——
            // 否则会出现"事件被挡住但旧 project 仍显示"的 stale state。
            // 终态 Dispose 之后除外：A2/F2-08 要求保留最后状态快照。
            if (!_host.IsDisposed)
                ClearProjectProjection($"event {type} ignored (host state={_host.State})");
            return;
        }
        ConsumedEventCount++;
        switch (type)
        {
            case EditorBridgeApi.EvProjectLoaded:
                LogToConsole("EV ProjectLoaded: " + payload);
                break;
            case EditorBridgeApi.EvEntityCreated:
                LogToConsole("EV EntityCreated: " + payload);
                ReloadCollectionsFromSession();          // 单一事实源刷新
                RefreshDirtyState();                     // 创建即脏：DIRTY 徽标必须随之点亮
                break;
            case EditorBridgeApi.EvEntityMoved:
                LogToConsole("EV EntityMoved: " + payload);
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvProjectSaved:
                LogToConsole("EV ProjectSaved: " + payload);
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvEntityDeleted:
                LogToConsole("EV EntityDeleted: " + payload);
                ReloadCollectionsFromSession();
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvEntityRenamed:
                LogToConsole("EV EntityRenamed: " + payload);
                ReloadCollectionsFromSession();
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvEntityAssigned:
                LogToConsole("EV EntityAssigned: " + payload);
                RefreshInspectorFromSession();
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvEntityScriptAssigned:
                LogToConsole("EV EntityScriptAssigned: " + payload);
                RefreshInspectorFromSession();
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvAssetImported:
                LogToConsole("EV AssetImported: " + payload);
                ReloadCollectionsFromSession();
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvAssetRenamed:
                LogToConsole("EV AssetRenamed: " + payload);
                ReloadCollectionsFromSession();
                RefreshDirtyState();
                break;
            case EditorBridgeApi.EvPlayStarted:
                LogToConsole("EV PlayStarted: " + payload);
                IsRunning = true;
                break;
            case EditorBridgeApi.EvPlayStopped:
                LogToConsole("EV PlayStopped");
                IsRunning = false;
                break;
            case EditorBridgeApi.EvComponentChanged:
                LogToConsole("EV ComponentChanged: " + payload);
                RefreshInspectorFromSession();
                RefreshDirtyState();
                break;
        }
    }

    private void ReloadCollectionsFromSession()
    {
        // P2-C 纪律：重载后保持选择（重命名/编辑后 selection 不丢）。
        // 删除路径由调用方显式清空选择。
        int? keepIdx = _selectedEntity?.Index;
        ulong keepSceneId = _selectedEntity?.SceneId ?? 0;

        // A2/F2-05：refresh 期间 host 可能已 fault/关闭；查询失败必须转成 Console 记录，
        // 而不是让异常从 View handler 逃出（旧行为是 XAML 反射派发包成 TargetInvocationException）。
        if (!TryHost("refresh collections", () => _host.GetCounts(), out var counts))
        {
            RebuildFilteredEntities();
            RebuildFilteredAssets();
            return;
        }
        var (entCount, assetCount) = counts;
        Entities.Clear();
        for (int i = 0; i < entCount; i++)
            Entities.Add(new EntityVm(i, _host.GetEntityName(i) ?? $"?{i}",
                                      _host.GetEntitySceneId(i), 0));

        Assets.Clear();
        for (int i = 0; i < assetCount; i++)
        {
            var typeName = _host.GetAssetType(i) switch
            {
                0 => "Texture",
                1 => "Script",
                2 => "Mesh",
                3 => "Material",
                4 => "Prefab",
                _ => "Unknown",
            };
            var statusName = _host.GetAssetStatus(i) switch
            {
                0 => "Available",
                1 => "Missing",
                2 => "PathRejected",
                _ => "Unknown",
            };
            Assets.Add(new AssetVm(i, _host.GetAssetPath(i) ?? "",
                typeName, _host.GetAssetGuid(i), statusName));
        }

        // A3/D2：选择意图优先于"保持旧选择"。
        //
        // Commit C1：解析必须在**最终**过滤列表重建**之后**完成。控件（Hierarchy）
        // 绑定的是 FilteredEntities 里的实例，而刷新会重建这些实例；先解析再重建列表
        // 会让控件收到一个已经不在集合里的旧实例，OneWay 绑定随即回退到"无选中"。
        // 因此这里先重建列表（意图待解析时不保留旧选择），再在最终列表上解析。
        RebuildFilteredEntities(preserveSelection: _pendingSelectionIndex is null);
        RebuildHierarchy();
        RebuildFilteredAssets();     // P3-C鬨ʲˢµĹˢС
        ulong primaryBeforeReconcile = _hierarchySelection.PrimaryEntityId;
        _hierarchySelection.ReconcileVisible(
            Entities.Where(e => e.SceneId != 0).Select(e => e.SceneId).ToHashSet());
        if (primaryBeforeReconcile != _hierarchySelection.PrimaryEntityId)
            SelectHierarchyNode(FindNode(_hierarchySelection.PrimaryEntityId));
        Raise(nameof(HasEntities));
        Raise(nameof(HasAssets));


        if (_pendingSelectionIndex is not null)
        {
            // strict=true：集合此刻已是最新，目标不在其中即视为不可满足并丢弃
            // （不落到无关实体上）。
            ResolvePendingSelectionIntent(strict: true);
        }
        else if (keepIdx is int idx && _selectedEntity is null)
        {
            // 旧选择被过滤隐藏：模型层保留它（P3-A 契约），不伪造到其它实体上。
            LogToConsole($"selection #{idx} is filtered out; the model keeps it");
        }

        if (keepSceneId != 0 && (_selectedEntity is null || _selectedEntity.SceneId != keepSceneId))
        {
            var kept = FindNode(keepSceneId);
            if (kept is not null) SelectHierarchyNode(kept);
        }
        if (_selectedEntity is null && HierarchyRoots.Count > 0)
            SelectHierarchyNode(HierarchyRoots[0]);

        StatusText = $"[Avalonia] project loaded: {entCount} objects, {assetCount} assets";
        LogToConsole(StatusText);
        DerivedStateChanged?.Invoke();
    }

    /// P3-A：按 SearchText 重建过滤视图。
    /// 选择状态契约：过滤把选中项藏掉时模型层保留选择，
    /// 清空过滤后自动恢复；选中项仍在结果集则保持。
    ///
    /// <paramref name="preserveSelection"/>：列表重建后是否把"模型当前选择"重新
    /// 指向新实例。刷新集合时必须为 true（实例已换）；等待选择意图解析时必须为
    /// false（让意图决定最终选择，不要先落到旧选择上）。
    private void RebuildFilteredEntities(bool preserveSelection = true)
    {
        int? keepIdx = _selectedEntity?.Index;
        FilteredEntities.Clear();
        foreach (var e in Entities)
            if (MatchesFilter(e)) FilteredEntities.Add(e);

        if (preserveSelection && keepIdx is int idx)
        {
            var hit = FilteredEntities.FirstOrDefault(e => e.Index == idx);
            if (hit is not null)
            {
                // C1：实例已被重建，即使值相等也必须通知 —— 否则控件仍指着旧实例，
                // 而旧实例已不在 ItemsSource 里。
                SetSelectedEntityCore(hit, refreshInspector: false, forceNotify: true);
                RefreshInspectorFromSession();
            }
        }
        Raise(nameof(HasFilter));
        Raise(nameof(FilteredCount));
    }
    private void RefreshInspectorFromSession()
    {
        if (_selectedEntity is null)
        {
            SelectedName = "(none)";
            SelectedSprite = "(none)";
            SelectedScript = "(none)";
            RefreshCamera(null);
            RefreshRigidBody(null);
            RefreshMesh(null);
        }
        else if (!TryHost("refresh inspector",
                     () => _selectedEntity.SceneId != 0
                         ? _host.GetEntityTransformById(_selectedEntity.SceneId)
                         : _host.GetEntityTransform(_selectedEntity.Index), out var p))
        {
            RefreshCamera(null);
            RefreshRigidBody(null);
            RefreshMesh(null);
        }
        else
        {
            SelectedName = _selectedEntity.Name;
            PosX = Format(p[0]); PosY = Format(p[1]); PosZ = Format(p[2]);
            RotX = Format(p[3]); RotY = Format(p[4]); RotZ = Format(p[5]);
            ScaleX = Format(p[6]); ScaleY = Format(p[7]); ScaleZ = Format(p[8]);
            if (_selectedEntity.Index >= 0)
            {
                SelectedSprite = _host.GetEntitySprite(_selectedEntity.Index);
                if (SelectedSprite.Length == 0) SelectedSprite = "(none)";
                SelectedScript = _host.GetEntityScript(_selectedEntity.Index);
                if (SelectedScript.Length == 0) SelectedScript = "(none)";
            }
            else
            {
                SelectedSprite = "(none)";
                SelectedScript = "(none)";
            }
            RefreshCamera(_selectedEntity.SceneId);
            RefreshRigidBody(_selectedEntity.SceneId);
            RefreshMesh(_selectedEntity.SceneId);
        }
        RefreshPrefabInstanceInfo(_selectedEntity?.SceneId ?? 0);
    }

    private bool HasComponentById(ulong entityId, string typeName)
    {
        int count = _host.GetComponentCountById(entityId);
        for (int i = 0; i < count; i++)
            if (_host.GetComponentTypeAtById(entityId, i) == typeName) return true;
        return false;
    }

    private void RefreshCamera(ulong? entityId)
    {
        if (entityId is not ulong id
            || !TryHost("refresh camera", () => HasComponentById(id, "Camera"), out bool has)
            || !has)
        {
            HasCamera = false;
            return;
        }
        HasCamera = true;
        CameraEnabled = (_host.GetComponentPropertyById(id, "Camera", "enabled") ?? string.Empty) switch
        {
            "false" => "false", _ => "true"
        };
        var zoom = _host.GetComponentPropertyById(id, "Camera", "zoom") ?? string.Empty;
        CameraZoom = zoom.Length == 0 ? "1" : zoom;
        var vp = _host.GetComponentPropertyById(id, "Camera", "viewport") ?? string.Empty;
        CameraViewport = vp.Length == 0 ? "0 0 1280 720" : vp;
        var b = _host.GetComponentPropertyById(id, "Camera", "bounds") ?? string.Empty;
        CameraBounds = b.Length == 0 ? "" : b;
    }

    /// T-1-E：从会话读取 RigidBody 反射属性（存在则回填 Inspector 字段）
    private void RefreshRigidBody(ulong? entityId)
    {
        if (entityId is not ulong id
            || !TryHost("refresh rigidbody", () => HasComponentById(id, "RigidBody"), out bool has)
            || !has)
        {
            HasRigidBody = false;
            return;
        }
        HasRigidBody = true;
        var motion = _host.GetComponentPropertyById(id, "RigidBody", "motionType") ?? string.Empty;
        RigidBodyMotionType = motion.Length == 0 ? "Dynamic" : motion;
        var linear = _host.GetComponentPropertyById(id, "RigidBody", "linearDamping") ?? string.Empty;
        RigidBodyLinearDamping = linear.Length == 0 ? "0" : linear;
        var angular = _host.GetComponentPropertyById(id, "RigidBody", "angularDamping") ?? string.Empty;
        RigidBodyAngularDamping = angular.Length == 0 ? "0" : angular;
    }

    private void RefreshDirtyState()
    {
        IsDirty = _host.IsDirty();
        RefreshUndoRedoState();
        Raise(nameof(StatusText));
    }

    // T-6-B B4：引擎日志 poll 回调 → ConsoleLines
    private void OnEngineLogsPolled(
        IReadOnlyList<EditorBridgeApi.EngineLogRecordV1> records,
        EditorBridgeApi.EngineLogPollStatsV1 stats)
    {
        // 更新 dropped 计数
        long prev = EngineLogDroppedCount;
        if (stats.DroppedTotal > (ulong)prev)
        {
            EngineLogDroppedCount = (long)stats.DroppedTotal;
            Raise(nameof(EngineLogDroppedCount));
        }

        foreach (var rec in records)
        {
            string level = rec.Level switch
            {
                0 => "TRACE",
                1 => "DEBUG",
                2 => "INFO",
                3 => "WARN",
                4 => "ERROR",
                _ => "CRITICAL",
            };
            // 字段按 length 截取（null 终止保护）
            string category = ReadFixedString(rec.Category, rec.CategoryLength);
            string source = ReadFixedString(rec.Source, rec.SourceLength);
            string message = ReadFixedString(rec.Message, rec.MessageLength);

            // source:line
            string srcTag = string.IsNullOrEmpty(source) ? "" : $" ({source})";

            var sb = new StringBuilder();
            sb.Append('[');
            sb.Append(FormatTimestamp(rec.TimestampUtcUs));
            sb.Append("] [");
            sb.Append(level);
            sb.Append("] [");
            sb.Append(category);
            sb.Append("] ");
            sb.Append(message);
            sb.Append(srcTag);

            // flags → [truncated]
            var flags = new List<string>();
            if ((rec.Flags & EditorBridgeApi.EngineLogFlagCategoryTruncated) != 0)
                flags.Add("category");
            if ((rec.Flags & EditorBridgeApi.EngineLogFlagSourceTruncated) != 0)
                flags.Add("source");
            if ((rec.Flags & EditorBridgeApi.EngineLogFlagMessageTruncated) != 0)
                flags.Add("message");
            if (flags.Count > 0)
            {
                sb.Append(" [truncated: ");
                sb.Append(string.Join(",", flags));
                sb.Append(']');
            }

            AppendConsoleLine(sb.ToString());
        }
    }

    private static string ReadFixedString(byte[] field, ushort length)
    {
        if (field is null || length == 0) return string.Empty;
        int n = Math.Min(length, field.Length);
        // 以 null 终止保护
        int end = Array.IndexOf(field, (byte)0, 0, n);
        if (end >= 0) n = end;
        return System.Text.Encoding.UTF8.GetString(field, 0, n);
    }

    private static string FormatTimestamp(long utcUs)
    {
        try
        {
            var dt = DateTimeOffset.FromUnixTimeMilliseconds(utcUs / 1000).UtcDateTime;
            return dt.ToString("HH:mm:ss.fff");
        }
        catch
        {
            return utcUs.ToString();
        }
    }

    internal void LogToConsole(string text)
    {
        string line = $"[{DateTime.Now:HH:mm:ss.fff}] {text}";
        AppendConsoleLine(line);
    }

    // T-6-B B4：直接追加已格式化的行（引擎日志已含时间戳，避免双重时间戳）
    internal void AppendConsoleLine(string line)
    {
        ConsoleLines.Add(line);

        if (ConsoleLines.Count > ConsoleCapacity)
        {
            int overflow = ConsoleLines.Count - ConsoleCapacity;
            for (int i = 0; i < overflow; i++)
            {
                string removed = ConsoleLines[0];
                ConsoleLines.RemoveAt(0);
                ConsoleView.Remove(removed);
                ConsoleTrimmedCount++;
            }
        }

        if (ConsoleMatches(line)) ConsoleView.Add(line);
        Raise(nameof(HasConsoleLines));
    }

    /// <summary>T-6-A/D-2：清空展示缓存；不触碰 host、工程数据或过滤条件。</summary>
    public void ClearConsole()
    {
        ConsoleLines.Clear();
        ConsoleView.Clear();
        ConsoleTrimmedCount = 0;
        Raise(nameof(HasConsoleLines));
    }

    private void RebuildConsoleView()
    {
        ConsoleView.Clear();
        foreach (string line in ConsoleLines)
            if (ConsoleMatches(line)) ConsoleView.Add(line);
    }

    private bool ConsoleMatches(string line)
        => _consoleFilter.Length == 0
           || ConsoleMessage(line).Contains(_consoleFilter, StringComparison.OrdinalIgnoreCase);

    private static string ConsoleMessage(string line)
    {
        int idx = line.IndexOf("] ", StringComparison.Ordinal);
        return idx >= 0 && idx + 2 < line.Length ? line[(idx + 2)..] : line;
    }

    /// GG1 用：按名选择实体（模拟 Hierarchy 点击的数据路径）
    public bool SelectByName(string name)
    {
        var hit = Entities.FirstOrDefault(e => e.Name == name);
        if (hit is null) return false;
        SelectedEntity = hit;
        return true;
    }

    // ── helpers ────────────────────────────────────────────
    private static string Format(float v) => v.ToString("0.0###");
    private static bool TryParse(string s, out float v) => float.TryParse(s, out v);

    public event PropertyChangedEventHandler? PropertyChanged;
    private bool Set<T>(ref T field, T value,
        [CallerMemberName] string? name = null)
    {
        if (Equals(field, value)) return false;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));
        return true;
    }
    private void Raise([CallerMemberName] string? name = null)
        => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(name));

    public void Dispose()
    {
        _host.NativeEvent -= OnNativeEvent;
        _host.RuntimeFaulted -= OnRuntimeFaulted;
        if (!_host.IsDisposed)
            ResetSession();
    }
}

public sealed record EntityVm(int Index, string Name, ulong SceneId = 0, ulong ParentId = 0);

public sealed class HierarchyNodeVm
{
    public HierarchyNodeVm(ulong sceneId, string name, ulong parentId, int depth = 0,
                           bool hasChildren = false, bool isExpanded = true,
                           Geometry? icon = null, string badge = "")
    {
        SceneId = sceneId;
        Name = name;
        ParentId = parentId;
        Depth = depth;
        HasChildren = hasChildren;
        IsExpanded = isExpanded;
        IconGeometry = icon ?? HierarchyIcons.ForKind("Entity");
        Badge = badge;
    }

    public ulong SceneId { get; }
    public ulong ParentId { get; }
    public int Depth { get; }
    public bool HasChildren { get; }
    public bool IsExpanded { get; }
    public string ExpandGlyph => !HasChildren ? " " : (IsExpanded ? "-" : "+");
    public Geometry IconGeometry { get; }
    public Geometry? ExpandIconGeometry { get; }
    public string Badge { get; }
    public bool HasBadge => Badge.Length > 0;
    public Avalonia.Thickness Indent => new(Depth * 14, 0, 0, 0);
    public string Name { get; set; }
    public ObservableCollection<HierarchyNodeVm> Children { get; } = new();
}

public sealed record AssetVm(int Index, string Path, string TypeName, string Guid, string StatusName)
{
    public string Name => System.IO.Path.GetFileName(Path);
}

public sealed record PrefabConflictVm(string Id, string Type, ulong LocalId,
                                       string Component, string Field, string Detail)
{
    public string Display => Type + " " + Id + " " + Component + "." + Field +
                             (Detail.Length == 0 ? "" : " - " + Detail);
}public sealed record PrefabOverrideVm(ulong LocalId, string Component, string Field)
{
    public string Display => Component + "." + Field + " (local " + LocalId + ")";
}

public sealed record DependencyVm(string Direction, string Type, string Path,
                                  string Guid, bool Resolved, string Slot)
{
    public string Display =>
        $"{Direction} {Type} {Path} {(Resolved ? "" : "[UNRESOLVED]")} {Slot}".Trim();
}
