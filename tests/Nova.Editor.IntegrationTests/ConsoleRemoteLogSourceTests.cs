using System.Collections.ObjectModel;
using System.Net;
using System.Net.Sockets;
using System.Text;
using Nova.Editor.Native;
using Nova.Editor.Services.Diagnostics;
using Nova.Editor.Views.ViewModels;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Localization;

namespace Nova.Editor.IntegrationTests;

[TestClass]
public sealed class ConsoleRemoteLogSourceTests
{
    [TestMethod]
    public void Endpoint_accepts_tcp_bare_and_ipv6_forms()
    {
        Assert.IsTrue(PlayerLogEndpoint.TryParse(
            "tcp://127.0.0.1:45123", out var tcp, out var tcpError), tcpError);
        Assert.AreEqual("127.0.0.1", tcp.Host);
        Assert.AreEqual(45123, tcp.Port);

        Assert.IsTrue(PlayerLogEndpoint.TryParse("localhost:5000", out var bare, out _));
        Assert.AreEqual("localhost", bare.Host);
        Assert.AreEqual(5000, bare.Port);

        Assert.IsTrue(PlayerLogEndpoint.TryParse("localhost", out var defaultPort, out _));
        Assert.AreEqual(PlayerLogEndpoint.DefaultPort, defaultPort.Port);

        Assert.IsTrue(PlayerLogEndpoint.TryParse("[::1]:6000", out var ipv6, out _));
        Assert.AreEqual("::1", ipv6.Host);
        Assert.AreEqual(6000, ipv6.Port);

        Assert.IsFalse(PlayerLogEndpoint.TryParse("http://localhost:5000", out _, out _));
        Assert.IsFalse(PlayerLogEndpoint.TryParse("localhost:0", out _, out _));
        Assert.IsFalse(PlayerLogEndpoint.TryParse("::1:5000", out _, out _));
        Assert.IsFalse(PlayerLogEndpoint.TryParse("", out _, out _));
    }

    [TestMethod]
    public void Player_protocol_round_trips_hello_and_log()
    {
        var hello = PlayerLogProtocol.CreateHelloLine("session-7", "Player One");
        Assert.IsTrue(PlayerLogProtocol.TryParseLine(hello, out var helloMessage, out var helloError),
            helloError);
        Assert.AreEqual(PlayerLogLineKind.Hello, helloMessage.Kind);
        Assert.AreEqual("session-7", helloMessage.SessionId);
        Assert.AreEqual("Player One", helloMessage.SessionName);

        var record = new EngineLogRecordView(
            Sequence: 42,
            TimestampUtcUs: 123456,
            Level: 3,
            Flags: 0x08,
            Category: "Game",
            Source: "Player.cpp:9",
            Message: "boom",
            FrameId: 7,
            ThreadId: 8,
            ContextId: 9,
            Stack: "stack line");

        var log = PlayerLogProtocol.CreateLogLine(record);
        Assert.IsTrue(PlayerLogProtocol.TryParseLine(log, out var logMessage, out var logError),
            logError);
        Assert.AreEqual(PlayerLogLineKind.Log, logMessage.Kind);
        Assert.AreEqual(record.Sequence, logMessage.Record.Sequence);
        Assert.AreEqual(record.Level, logMessage.Record.Level);
        Assert.AreEqual(record.Category, logMessage.Record.Category);
        Assert.AreEqual(record.Message, logMessage.Record.Message);
        Assert.AreEqual(record.FrameId, logMessage.Record.FrameId);
        Assert.AreEqual(record.Stack, logMessage.Record.Stack);
    }

    [TestMethod]
    public async Task Remote_source_tails_player_ndjson_endpoint()
    {
        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        try
        {
            var endpoint = (IPEndPoint)listener.LocalEndpoint;
            using var source = new RemoteEngineLogSource(
                new PlayerLogEndpoint("127.0.0.1", endpoint.Port));

            var connectTask = source.ConnectAsync();
            using var client = await listener.AcceptTcpClientAsync();
            Assert.IsTrue(await connectTask, source.LastError);

            await using var writer = new StreamWriter(
                client.GetStream(), new UTF8Encoding(false))
            {
                AutoFlush = true,
            };
            await writer.WriteLineAsync(
                PlayerLogProtocol.CreateHelloLine("session-1", "Player One"));
            await writer.WriteLineAsync(
                PlayerLogProtocol.CreateLogLine(new EngineLogRecordView(
                    1, 100, 2, 0, "Game", "Player.cpp:1", "first",
                    FrameId: 10, ThreadId: 11, ContextId: 12, Stack: "s1")));
            await writer.WriteLineAsync("not-json");
            await writer.WriteLineAsync(
                PlayerLogProtocol.CreateLogLine(new EngineLogRecordView(
                    2, 200, 4, 0, "Game", "Player.cpp:2", "second",
                    FrameId: 20, ThreadId: 21, ContextId: 22, Stack: "s2")));

            var records = new List<EngineLogRecordView>();
            var cursor = 0UL;
            var deadline = DateTime.UtcNow.AddSeconds(3);
            while (DateTime.UtcNow < deadline && records.Count < 2)
            {
                if (source.TryPoll(cursor, out var batch, out _, out _)
                    && batch.Count > 0)
                {
                    records.AddRange(batch);
                    cursor = batch[^1].Sequence;
                    source.Commit(cursor);
                }
                if (records.Count < 2)
                    await Task.Delay(20);
            }

            Assert.AreEqual(2, records.Count);
            Assert.AreEqual("first", records[0].Message);
            Assert.AreEqual("second", records[1].Message);
            Assert.AreEqual(20UL, records[1].FrameId);
            Assert.AreEqual(EngineLogSourceState.Connected, source.State);
            Assert.AreEqual("Player One", source.DisplayName);
        }
        finally
        {
            listener.Stop();
        }
    }

    [TestMethod]
    public async Task Remote_source_faults_on_oversized_log_line()
    {
        var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        try
        {
            var endpoint = (IPEndPoint)listener.LocalEndpoint;
            using var source = new RemoteEngineLogSource(
                new PlayerLogEndpoint("127.0.0.1", endpoint.Port));
            var connectTask = source.ConnectAsync();
            using var client = await listener.AcceptTcpClientAsync();
            Assert.IsTrue(await connectTask, source.LastError);
            await using var writer = new StreamWriter(
                client.GetStream(), new UTF8Encoding(false))
            {
                AutoFlush = true,
            };
            await writer.WriteAsync(
                new string('x', PlayerLogProtocol.MaxLineChars + 64));

            var deadline = DateTime.UtcNow.AddSeconds(3);
            while (DateTime.UtcNow < deadline &&
                   source.State != EngineLogSourceState.Faulted)
            {
                await Task.Delay(20);
            }
            Assert.AreEqual(EngineLogSourceState.Faulted, source.State);
            StringAssert.Contains(source.LastError ?? string.Empty, "exceeds");
            Assert.IsFalse(source.TryPoll(0, out _, out _, out var error));
            Assert.IsFalse(string.IsNullOrWhiteSpace(error));
        }
        finally
        {
            listener.Stop();
        }
    }

    [TestMethod]
    public void Console_source_selector_tracks_local_and_player_sessions()
    {
        var console = new ConsoleViewModel(new ObservableCollection<LogEntryViewModel>());
        var local = new LogSourceOption(
            new LocalEngineLogSource(() => null),
            "Local engine");
        console.AddLogSource(local);

        Assert.AreSame(local, console.SelectedLogSource);
        Assert.AreEqual("Local engine", console.LogSourceSummary);
        Assert.IsFalse(console.IsRemoteLogSourceSelected);

        using var remote = new RemoteEngineLogSource(
            new PlayerLogEndpoint("127.0.0.1", 45123));
        var player = new LogSourceOption(remote, "Player One");
        console.AddLogSource(player);
        console.SelectedLogSource = player;

        Assert.IsTrue(console.IsRemoteLogSourceSelected);
        Assert.AreEqual("Player One", console.LogSourceSummary);
        Assert.AreEqual(NovaStrings.Get("console.source.disconnected"), player.StateText);

        console.RemoveLogSource(player);
        Assert.AreSame(local, console.SelectedLogSource);
        Assert.IsFalse(console.IsRemoteLogSourceSelected);
    }

    [TestMethod]
    public void Shell_starts_with_one_local_console_source()
    {
        var workspace = Nova.Editor.Services.EditorWorkspace.CreateSample(
            Path.Combine(Path.GetTempPath(), $"nova-console-source-{Guid.NewGuid():N}.json"));
        using var shell = new EditorShellViewModel(workspace);

        Assert.AreEqual(1, shell.Console.LogSources.Count);
        Assert.IsFalse(shell.Console.SelectedLogSource!.IsRemote);
        Assert.AreEqual(NovaStrings.Get("console.source.local"),
            shell.Console.SelectedLogSource.DisplayName);
        Assert.IsFalse(shell.Console.IsRemoteLogSourceSelected);
    }

    [TestMethod]
    public void Console_column_widths_and_remote_endpoint_round_trip()
    {
        var state = new ConsoleState
        {
            TimeColumnWidth = 120,
            CategoryColumnWidth = 140,
            RemoteLogEndpoint = "tcp://127.0.0.1:5000",
        };
        var layout = WorkspaceLayout.Default with { Console = state };
        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.AreEqual(120, parsed.Layout.Console!.TimeColumnWidth, 0.001);
        Assert.AreEqual(140, parsed.Layout.Console.CategoryColumnWidth, 0.001);
        Assert.AreEqual("tcp://127.0.0.1:5000", parsed.Layout.Console.RemoteLogEndpoint);

        var console = new ConsoleViewModel(new ObservableCollection<LogEntryViewModel>());
        console.ApplyState(state);
        Assert.AreEqual(120, console.TimeColumnWidth, 0.001);
        Assert.AreEqual(140, console.CategoryColumnWidth, 0.001);

        console.TimeColumnWidth = 9999;
        console.CategoryColumnWidth = -5;
        Assert.AreEqual(ConsoleColumnMetrics.MaxTimeWidth, console.TimeColumnWidth, 0.001);
        Assert.AreEqual(ConsoleColumnMetrics.MinCategoryWidth, console.CategoryColumnWidth, 0.001);
    }
}
