using System.Text;
using System.Text.Json;
using Nova.Editor.Services.Collaboration;
using Nova.EngineAgent.Sdk;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class AgentTraceTimelineTests
{
    private static string Line(
        ulong sequence,
        string action = "step_frames",
        int kind = 1,
        int status = 0,
        ulong frame = 2,
        ulong seed = 42,
        double fixedDt = 0.01,
        ulong stateHash = 123456789,
        string actor = "agent:eval",
        string detail = "")
    {
        return JsonSerializer.Serialize(new Dictionary<string, object?>
        {
            ["seq"] = sequence,
            ["kind"] = kind,
            ["status"] = status,
            ["frame_index"] = frame,
            ["seed"] = seed,
            ["fixed_dt"] = fixedDt,
            ["state_hash"] = stateHash,
            ["action"] = action,
            ["actor_tag"] = actor,
            ["detail"] = detail,
        });
    }

    [TestMethod]
    public void Parse_projects_all_trace_fields_and_rejects_malformed_jsonl()
    {
        var jsonl = Line(1, "configure_stepper", frame: 0, stateHash: 11) +
                    "\r\n" +
                    Line(2, "step_frames", frame: 2, stateHash: 99,
                        detail: "city=2") + "\n";
        var snapshot = AgentTraceService.Parse(jsonl, "memory");
        Assert.IsNull(snapshot.Error);
        Assert.AreEqual("memory", snapshot.SourcePath);
        Assert.AreEqual(2, snapshot.Records.Count);
        Assert.AreEqual(AgentTraceReplayStatus.NotRun, snapshot.Replay.Status);
        var first = snapshot.Records[0];
        Assert.AreEqual(1UL, first.Sequence);
        Assert.AreEqual(1, first.Kind);
        Assert.AreEqual(0, first.Status);
        Assert.AreEqual(0UL, first.FrameIndex);
        Assert.AreEqual(42UL, first.Seed);
        Assert.AreEqual(0.01f, first.FixedDt, 1e-6f);
        Assert.AreEqual(11UL, first.StateHash);
        Assert.AreEqual("configure_stepper", first.Action);
        Assert.AreEqual("agent:eval", first.ActorTag);
        var second = snapshot.Records[1];
        Assert.AreEqual(2UL, second.Sequence);
        Assert.AreEqual(99UL, second.StateHash);
        Assert.AreEqual("city=2", second.Detail);
        Assert.AreEqual(0.02, second.ElapsedSeconds, 1e-6);

        var empty = AgentTraceService.Parse(string.Empty);
        Assert.IsNull(empty.Error);
        Assert.IsFalse(empty.HasRecords);

        var invalidCases = new[]
        {
            "not json",
            "[]",
            Line(0),
            Line(2) + "\n" + Line(2),
            Line(1, kind: 0),
            Line(1, kind: 6),
            Line(1, fixedDt: -0.01),
            Line(1, fixedDt: 1e40),
            Line(1, actor: new string('a', 65)),
            Line(1, detail: new string('d', 256)),
            Line(1) + "\n\n",
            "{\"seq\":1}",
            "{\"seq\":1,\"kind\":1,\"status\":0,\"frame_index\":0," +
            "\"seed\":42,\"fixed_dt\":0.01,\"state_hash\":1," +
            "\"action\":123,\"actor_tag\":\"a\",\"detail\":\"\"}",
        };
        foreach (var invalid in invalidCases)
        {
            var failed = AgentTraceService.Parse(invalid);
            Assert.IsNotNull(failed.Error, invalid);
            Assert.IsFalse(failed.HasRecords, invalid);
        }
    }

    [TestMethod]
    public void Replay_verification_uses_native_stepper_and_rejects_tampering()
    {
        using var client = EngineAgentClient.Create(new EngineAgentOptions
        {
            PermissionMask = EngineAgentPermissions.All,
            ActorTag = "agent:timeline-test",
        });
        client.ConfigureStepper(42UL, 0.01f);
        client.StepFrames(2);
        var trace = client.ExportTraceJsonl();
        Assert.IsFalse(string.IsNullOrWhiteSpace(trace));

        var snapshot = AgentTraceService.ParseAndVerify(trace, "native");
        Assert.IsNull(snapshot.Error);
        Assert.IsTrue(snapshot.Records.Count >= 2);
        Assert.IsTrue(snapshot.Replay.IsVerified);
        Assert.AreEqual(client.StepperInfo.StateHash, snapshot.Replay.FinalHash);
        Assert.IsTrue(snapshot.Records.Any(record =>
            record.Action == "configure_stepper"));
        Assert.IsTrue(snapshot.Records.Any(record =>
            record.Action == "step_frames"));

        var direct = AgentTraceService.VerifyReplay(trace);
        Assert.IsTrue(direct.IsVerified);
        Assert.AreEqual(client.StepperInfo.StateHash, direct.FinalHash);

        const string tampered =
            "{\"seq\":1,\"kind\":1,\"status\":0,\"frame_index\":0," +
            "\"seed\":42,\"fixed_dt\":0.01,\"state_hash\":1," +
            "\"action\":\"configure_stepper\",\"actor_tag\":\"a\"," +
            "\"detail\":\"\"}";
        var rejected = AgentTraceService.VerifyReplay(tampered);
        Assert.AreEqual(AgentTraceReplayStatus.Rejected, rejected.Status);
        Assert.IsFalse(string.IsNullOrWhiteSpace(rejected.Diagnostic));
        Assert.IsFalse(AgentTraceService.VerifyReplay("not jsonl").IsVerified);
    }

    [TestMethod]
    public void Load_file_reports_missing_path_and_roundtrips_real_trace()
    {
        var missing = AgentTraceService.LoadFile(Path.Combine(
            Path.GetTempPath(), "nova-missing-trace-" + Guid.NewGuid().ToString("N"),
            "trace.jsonl"));
        Assert.IsNotNull(missing.Error);
        Assert.IsFalse(missing.HasRecords);

        var root = Path.Combine(Path.GetTempPath(),
            "nova-agent-trace-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var path = Path.Combine(root, "trace.jsonl");
            using var client = EngineAgentClient.Create(new EngineAgentOptions
            {
                PermissionMask = EngineAgentPermissions.All,
                ActorTag = "agent:file-test",
            });
            client.ConfigureStepper(7UL, 0.02f);
            client.StepFrames(1);
            File.WriteAllText(path, client.ExportTraceJsonl(),
                new UTF8Encoding(false));

            var snapshot = AgentTraceService.LoadFile(path,
                verifyReplay: true);
            Assert.IsNull(snapshot.Error);
            Assert.AreEqual(Path.GetFullPath(path), snapshot.SourcePath);
            Assert.IsTrue(snapshot.HasRecords);
            Assert.IsTrue(snapshot.Replay.IsVerified);
            Assert.AreEqual(client.StepperInfo.StateHash,
                snapshot.Replay.FinalHash);
        }
        finally
        {
            try { Directory.Delete(root, recursive: true); } catch { }
        }
    }
}
