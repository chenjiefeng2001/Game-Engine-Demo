// ScriptDapHost: lightweight stdio DAP adapter for the Lua scripting runtime.
// Developer/editor tool only; gameplay runtime must not launch this adapter.
//
// Usage: ScriptDapHost --script <path> [--memory-mb 16] [--budget 1000000]
// Wire: stdin/stdout Content-Length framed DAP JSON.

#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/LuaCoroutineScheduler.h"
#include "Engine/Scripting/LuaDebugSession.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Scripting/ScriptAPI.h"
#include "Engine/Core/Scene/Scene.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

struct InputState {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::string> chunks;
    bool closed = false;
};

bool ParseU64(const char* text, uint64_t* out) {
    if (!text || !*text || !out) return false;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text, &end, 10);
    if (!end || *end != '\0') return false;
    *out = static_cast<uint64_t>(value);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string scriptPath;
    uint64_t memoryMb = 16;
    uint64_t instructionBudget = 1000000;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--script" && i + 1 < argc) {
            scriptPath = argv[++i];
        } else if (arg == "--memory-mb" && i + 1 < argc) {
            if (!ParseU64(argv[++i], &memoryMb)) memoryMb = 16;
        } else if (arg == "--budget" && i + 1 < argc) {
            if (!ParseU64(argv[++i], &instructionBudget))
                instructionBudget = 1000000;
        } else if (arg == "--help") {
            std::fprintf(stderr,
                         "usage: ScriptDapHost --script <path> "
                         "[--memory-mb 16] [--budget 1000000]\n");
            return 0;
        }
    }
    if (scriptPath.empty()) {
        std::fprintf(stderr, "ScriptDapHost: --script <path> is required\n");
        return 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    Engine::Scene scene;
    Engine::Scripting::GameplayAPI::SetScene(&scene);
    Engine::Scripting::LuaEngine engine;
    engine.EnableSandbox(true);
    engine.SetMemoryLimitBytes(static_cast<size_t>(memoryMb * 1024ull * 1024ull));
    if (!engine.Init()) {
        std::fprintf(stderr, "ScriptDapHost: failed to initialize Lua\n");
        return 1;
    }
    engine.SetInstructionBudget(instructionBudget);
    Engine::Scripting::ScriptAPI::RegisterAll(engine);
    Engine::Scripting::GameplayAPI::RegisterDomains(engine);
    Engine::Scripting::LuaCoroutineScheduler scheduler(engine);
    scheduler.Install();

    Engine::Scripting::LuaDebugSession session(engine, "nova-lua-dap");
    InputState input;
    std::atomic<bool> started{false};
    std::thread worker;
    std::mutex workerMutex;
    bool workerFinished = false;
    bool runResult = false;
    std::string runError;

    session.SetConfigurationDoneCallback([&]() {
        bool expected = false;
        if (!started.compare_exchange_strong(expected, true)) return;
        std::string path = session.GetScriptPath();
        if (path.empty()) path = scriptPath;
        worker = std::thread([&, path]() {
            runResult = engine.RunFile(path);
            runError = engine.GetLastError().message;
            if (!runResult) {
                session.PublishOutput(
                    "stderr",
                    runError.empty() ? "script execution failed" : runError);
            }
            session.NotifyExecutionFinished();
            {
                std::lock_guard<std::mutex> lock(workerMutex);
                workerFinished = true;
            }
        });
    });

    std::thread reader([&]() {
        char buffer[4096];
        for (;;) {
            // Use raw file reads: C fread on a Windows pipe waits for the full
            // requested byte count instead of returning available DAP bytes.
#ifdef _WIN32
            const int read = _read(_fileno(stdin), buffer,
                                   static_cast<unsigned int>(sizeof(buffer)));
#else
            const ssize_t read = ::read(STDIN_FILENO, buffer, sizeof(buffer));
#endif
            if (read > 0) {
                {
                    std::lock_guard<std::mutex> lock(input.mutex);
                    input.chunks.emplace_back(buffer, static_cast<size_t>(read));
                }
                input.cv.notify_all();
            } else {
                break;
            }
        }
        {
            std::lock_guard<std::mutex> lock(input.mutex);
            input.closed = true;
        }
        input.cv.notify_all();
    });

    bool stdinClosed = false;
    for (;;) {
        for (;;) {
            std::string chunk;
            {
                std::lock_guard<std::mutex> lock(input.mutex);
                if (input.chunks.empty()) break;
                chunk = std::move(input.chunks.front());
                input.chunks.pop_front();
            }
            session.Feed(chunk);
        }
        const std::string raw = session.DrainRawOutput();
        if (!raw.empty()) {
#ifdef _WIN32
            _write(_fileno(stdout), raw.data(),
                   static_cast<unsigned int>(raw.size()));
#else
            const ssize_t ignored =
                ::write(STDOUT_FILENO, raw.data(), raw.size());
            (void)ignored;
#endif
        }

        bool closed = false;
        bool finished = false;
        {
            std::lock_guard<std::mutex> lock(input.mutex);
            closed = input.closed && input.chunks.empty();
        }
        {
            std::lock_guard<std::mutex> lock(workerMutex);
            finished = workerFinished;
        }
        if (closed) {
            stdinClosed = true;
            break;
        }
        if (finished && session.IsDetached() && raw.empty()) {
            break;
        }
        session.WaitForMessage(std::chrono::milliseconds(5));
    }

    session.Detach();
    if (worker.joinable()) worker.join();
    if (stdinClosed) {
        reader.join();
    } else {
        reader.detach();
    }
    (void)runResult;
    engine.Shutdown();
    return 0;
}
