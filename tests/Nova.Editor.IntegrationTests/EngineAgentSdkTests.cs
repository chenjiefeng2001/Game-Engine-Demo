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
        Assert.AreEqual((1 << 16) | 8, EngineAgentClient.AbiVersion);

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
