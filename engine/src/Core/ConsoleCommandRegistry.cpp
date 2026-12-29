#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/ConsolePanel.h"
#include "Engine/ConsoleVariable.h"
#include "Engine/MemoryTracker.h"
#include "Engine/Profiler.h"
#include "Engine/Platform/PlatformUtils.h"
#include "Engine/UIManager.h"
#include "Engine/Core/EditorTheme.h"
#include "Engine/Core/EngineVersion.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/PostProcessingDebug.h"
#include "Engine/Debug/ScreenshotCapture.h"
#include "Engine/Application.h"
#include "Engine/Rendering/GPUParticleSystem.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Audio/AudioSystem.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <ctime>
#include <map>
#include <imgui.h>

namespace Engine {

// ============================================================
// 单例
// ============================================================

ConsoleCommandRegistry& ConsoleCommandRegistry::Instance() {
    static ConsoleCommandRegistry instance;
    return instance;
}

// ============================================================
// 构造 — 内置命令在首次访问时延迟注册
// ============================================================

ConsoleCommandRegistry::ConsoleCommandRegistry() {
}

// ============================================================
// 辅助函数
// ============================================================

namespace {

    const char* DescribeSpeed(float scale) {
        if (scale <= 0.0f)  return "|| PAUSED";
        if (scale < 0.4f)    return "<< Very slow";
        if (scale < 0.8f)    return "< Slow-mo";
        if (scale < 1.2f)    return "> Normal";
        if (scale < 2.5f)    return ">> Fast forward";
        if (scale < 5.0f)    return ">>> Super fast";
        return ">>> LUDICROUS SPEED!";
    }

    /// 将字符串转为小写
    std::string ToLower(const std::string& s) {
        std::string result = s;
        for (auto& c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return result;
    }

    /// 安全的 stof，返回 true 成功
    bool SafeStof(const std::string& s, float& out) {
        try {
            out = std::stof(s);
            return true;
        } catch (...) { return false; }
    }

    /// 安全的 stoi，返回 true 成功
    bool SafeStoi(const std::string& s, int32& out) {
        try {
            out = std::stoi(s);
            return true;
        } catch (...) { return false; }
    }

    std::string TrimCopy(const std::string& s) {
        const size_t first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return "";
        const size_t last = s.find_last_not_of(" \t\r\n");
        return s.substr(first, last - first + 1);
    }

    // exec 命令后端：逐行执行脚本文件（空行与 # 注释跳过），深度守卫
    // 防自递归。返回是否成功打开并执行（计数写入 out）。
    bool ExecuteScriptFile(const std::string& path, std::string& out) {
        std::ifstream file(path);
        if (!file.is_open()) {
            out = "^1Cannot open script:^7 " + path;
            return false;
        }
        thread_local int execDepth = 0;
        if (execDepth >= 8) {
            out = "^1exec: recursion too deep^7";
            return false;
        }
        ++execDepth;
        int ok = 0, failed = 0;
        std::string line;
        while (std::getline(file, line)) {
            const std::string trimmed = TrimCopy(line);
            if (trimmed.empty() || trimmed[0] == '#') continue;
            std::string subOut;
            if (ConsoleCommandRegistry::Instance().Execute(trimmed, subOut)) {
                ++ok;
            } else {
                ++failed;
            }
        }
        --execDepth;
        out = "^2exec^7 " + path + ": " + std::to_string(ok) + " ok, " +
              std::to_string(failed) + " failed";
        return true;
    }

    // quit/exit shared handler: asks the Application's window to close.
    void ConsoleQuit(std::string& out) {
        Application* app = Application::GetInstance();
        if (!app) {
            out = "^3No application instance; nothing to quit^7";
            return;
        }
        out = app->RequestQuit()
                  ? "^1Quit requested^7 — closing application..."
                  : "^3No window (headless); cannot quit via console^7";
    }

} // anonymous namespace

void ConsoleCommandRegistry::RegisterBuiltins() {
    if (m_BuiltinsRegistered) return;
    m_BuiltinsRegistered = true;
    m_RegisteringBuiltins = true;

    // ================================================================
    // 1. 帮助 / 信息类
    // ================================================================

    Register({
        "help",
        "显示命令列表或指定命令的详细信息",
        "help [command]",
        [this](const std::vector<std::string>& args, std::string& out) {
            if (args.size() > 1) {
                // ── 查看单个命令详情 ──
                const auto* cmd = Find(args[1]);
                if (!cmd) {
                    out = "^1Unknown command:^7 " + args[1] + "\n"
                          "  Type 'help' or 'cmdlist' to see all available commands.";
                    return;
                }
                out = "^2" + cmd->name + "^7 — " + cmd->description + "\n"
                    + "  ^5Category:^7 " + (cmd->category.empty() ? "General" : cmd->category) + "\n"
                    + "  ^5Usage:^7 " + (cmd->usage.empty() ? cmd->name : cmd->usage);
            } else {
                // ── 按分类分组显示所有命令 ──
                std::map<std::string, std::vector<std::pair<std::string, std::string>>> groups;
                for (const auto& [name, cmd] : m_Commands) {
                    std::string cat = cmd.category.empty() ? "General" : cmd.category;
                    groups[cat].emplace_back(name, cmd.description);
                }

                out = "^5=== Commands (" + std::to_string(m_Commands.size()) + " total) ===^7\n";
                for (auto& [cat, cmds] : groups) {
                    std::sort(cmds.begin(), cmds.end());
                    out += "\n^3[" + cat + "]^7\n";
                    for (const auto& [n, desc] : cmds) {
                        out += "  ^2" + n;
                        if (n.size() < 20) out.append(20 - n.size(), ' ');
                        out += "^7 " + desc + "\n";
                    }
                }
                out += "\n^3Tip:^7 'help <command>' for details  |  'cmdlist' for same but formatted";
            }
        }
    });

    Register({
        "cmdlist",
        "按分类显示所有控制台命令",
        "cmdlist",
        [this](const std::vector<std::string>&, std::string& out) {
            // 动态按 category 字段分组，不依赖硬编码列表
            std::map<std::string, std::vector<std::string>> groups;
            for (const auto& [name, cmd] : m_Commands) {
                std::string cat = cmd.category.empty() ? "Misc" : cmd.category;
                groups[cat].push_back(name);
            }

            out = "^5=== Command Categories (" + std::to_string(m_Commands.size()) + " total) ===^7\n";
            for (auto& [cat, names] : groups) {
                std::sort(names.begin(), names.end());
                out += "\n^3[" + cat + "]^7\n";
                for (const auto& n : names) {
                    out += "  ^2" + n;
                    if (n.size() < 20) out.append(20 - n.size(), ' ');
                    out += "^7 " + m_Commands.at(n).description + "\n";
                }
            }
        }
    });

    Register({
        "echo",
        "输出指定文本到控制台",
        "echo <text...>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) return;
            for (size_t i = 1; i < args.size(); ++i) {
                if (i > 1) out += " ";
                out += args[i];
            }
        }
    });

    Register({
        "version",
        "显示引擎版本信息",
        "version",
        [](const std::vector<std::string>&, std::string& out) {
            out = std::string("^5=== Game Engine Demo ===^7\n"
                              "  Version:   ") +
                  kEngineVersion +
                  "\n"
                  "  Build:     " __DATE__ " " __TIME__ "\n"
                  "  Render:    OpenGL 4.6\n"
                  "  UI:        Dear ImGui 1.91\n"
                  "  Physics:   Box2D + Jolt Physics\n"
                  "  Audio:     OpenAL Soft\n"
                  "  Profiler:  Tracy 0.13";
        }
    });

    Register({
        "credits",
        "显示引擎技术栈致谢",
        "credits",
        [](const std::vector<std::string>&, std::string& out) {
            out = "^5=== Credits ===^7\n"
                  "  Game Engine Demo\n"
                  "  Built with:\n"
                  "    • GLFW         — Window & Input\n"
                  "    • GLAD         — OpenGL Loader\n"
                  "    • glm          — Mathematics\n"
                  "    • Box2D        — 2D Physics\n"
                  "    • Jolt Physics — 3D Physics\n"
                  "    • OpenAL Soft  — 3D Audio\n"
                  "    • spdlog       — Logging\n"
                  "    • stb          — Image Loading\n"
                  "    • Dear ImGui   — Editor UI\n"
                  "    • ImGuizmo     — Transform Gizmo\n"
                  "    • nlohmann/json — Serialization\n"
                  "    • Tracy        — Profiling\n"
                  "    • Freetype     — Font Rendering";
        }
    });

    // ================================================================
    // 2. 控制台自身
    // ================================================================

    Register({
        "clear",
        "清空控制台历史日志（由 ConsolePanel 面板处理）",
        "clear",
        [](const std::vector<std::string>&, std::string& out) {
            // GP1-DX S4a：ConsoleLog 环形缓冲已删除；面板输入行本地拦截
            // clear/cls 并清自身缓冲，此注册表版本仅为程序化调用兜底
            out = "^3no-op:^7 console clearing is handled by the Console panel "
                  "(its Clear button, or typing 'clear' in the panel input)";
        }
    });

    Register({
        "con_log",
        "查看引擎文件日志位置（持久化由 spdlog rotating sink 承担）",
        "con_log",
        [](const std::vector<std::string>& args, std::string& out) {
            (void)args;
            // GP1-DX S4a：原 SetLogPath 从无落盘实现（虚假功能）；
            // 文件日志由 Log::Init 的 rotating_file_sink 固定承担
            out = "^3file log:^7 logs/engine.log (rotating, 5MB x3, "
                  "configured at engine init)";
        }
    });

    Register({
        "con_height",
        "设置控制台面板高度（0.0 ~ 1.0 比例）",
        "con_height <ratio>",
        [](const std::vector<std::string>& args, std::string& out) {
            ConsolePanel* panel = Application::GetConsolePanel();
            if (!panel) {
                out = "^3No console panel registered^7";
                return;
            }
            if (args.size() < 2) {
                out = "Current console height ratio: " +
                      std::to_string(panel->GetHeightRatio());
                return;
            }
            float ratio;
            if (SafeStof(args[1], ratio) && ratio > 0.0f && std::isfinite(ratio)) {
                panel->SetHeightRatio(ratio);
                out = "^2Console height ratio set to^7 " +
                      std::to_string(panel->GetHeightRatio()) +
                      " ^3(applies next frame)^7";
            } else {
                out = "^1Invalid height ratio:^7 '" + args[1] + "'";
            }
        }
    });

    // ================================================================
    // 3. CVar 系统
    // ================================================================

    Register({
        "set",
        "设置控制台变量值",
        "set <name> <value>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 3) {
                out = "Usage: set <name> <value> (e.g. 'set player_speed 2.0')";
                return;
            }
            auto* cvar = CVarRegistry::Instance().Find(args[1]);
            if (!cvar) {
                out = "^1Unknown variable:^7 '" + args[1] + "'. Use 'get' to list all.";
                return;
            }
            std::string valueStr = args[2];
            for (size_t i = 3; i < args.size(); ++i)
                valueStr += " " + args[i];

            if (cvar->FromString(valueStr)) {
                out = "^2" + cvar->GetName() + "^7 = " + cvar->ToString();
            } else {
                out = "^1Failed to set^7 '" + args[1] + "' to '" + valueStr + "'\n"
                      "  Expected type: " + std::string(CVarTypeName(cvar->GetType()));
            }
        }
    });

    Register({
        "get",
        "查看控制台变量值（无参数时列出全部）",
        "get [name]",
        [](const std::vector<std::string>& args, std::string& out) {
            auto& registry = CVarRegistry::Instance();
            if (args.size() < 2) {
                out = "^5Registered CVars (" + std::to_string(registry.GetAll().size()) + "):^7\n";
                for (const auto& [name, cvar] : registry.GetAll()) {
                    out += "  " + name;
                    if (name.size() < 24)
                        out.append(24 - name.size(), ' ');
                    out += " (" + std::string(CVarTypeName(cvar->GetType())) + ") = "
                         + cvar->ToString() + "\n";
                }
                return;
            }
            auto* cvar = registry.Find(args[1]);
            if (!cvar) {
                out = "^1Unknown variable:^7 '" + args[1] + "'";
                return;
            }
            out = "^2" + cvar->GetName() + "^7 (" + CVarTypeName(cvar->GetType()) + ")"
                + " = ^5" + cvar->ToString() + "^7\n"
                + "  " + cvar->GetDescription();
        }
    });

    Register({
        "bind",
        "将按键绑定到控制台命令（bind 列出全部；bind <key> 查询单个）",
        "bind <key> <command...> | bind <key> | bind",
        [](const std::vector<std::string>& args, std::string& out) {
            auto& registry = ConsoleCommandRegistry::Instance();
            if (args.size() < 2) {
                const auto bindings = registry.GetKeyBindings();
                if (bindings.empty()) {
                    out = "^3No keys bound^7 (usage: bind <key> <command>)";
                    return;
                }
                out = "Bound keys:";
                for (const auto& [key, command] : bindings)
                    out += "\n  " + ConsoleCommandRegistry::KeyName(key) +
                           " -> " + command;
                return;
            }
            KeyCode key;
            if (!ConsoleCommandRegistry::ParseKeyName(args[1], &key)) {
                out = "^1Unknown key name:^7 '" + args[1] + "'";
                return;
            }
            if (args.size() == 2) {
                std::string existing;
                out = registry.FindKeyBinding(key, &existing)
                          ? "^2" + args[1] + "^7 -> " + existing
                          : "^3Key '" + args[1] + "' is not bound^7";
                return;
            }
            std::string commandLine = args[2];
            for (size_t i = 3; i < args.size(); ++i)
                commandLine += " " + args[i];
            registry.BindKey(key, commandLine);
            out = "^2Bound^7 '" + args[1] + "' -> '" + commandLine + "'";
        }
    });

    Register({
        "unbind",
        "解除按键绑定",
        "unbind <key>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                out = "Usage: unbind <key>";
                return;
            }
            KeyCode key;
            if (!ConsoleCommandRegistry::ParseKeyName(args[1], &key)) {
                out = "^1Unknown key name:^7 '" + args[1] + "'";
                return;
            }
            out = ConsoleCommandRegistry::Instance().UnbindKey(key)
                      ? "^2Unbound^7 key: " + args[1]
                      : "^3Key '" + args[1] + "' was not bound^7";
        }
    });

    // ================================================================
    // 4. 时间控制
    // ================================================================

    Register({
        "timescale",
        "设置游戏时间速率（0=暂停, 0.5=半速, 1=正常, 2=双倍, 5=极速）",
        "timescale <value>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                out = "Current timescale: ^5" + std::to_string(Time::GetTimeScale()) + "^7\n"
                      "  " + DescribeSpeed(Time::GetTimeScale());
                return;
            }
            float scale;
            if (!SafeStof(args[1], scale)) {
                out = "^1Invalid value:^7 '" + args[1] + "'. Use a number (0.0 ~ 100.0)";
                return;
            }
            scale = std::max(0.0f, std::min(100.0f, scale));
            Time::SetTimeScale(scale);
            out = "^2Timescale set to^7 " + std::to_string(scale) + "  ^5[ " + DescribeSpeed(scale) + " ]^7";
        }
    });

    Register({
        "pause",
        "暂停游戏（设置 TimeScale = 0）",
        "pause",
        [](const std::vector<std::string>&, std::string& out) {
            Time::Pause();
            out = "^5|| Game PAUSED^7\n  Use 'resume' or 'unpause' to continue.";
        }
    });

    Register({
        "resume",
        "恢复游戏至正常速度（TimeScale = 1）",
        "resume",
        [](const std::vector<std::string>&, std::string& out) {
            Time::Resume();
            out = "^2> Game resumed^7 (timescale = 1.0)";
        }
    });

    Register({
        "unpause",
        "resume 的别名 — 恢复游戏",
        "unpause",
        [](const std::vector<std::string>&, std::string& out) {
            Time::Resume();
            out = "^2> Game resumed^7 (timescale = 1.0)";
        }
    });

    Register({
        "slowmo",
        "切换慢动作模式（0.5x 半速）",
        "slowmo",
        [](const std::vector<std::string>&, std::string& out) {
            float current = Time::GetTimeScale();
            if (std::abs(current - 0.5f) < 0.01f) {
                Time::Resume();
                out = "^2Slow-mo disabled^7, returned to normal speed.";
            } else {
                Time::SetTimeScale(0.5f);
                out = "^3< Slow-mo enabled^7 (0.5x). Use 'resume' for normal speed.";
            }
        }
    });

    Register({
        "speed",
        "显示当前游戏速率详细状态",
        "speed",
        [](const std::vector<std::string>&, std::string& out) {
            float scale = Time::GetTimeScale();
            float gameDt = Time::GetGameDeltaTime();
            float rawDt  = Time::GetDeltaTime();
            out = "^5=== Time State ===^7\n"
                  "  Timescale:  ^2" + std::to_string(scale) + "^7\n"
                  "  Game dt:    " + std::to_string(gameDt) + "s\n"
                  "  Raw dt:     " + std::to_string(rawDt) + "s\n"
                  "  Status:     ^5[ " + std::string(DescribeSpeed(scale)) + " ]^7";
        }
    });

    // ================================================================
    // 5. 渲染 / 图形
    // ================================================================

    Register({
        "r_stats",
        "显示当前帧渲染统计信息",
        "r_stats",
        [](const std::vector<std::string>&, std::string& out) {
            // 真实计数（非破坏性读取：重置归 StatusBar 所有）。
            // 无渲染上下文时如实回报，不编造数字。
            Application* app = Application::GetInstance();
            IRenderContext* ctx = app ? app->GetRenderContext() : nullptr;
            if (!ctx) {
                out = "^3No render context; render stats unavailable^7";
                return;
            }
            out = "^5=== Render Stats ===^7\n"
                  "  Draw calls: " + std::to_string(ctx->GetDrawCallCount()) +
                  "\n  Vertices:   " + std::to_string(ctx->GetVertexCount()) +
                  "\n  Triangles:  " + std::to_string(ctx->GetTriangleCount());
        }
    });

    Register({
        "r_wireframe",
        "切换线框模式（预览功能）",
        "r_wireframe [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            // ViewMode::Wireframe is applied by the render context
            // (glPolygonMode LINE + cull save/restore), so toggling
            // the production view mode is the whole integration.
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; wireframe unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = std::string("Wireframe: ") +
                      (app->ProductionViewMode() == ViewMode::Wireframe
                           ? "ON"
                           : "OFF");
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg == "on" || arg == "1") {
                app->SetProductionViewMode(ViewMode::Wireframe);
                out = "^2Wireframe ON^7";
            } else if (arg == "off" || arg == "0") {
                app->SetProductionViewMode(ViewMode::Normal);
                out = "^2Wireframe OFF^7";
            } else {
                out = "^1Invalid wireframe argument:^7 '" + args[1] +
                      "'  Usage: r_wireframe on|off";
            }
        }
    });

    Register({
        "r_taa",
        "开关生产帧时间抗锯齿（TAA；开启后替代 FXAA）",
        "r_taa [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; TAA unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = std::string("TAA: ") +
                      (app->ProductionTaaEnabled() ? "ON" : "OFF");
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg == "on" || arg == "1") {
                app->SetProductionAAType(AAType::TAA);
                out = "^2TAA ON^7 (replaces FXAA on Normal/Rendered)";
            } else if (arg == "off" || arg == "0") {
                app->SetProductionAAType(AAType::FXAA);
                out = "^2TAA OFF^7 (FXAA)";
            } else {
                out = "^1Invalid r_taa argument:^7 '" + args[1] +
                      "'  Usage: r_taa on|off";
            }
        }
    });

    Register({
        "r_bloom",
        "开关生产帧泛光（Bloom；默认关）",
        "r_bloom [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; bloom unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = std::string("Bloom: ") +
                      (app->ProductionBloomEnabled() ? "ON" : "OFF");
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg == "on" || arg == "1") {
                app->SetProductionBloomEnabled(true);
                out = "^2Bloom ON^7";
            } else if (arg == "off" || arg == "0") {
                app->SetProductionBloomEnabled(false);
                out = "^2Bloom OFF^7";
            } else {
                out = "^1Invalid r_bloom argument:^7 '" + args[1] +
                      "'  Usage: r_bloom on|off";
            }
        }
    });

    Register({
        "r_particles",
        "开关生产帧 GPU 粒子（RHI compute；默认关，支持 burst 发射）",
        "r_particles [on|off|burst]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; GPU particles unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = std::string("GPU particles: ") +
                      (app->ProductionParticlesEnabled() ? "ON" : "OFF") +
                      (app->ProductionParticlesReady() ? " (ready)"
                                                       : " (not configured)");
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg == "on" || arg == "1") {
                if (!app->ProductionParticlesReady() &&
                    !app->ConfigureProductionParticles(GPUParticleConfig{})) {
                    out = "^1GPU particles unavailable (no production RHI device)^7";
                    return;
                }
                app->SetProductionParticlesEnabled(true);
                out = "^2GPU particles ON^7";
            } else if (arg == "off" || arg == "0") {
                app->SetProductionParticlesEnabled(false);
                out = "^2GPU particles OFF^7";
            } else if (arg == "burst") {
                if (!app->ProductionParticlesReady() &&
                    !app->ConfigureProductionParticles(GPUParticleConfig{})) {
                    out = "^1GPU particles unavailable (no production RHI device)^7";
                    return;
                }
                app->SetProductionParticlesEnabled(true);
                app->SpawnProductionParticles(256);
                out = "^2GPU particles ON^7 (spawned 256 particles)";
            } else {
                out = "^1Invalid r_particles argument:^7 '" + args[1] +
                      "'  Usage: r_particles on|off|burst";
            }
        }
    });

    Register({
        "r_vsync",
        "启用/关闭垂直同步",
        "r_vsync [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; display unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = std::string("VSync: ") +
                      (app->ProductionVSyncEnabled() ? "ON" : "OFF");
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg != "on" && arg != "off" && arg != "1" && arg != "0") {
                out = "^1Invalid VSync value:^7 '" + args[1] + "'. Use on|off";
                return;
            }
            const bool enable = (arg == "on" || arg == "1");
            const bool applied = app->SetProductionVSync(enable);
            out = "^2VSync^7 " + std::string(enable ? "ON" : "OFF") +
                  (applied ? "" : " ^3(no window; stored only)^7");
        }
    });

    Register({
        "r_fps",
        "显示/限制最大帧率",
        "r_fps [max_fps]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; display unavailable^7";
                return;
            }
            if (args.size() < 2) {
                const int32 cap = app->ProductionTargetFpsCap();
                out = cap > 0 ? "Current FPS limit: " + std::to_string(cap)
                              : "Current FPS limit: unlimited";
                return;
            }
            int32 fps;
            if (SafeStoi(args[1], fps) && fps >= 0 && fps <= 1000) {
                app->SetProductionTargetFpsCap(fps);
                out = fps > 0
                          ? "^2FPS limit set to^7 " + std::to_string(fps)
                          : "^2FPS limit removed (unlimited)^7";
            } else {
                out = "^1Invalid FPS:^7 '" + args[1] +
                      "'. Use 0 (unlimited) or 1..1000.";
            }
        }
    });

    Register({
        "r_fullscreen",
        "切换全屏/窗口模式（可指定显示器索引）",
        "r_fullscreen [on|off|monitor <index>]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; display unavailable^7";
                return;
            }
            if (args.size() >= 2) {
                const std::string arg = ToLower(args[1]);
                if (arg == "monitor") {
                    int32 index = 0;
                    if (args.size() < 3 || !SafeStoi(args[2], index) ||
                        !app->SetProductionFullscreenMonitor(index)) {
                        const int32 count = app->ProductionMonitorCount();
                        out = "^1Invalid monitor index:^7 '" +
                              (args.size() >= 3 ? args[2] : std::string()) +
                              "'. Use 0.." +
                              std::to_string(count > 0 ? count - 1 : 15) +
                              ".";
                        return;
                    }
                    out = "^2Fullscreen monitor set to^7 " +
                          std::to_string(app->ProductionFullscreenMonitor());
                    const int32 count = app->ProductionMonitorCount();
                    if (count > 0) {
                        out += " (of " + std::to_string(count) + ")";
                    }
                    if (!app->ProductionFullscreen()) {
                        out += " ^3(applies when fullscreen)^7";
                    }
                    return;
                }
                if (arg == "on" || arg == "off") {
                    if (!app->SetProductionFullscreen(arg == "on")) {
                        out = "^3No window (headless); fullscreen unavailable^7";
                        return;
                    }
                    out = app->ProductionFullscreen()
                              ? "^2Fullscreen ON^7"
                              : "^2Fullscreen OFF (windowed)^7";
                    return;
                }
                out = "^1Invalid r_fullscreen argument:^7 '" + args[1] +
                      "'  Usage: r_fullscreen [on|off|monitor <index>]";
                return;
            }
            if (!app->ToggleProductionFullscreen()) {
                out = "^3No window (headless); fullscreen unavailable^7";
                return;
            }
            out = app->ProductionFullscreen()
                      ? "^2Fullscreen ON^7"
                      : "^2Fullscreen OFF (windowed)^7";
        }
    });

    Register({
        "r_resolution",
        "设置窗口分辨率",
        "r_resolution <width> <height>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 3) {
                out = "Usage: r_resolution <width> <height>\n"
                      "  e.g. 'r_resolution 1920 1080'";
                return;
            }
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; display unavailable^7";
                return;
            }
            int32 w = 0, h = 0;
            if (!SafeStoi(args[1], w) || !SafeStoi(args[2], h) ||
                w < 320 || w > 16384 || h < 200 || h > 16384) {
                out = "^1Invalid resolution:^7 '" + args[1] + "x" + args[2] +
                      "'. Use 320..16384 x 200..16384.";
                return;
            }
            const bool applied = app->SetProductionWindowSize(w, h);
            out = "^2Resolution set to^7 " + std::to_string(w) + "x" +
                  std::to_string(h) +
                  (applied ? ""
                           : " ^3(no window; stored for next creation)^7");
        }
    });

    Register({
        "r_aa",
        "设置抗锯齿模式",
        "r_aa [0|2|4|8|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; display unavailable^7";
                return;
            }
            if (args.size() < 2) {
                const int32_t samples = app->ProductionMsaaSamples();
                out = samples > 0
                          ? "Current AA: MSAA x" + std::to_string(samples) +
                                "\n  Options: off, 2, 4, 8"
                          : "Current AA: off\n  Options: off, 2, 4, 8";
                return;
            }
            const std::string arg = ToLower(args[1]);
            int32_t requested = -1;
            if (arg == "off" || arg == "0") {
                requested = 0;
            } else {
                int32 parsed = 0;
                if (SafeStoi(args[1], parsed)) requested = parsed;
            }
            if (requested < 0) {
                out = "^1Invalid AA mode:^7 '" + args[1] +
                      "'. Use off, 2, 4, 8";
                return;
            }
            app->SetProductionMsaaSamples(requested);
            const int32_t applied = app->ProductionMsaaSamples();
            out = applied > 0
                      ? "^2Anti-aliasing set to MSAA x" +
                            std::to_string(applied) + "^7"
                      : "^2Anti-aliasing off^7";
        }
    });

    Register({
        "r_drawcalls",
        "查看/设置每帧绘制调用上限（0=无限）",
        "r_drawcalls [limit]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; render stats unavailable^7";
                return;
            }
            if (args.size() >= 2) {
                int32 limit = 0;
                if (!SafeStoi(args[1], limit) || limit < 0 ||
                    limit > 100000) {
                    out = "^1Invalid draw call limit:^7 '" + args[1] +
                          "'. Use 0 (unlimited) or 1..100000.";
                    return;
                }
                app->SetProductionDrawCallLimit(limit);
                out = limit > 0
                          ? "^2Draw call limit set to^7 " +
                                std::to_string(limit)
                          : "^2Draw call limit removed (unlimited)^7";
                return;
            }
            const int32 limit = app->ProductionDrawCallLimit();
            out = limit > 0
                      ? "Draw call limit: " + std::to_string(limit)
                      : "Draw call limit: unlimited";
            if (auto* context = app->GetRenderContext()) {
                out += "\n  Current frame: " +
                       std::to_string(context->GetDrawCallCount()) +
                       " draw calls, " +
                       std::to_string(context->GetDroppedDrawCalls()) +
                       " dropped";
            }
        }
    });

    Register({
        "r_debug",
        "切换渲染调试可视化（法线/深度/光照等）",
        "r_debug [none|unlit|normals|depth|albedo|roughness|metallic|specular|lighting|rendered|xray]",
        [](const std::vector<std::string>& args, std::string& out) {
            // Drives Application's production ViewMode directly (the
            // phys_pause pattern): 3D production frames feed it to
            // the shader as u_ViewMode. Only modes the production
            // shader implements are offered; uv has no channel.
            const char* usage =
                "  Usage: r_debug <none|unlit|normals|depth|albedo|"
                "roughness|metallic|specular|lighting|rendered|xray>";
            Application* app = Application::GetInstance();
            if (args.size() < 2) {
                if (!app) {
                    out = "^3No application instance; render debug "
                          "unavailable^7\n";
                } else {
                    out = std::string("Render debug mode: ") +
                          ViewModeToString(app->ProductionViewMode()) + "\n";
                }
                out += usage;
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg == "uv") {
                out = "^3uv channel not implemented in the production "
                      "shader^7\n";
                out += usage;
                return;
            }
            struct ModeEntry {
                const char* name;
                ViewMode mode;
            };
            static const ModeEntry kModes[] = {
                {"none", ViewMode::Normal},
                {"unlit", ViewMode::Unlit},
                {"normals", ViewMode::GBuffer_Normal},
                {"depth", ViewMode::GBuffer_Depth},
                {"albedo", ViewMode::GBuffer_Albedo},
                {"roughness", ViewMode::GBuffer_Roughness},
                {"metallic", ViewMode::GBuffer_Metallic},
                {"specular", ViewMode::GBuffer_Specular},
                {"lighting", ViewMode::LightingOnly},
                {"rendered", ViewMode::Rendered},
                {"xray", ViewMode::XRay},
            };
            for (const ModeEntry& entry : kModes) {
                if (arg == entry.name) {
                    if (!app) {
                        out = "^3No application instance; render debug "
                              "unavailable^7";
                        return;
                    }
                    app->SetProductionViewMode(entry.mode);
                    out = "^2Render debug mode:^7 " +
                          std::string(ViewModeToString(entry.mode));
                    return;
                }
            }
            out = "^1Invalid render debug mode:^7 '" + args[1] + "'\n";
            out += usage;
        }
    });

    // ================================================================
    // 6. 物理
    // ================================================================

    Register({
        "phys_gravity",
        "设置/查看物理世界重力",
        "phys_gravity <x> <y>",
        [](const std::vector<std::string>& args, std::string& out) {
            // No live-world access at this layer: never fabricate a
            // gravity value. The editor bridge shadows this stub
            // during Play, when runtimes own their worlds (9.253).
            if (args.size() < 3) {
                out = "^3Gravity unavailable (no live physics world; "
                      "gravity applies during editor Play)^7\n"
                      "  Usage: phys_gravity <x> <y>\n"
                      "  e.g. 'phys_gravity 0 -20' for heavier gravity\n"
                      "       'phys_gravity 0 0' for zero-G";
                return;
            }
            out = "^3No live physics world (gravity applies during "
                  "editor Play)^7";
        }
    });

    Register({
        "phys_debug",
        "切换物理调试绘制（碰撞体/关节等）",
        "phys_debug [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            bool enable = (args.size() < 2) || (ToLower(args[1]) == "on" || args[1] == "1");
            if (args.size() >= 2 && ToLower(args[1]) == "off") enable = false;
            // No renderer backend exists at this layer; the editor
            // bridge shadows this stub and drives the runtimes'
            // debug-draw seam (9.255).
            out = "^2Physics debug draw^7 " + std::string(enable ? "ON" : "OFF")
                + " ^3(core layer: no backend installed)^7";
        }
    });

    Register({
        "phys_speed",
        "设置物理模拟速率倍率",
        "phys_speed <multiplier>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                out = "Physics speed multiplier: " +
                      std::to_string(Time::GetTimeScale()) + "x " +
                      DescribeSpeed(Time::GetTimeScale());
                return;
            }
            float mult;
            if (SafeStof(args[1], mult) && mult > 0.0f &&
                std::isfinite(mult)) {
                Time::SetTimeScale(mult);
                out = "^2Physics speed set to^7 " + std::to_string(mult) + "x " +
                      DescribeSpeed(mult);
            } else {
                out = "^1Invalid multiplier:^7 '" + args[1] + "'";
            }
        }
    });

    Register({
        "phys_pause",
        "暂停物理模拟",
        "phys_pause",
        [](const std::vector<std::string>&, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; physics unavailable^7";
                return;
            }
            PauseController& pause = app->GetPauseController();
            const bool nowPaused = !pause.HasReason(PauseReason::Physics);
            pause.SetReason(PauseReason::Physics, nowPaused);
            out = nowPaused ? "^2Physics simulation paused^7"
                            : "^2Physics simulation resumed^7";
        }
    });

    // ================================================================
    // 7. 音频
    // ================================================================

    Register({
        "s_volume",
        "设置主音量（0.0 ~ 1.0）",
        "s_volume <level>",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (args.size() < 2) {
                if (!app) {
                    out = "^3No application instance; audio unavailable^7";
                    return;
                }
                const float cur = app->ProductionAudioMasterVolume();
                out = "Master volume: " + std::to_string(cur) + " (" +
                      std::to_string(static_cast<int>(cur * 100.0f)) + "%)" +
                      (app->ProductionAudioMuted() ? " ^3[muted]^7" : "");
                return;
            }
            float vol;
            if (!SafeStof(args[1], vol)) {
                out = "^1Invalid volume:^7 '" + args[1] + "'. Use 0.0 ~ 1.0";
                return;
            }
            if (!app) {
                out = "^3No application instance; volume unchanged^7";
                return;
            }
            app->SetProductionAudioMasterVolume(vol);
            const float applied = app->ProductionAudioMasterVolume();
            out = "^2Master volume set to^7 " +
                  std::to_string(static_cast<int>(applied * 100.0f)) + "%";
        }
    });

    Register({
        "s_mute",
        "静音/取消静音",
        "s_mute",
        [](const std::vector<std::string>&, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; audio unavailable^7";
                return;
            }
            const bool nowMuted = !app->ProductionAudioMuted();
            app->SetProductionAudioMuted(nowMuted);
            out = nowMuted ? "^2Muted^7 (s_volume to unmute)"
                           : "^2Unmuted^7 at " +
                                 std::to_string(static_cast<int>(
                                     app->ProductionAudioMasterVolume() * 100.0f)) +
                                 "%";
        }
    });

    Register({
        "s_debug",
        "显示音频调试信息（活动音源/缓冲等）",
        "s_debug",
        [](const std::vector<std::string>&, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; audio unavailable^7";
                return;
            }
            const char* stateName = "no-engine";
            std::string stateBuf;
            if (IAudioEngine* engine = app->GetAudioEngine()) {
                switch (engine->GetState()) {
                    case AudioEngineState::Uninitialized: stateName = "uninitialized"; break;
                    case AudioEngineState::Ready:         stateName = "ready"; break;
                    case AudioEngineState::Failed:        stateName = "failed"; break;
                    case AudioEngineState::ShuttingDown:  stateName = "shutting-down"; break;
                    case AudioEngineState::Shutdown:      stateName = "shutdown"; break;
                }
                stateBuf = stateName;
            }
            std::ostringstream oss;
            oss << "Audio: ready=" << (app->ProductionAudioReady() ? "true" : "false")
                << " state=" << stateBuf
                << " headless=" << (app->IsHeadless() ? "true" : "false") << "\n"
                << " master=" << app->ProductionAudioMasterVolume()
                << " music=" << app->ProductionAudioMusicVolume()
                << " sfx=" << app->ProductionAudioSfxVolume()
                << " channels=" << app->ProductionAudioChannels()
                << " muted=" << (app->ProductionAudioMuted() ? "true" : "false") << "\n"
                << " active one-shots: " << Audio::GetActiveOneShotCount() << "\n"
                << " hi-z culled (last frame): " << app->ProductionHiZCulledCount();
            out = oss.str();
        }
    });

    Register({
        "s_restart",
        "重启音频引擎",
        "s_restart",
        [](const std::vector<std::string>&, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; audio unavailable^7";
                return;
            }
            if (app->IsHeadless()) {
                out = "^3Headless application: audio subsystem disabled^7";
                return;
            }
            const bool ready = app->RestartProductionAudio();
            out = ready ? "^2Audio engine restarted^7"
                        : "^1Audio restart failed (no device?)^7";
        }
    });

    // ── 作弊命令已移除 ──
    // 游戏相关的作弊命令（god, noclip, fly, kill, heal, ammo, give, tp, spawn, sv_cheats）
    // 不再在引擎内置实现。请在各应用的 OnStartup() 中使用 CONSOLE_CMD 宏注册：
    //
    // CONSOLE_CMD("god", "Game", "Toggle god mode", "", {
    //     g_GodMode = !g_GodMode;
    //     out = g_GodMode ? "^5God mode ON^7" : "^5God mode OFF^7";
    // });

    // ================================================================
    // 9. 编辑器
    // ================================================================

    Register({
        "play",
        "进入游戏运行模式（需编辑器会话，内点 Play）",
        "play",
        [](const std::vector<std::string>&, std::string& out) {
            // The editor bridge shadows this with a real Play handler; the
            // core-layer builtin must not claim the mode was activated.
            out = "^3Play mode requires an active editor session^7\n"
                  "  Click the Play button in Editor toolbar, or Scene -> Play";
        }
    });

    Register({
        "stop",
        "停止游戏运行模式，返回编辑器（需编辑器会话）",
        "stop",
        [](const std::vector<std::string>&, std::string& out) {
            out = "^3Not in Play mode^7 (Play mode requires an editor session; "
                  "nothing to stop)";
        }
    });

    Register({
        "save",
        "保存当前场景（需编辑器会话）",
        "save [file_path]",
        [](const std::vector<std::string>& args, std::string& out) {
            out = "^3Scene save unavailable^7";
            if (args.size() >= 2) out += " for '" + args[1] + "'";
            out += " (no editor session; use the editor's Save Scene action)";
        }
    });

    Register({
        "load",
        "加载场景文件（需编辑器会话）",
        "load <file_path>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                out = "Usage: load <file_path>\n"
                      "  e.g. 'load scenes/test_scene.json'";
                return;
            }
            out = "^3Scene load unavailable^7 for '" + args[1] +
                  "' (no editor session; use the editor's Open Project action)";
        }
    });

    Register({
        "undo",
        "撤销上一步操作（需编辑器会话）",
        "undo",
        [](const std::vector<std::string>&, std::string& out) {
            out = "^3Undo unavailable^7 (no editor session; use the editor's "
                  "Undo action)";
        }
    });

    Register({
        "redo",
        "重做已撤销的操作（需编辑器会话）",
        "redo",
        [](const std::vector<std::string>&, std::string& out) {
            out = "^3Redo unavailable^7 (no editor session; use the editor's "
                  "Redo action)";
        }
    });

    // ================================================================
    // 10. 系统
    // ================================================================

    Register({
        "quit",
        "退出游戏/编辑器",
        "quit",
        [](const std::vector<std::string>&, std::string& out) {
            ConsoleQuit(out);
        }
    });

    Register({
        "exit",
        "quit 的别名 — 退出程序",
        "exit",
        [](const std::vector<std::string>&, std::string& out) {
            ConsoleQuit(out);
        }
    });

    Register({
        "exec",
        "执行一个脚本文件中的命令序列",
        "exec <filename>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                out = "Usage: exec <filename>\n"
                      "  e.g. 'exec autoexec.cfg' — runs on startup";
                return;
            }
            (void)ExecuteScriptFile(args[1], out);
        }
    });

    Register({
        "config",
        "查看/管理引擎配置",
        "config [save|load|reset] [path]",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                out = "Usage: config save|load|reset [path]\n"
                      "  save  — Save current settings to config file\n"
                      "  load  — Load settings from config file\n"
                      "  reset — Reset to defaults";
                return;
            }
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; settings unavailable^7";
                return;
            }
            const std::string path =
                args.size() > 2 ? args[2] : "assets/config/engine_settings.json";
            if (args[1] == "save") {
                out = app->SaveEngineSettingsFile(path)
                          ? "^2Configuration saved to^7 " + path
                          : "^1Failed to save configuration to^7 " + path;
            } else if (args[1] == "load") {
                app->LoadEngineSettingsFile(path);
                out = "^2Configuration loaded from^7 " + path +
                      " ^3(missing file -> defaults created)^7";
            } else if (args[1] == "reset") {
                app->ResetEngineSettingsToDefaults();
                out = "^3Configuration reset to defaults^7";
            } else {
                out = "^1Unknown subcommand:^7 " + args[1];
            }
        }
    });

    Register({
        "log",
        "控制日志系统（级别/过滤）",
        "log [level|filter] [param]",
        [](const std::vector<std::string>& args, std::string& out) {
            const auto parseLevel = [](const std::string& text,
                                       Log::Level& level) {
                const std::string lower = ToLower(text);
                if (lower == "trace") level = Log::Level::Trace;
                else if (lower == "debug") level = Log::Level::Debug;
                else if (lower == "info") level = Log::Level::Info;
                else if (lower == "warn") level = Log::Level::Warn;
                else if (lower == "error") level = Log::Level::Error;
                else if (lower == "critical") level = Log::Level::Critical;
                else if (lower == "off") level = Log::Level::Off;
                else return false;
                return true;
            };
            if (args.size() < 2) {
                out = "Usage:\n"
                      "  log level <level>             — global level\n"
                      "  log level <category> <level>  — per-logger level\n"
                      "  log status                    — capabilities";
                return;
            }
            if (args[1] == "status") {
                out = "^5Log System Status^7\n"
                      "  Levels are write-only through this API (no getter);\n"
                      "  set globally or per logger category via Log::SetLevel.";
            } else if (args[1] == "level" && args.size() == 3) {
                Log::Level level;
                if (parseLevel(args[2], level)) {
                    Log::SetLevel(level);
                    out = "^2Log level set to^7 " + ToLower(args[2]);
                } else {
                    out = "^1Invalid log level:^7 '" + args[2] + "'";
                }
            } else if (args[1] == "level" && args.size() == 4) {
                Log::Level level;
                if (parseLevel(args[3], level)) {
                    Log::SetLevel(args[2], level);
                    out = "^2Log level requested for^7 '" + args[2] + "': " +
                          ToLower(args[3]) +
                          " ^3(applies if the logger exists)^7";
                } else {
                    out = "^1Invalid log level:^7 '" + args[3] + "'";
                }
            } else if (args[1] == "level") {
                out = "^1Usage:^7 log level <level> | log level <category> <level>";
            } else if (args[1] == "filter") {
                out = "^3No keyword filter support; use per-category levels^7";
            } else {
                out = "^3Log command^7 — see 'log status'";
            }
        }
    });

    Register({
        "crash",
        "显示崩溃报告测试说明（控制台不直接触发崩溃）",
        "crash",
        [](const std::vector<std::string>&, std::string& out) {
            out = "^3Console crash triggering is disabled^7\n"
                  "  Crash report capture is exercised by the crash harness "
                  "(tests/test_bridge/M1FCrashHarness.cpp).";
        }
    });

    Register({
        "screenshot",
        "截取当前帧到文件",
        "screenshot [filename]",
        [](const std::vector<std::string>& args, std::string& out) {
            // 保存周期性捕获的最近帧（Run 循环每 30 帧 CaptureFrame）；
            // SaveLastFrame 无扩展名时补 .tga，回报中的名字与之对齐。
            if (!ScreenshotCapture::HasFrame()) {
                out = "^3No captured frame yet (let the app run a few frames first)^7";
                return;
            }
            const std::string name =
                (args.size() > 1)
                    ? args[1]
                    : "screenshot_" + std::to_string(std::time(nullptr));
            const std::string written =
                ScreenshotCapture::ResolveScreenshotPath(name);
            out = ScreenshotCapture::SaveLastFrame(name)
                      ? "^2Screenshot saved to^7 " + written
                      : "^1Failed to write screenshot:^7 " + written;
        }
    });

    // ================================================================
    // 11. Profiler & 内存
    // ================================================================

    Register({
        "profiler",
        "Profiler (Tracy) 调试工具",
        "profiler [status|help|server]",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() > 1) {
                std::string sub = args[1];
                if (sub == "status") {
                    out = Profiler::GetDetailedStatus();
                } else if (sub == "help") {
                    out = Profiler::GetHelp();
                } else if (sub == "server") {
                    if (Profiler::LaunchServer()) {
                        out = "^2Launching Tracy Server...^7\n"
                              "Server should appear shortly. It will auto-discover this app.";
                    } else {
                        out = "^3Could not find Tracy Server executable.^7\n"
                              "Download from: https://github.com/wolfpld/tracy/releases";
                    }
                } else {
                    out = "^1Unknown subcommand:^7 " + sub + ". Try: status, help, server";
                }
            } else {
                out = Profiler::GetDetailedStatus();
            }
        }
    });

    Register({
        "memory",
        "显示详细内存使用统计",
        "memory",
        [](const std::vector<std::string>&, std::string& out) {
            out = MemoryTracker::GetStatsString();
        }
    });

    Register({
        "memory_panel",
        "打开/关闭内存监控面板",
        "memory_panel [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; memory panel unavailable^7";
                return;
            }
            MemoryPanel& panel = app->GetMemoryPanel();
            bool show = !panel.IsVisible();
            if (args.size() >= 2) {
                const std::string arg = ToLower(args[1]);
                if (arg == "on" || arg == "1") {
                    show = true;
                } else if (arg == "off" || arg == "0") {
                    show = false;
                } else {
                    out = "^1Invalid memory_panel argument:^7 '" + args[1] +
                          "'. Use on|off";
                    return;
                }
            }
            panel.SetVisible(show);
            out = show ? "^2Memory panel ON^7" : "^2Memory panel OFF^7";
        }
    });

    // ================================================================
    // 12. 输入 / UI
    // ================================================================

    Register({
        "cl_sensitivity",
        "设置鼠标灵敏度",
        "cl_sensitivity <value>",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; camera unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = "Mouse sensitivity: " +
                      std::to_string(app->ProductionCameraSensitivity());
                return;
            }
            float sens;
            if (SafeStof(args[1], sens) && sens > 0.0f && std::isfinite(sens)) {
                app->SetProductionCameraSensitivity(sens);
                out = "^2Mouse sensitivity set to^7 " +
                      std::to_string(app->ProductionCameraSensitivity());
            } else {
                out = "^1Invalid sensitivity:^7 '" + args[1] + "'";
            }
        }
    });

    Register({
        "cl_invert",
        "切换鼠标 Y 轴反转",
        "cl_invert [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; camera unavailable^7";
                return;
            }
            bool invert;
            if (args.size() < 2) {
                invert = !app->ProductionCameraInvertY();
            } else if (ToLower(args[1]) == "off" || args[1] == "0") {
                invert = false;
            } else if (ToLower(args[1]) == "on" || args[1] == "1") {
                invert = true;
            } else {
                out = "^1Invalid invert value:^7 '" + args[1] + "'. Use on|off";
                return;
            }
            app->SetProductionCameraInvertY(invert);
            out = "^2Mouse Y-axis invert^7: " +
                  std::string(invert ? "ON" : "OFF");
        }
    });

    Register({
        "cl_showmouse",
        "切换鼠标光标可见性",
        "cl_showmouse [on|off]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; camera unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = "^2Mouse cursor^7: " +
                      std::string(app->ProductionCursorVisible() ? "visible"
                                                                  : "hidden");
                return;
            }
            const std::string arg = ToLower(args[1]);
            bool show;
            if (arg == "on" || arg == "1") {
                show = true;
            } else if (arg == "off" || arg == "0") {
                show = false;
            } else {
                out = "^1Invalid cursor value:^7 '" + args[1] + "'. Use on|off";
                return;
            }
            const bool applied = app->SetProductionCursorVisible(show);
            out = "^2Mouse cursor^7: " + std::string(show ? "visible" : "hidden") +
                  (applied ? "" : " ^3(no window; stored only)^7");
        }
    });

    Register({
        "cl_crosshair",
        "开关/切换准星样式（cross|dot|t）",
        "cl_crosshair [on|off|cross|dot|t]",
        [](const std::vector<std::string>& args, std::string& out) {
            Application* app = Application::GetInstance();
            if (!app) {
                out = "^3No application instance; crosshair unavailable^7";
                return;
            }
            if (args.size() < 2) {
                out = std::string("Crosshair: ") +
                      (app->ProductionCrosshairEnabled() ? "ON" : "OFF") +
                      " (style=" + app->ProductionCrosshairStyle() + ")";
                return;
            }
            const std::string arg = ToLower(args[1]);
            if (arg == "on" || arg == "1") {
                app->SetProductionCrosshairEnabled(true);
                out = "^2Crosshair ON^7";
                return;
            }
            if (arg == "off" || arg == "0") {
                app->SetProductionCrosshairEnabled(false);
                out = "^2Crosshair OFF^7";
                return;
            }
            if (app->SetProductionCrosshairStyle(arg)) {
                out = "^2Crosshair style set to^7 " + arg;
                return;
            }
            out = "^1Invalid crosshair argument:^7 '" + args[1] +
                  "'. Use on|off|cross|dot|t";
        }
    });

    Register({
        "ui_scale",
        "设置 UI 缩放比例",
        "ui_scale <scale>",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                // UI-DPI-1: 报告实时 scale，而不是硬编码 1.0；路径与 ui_theme 一致（UIManager 单点）。
                const float current = UIManager::GetScale();
                out = "Current UI scale: " + std::to_string(current)
                    + "\n  Usage: ui_scale <0.25 ~ 4.0> (Ctrl+mouse wheel in ImGui also applies)";
                return;
            }
            float scale;
            if (SafeStof(args[1], scale) && scale >= 0.25f && scale <= 4.0f) {
                // UI-DPI-1: 走 UIManager::SetScale 单点路径 —— 帧间重建图集 + 重缩放样式。
                if (!UIManager::IsInitialized()) {
                    out = "^3UI manager not initialized; scale not applied^7";
                } else {
                    UIManager::SetScale(scale);
                    out = "^2UI scale set to^7 " + std::to_string(scale)
                        + " ^3(applied next frame)^7";
                }
            } else {
                out = "^1Invalid scale:^7 '" + args[1] + "'. Use 0.25 ~ 4.0";
            }
        }
    });

    Register({
        "ui_theme",
        "切换 UI 主题",
        "ui_theme [dark|light|classic]",
        [](const std::vector<std::string>& args, std::string& out) {
            if (args.size() < 2) {
                const std::string current = UIManager::GetThemeNameString();
                out = "Current theme: " + (current.empty() ? std::string("<unavailable>") : current) + "\n"
                      "  Options: dark, light, classic";
                return;
            }
            // UI-THEME-1: 唯一入口 UIManager::SetThemeByName → ApplyThemeAndScale。
            const std::string requested = ToLower(args[1]);
            if (!UIManager::IsInitialized()) {
                out = "^3UI manager not initialized; theme not applied^7";
            } else if (UIManager::SetThemeByName(requested)) {
                out = "^2Theme changed to^7 '" + requested + "'";
            } else {
                out = "^1Unknown theme:^7 '" + args[1] + "'. Use dark, light or classic";
            }
        }
    });
    m_RegisteringBuiltins = false;
}

// ============================================================
// 注册 / 注销
// ============================================================

void ConsoleCommandRegistry::Register(const ConsoleCommand& cmd) {
    RegisterBuiltins();

    // ── 智能分类：如果 category 为空，根据命令名前缀自动推断 ──
    ConsoleCommand enriched = cmd;
    if (enriched.category.empty()) {
        const std::string& n = enriched.name;

        // 按前缀自动分类
        if (n.rfind("r_", 0) == 0)             enriched.category = "Render";
        else if (n.rfind("phys_", 0) == 0)      enriched.category = "Physics";
        else if (n.rfind("s_", 0) == 0)         enriched.category = "Audio";
        else if (n.rfind("cl_", 0) == 0)        enriched.category = "Input";
        else if (n.rfind("ui_", 0) == 0)        enriched.category = "UI";
        else if (n.rfind("con_", 0) == 0)       enriched.category = "Console";
        else if (n.rfind("sv_", 0) == 0)        enriched.category = "Server";
        else if (n == "help" || n == "cmdlist" || n == "echo" || n == "version" || n == "credits")
                                                enriched.category = "Info";
        else if (n == "timescale" || n == "pause" || n == "resume" || n == "unpause" || n == "slowmo" || n == "speed")
                                                enriched.category = "Time";
        else if (n == "clear" || n == "set" || n == "get" || n == "bind" || n == "unbind")
                                                enriched.category = "Console";
        else if (n == "play" || n == "stop" || n == "save" || n == "load" || n == "undo" || n == "redo")
                                                enriched.category = "Editor";
        else if (n == "quit" || n == "exit" || n == "exec" || n == "config" || n == "log" || n == "crash" || n == "screenshot")
                                                enriched.category = "System";
        else if (n == "profiler" || n == "memory" || n == "memory_panel")
                                                enriched.category = "Debug";
        else                                    enriched.category = "General";
    }

    if (!m_RegisteringBuiltins) {
        // First external registration: snapshot the pristine builtin
        // set, then preserve whatever this registration displaces (a
        // builtin for the first shadow, or an outer session's callback
        // for nested sessions) so Unregister can restore it in LIFO order.
        if (m_BuiltinSnapshot.empty()) m_BuiltinSnapshot = m_Commands;
        auto snapshotIt = m_BuiltinSnapshot.find(enriched.name);
        if (snapshotIt != m_BuiltinSnapshot.end()) {
            auto current = m_Commands.find(enriched.name);
            ConsoleCommand displaced = (current != m_Commands.end())
                                           ? current->second
                                           : snapshotIt->second;
            m_ShadowedBuiltins[enriched.name].push_back(std::move(displaced));
        }
    }

    m_Commands[enriched.name] = std::move(enriched);
}

void ConsoleCommandRegistry::Unregister(const std::string& name) {
    auto shadowed = m_ShadowedBuiltins.find(name);
    if (shadowed != m_ShadowedBuiltins.end() && !shadowed->second.empty()) {
        m_Commands[name] = std::move(shadowed->second.back());
        shadowed->second.pop_back();
        if (shadowed->second.empty()) m_ShadowedBuiltins.erase(shadowed);
        return;
    }
    // No shadow pending: erasing a present builtin here would break
    // balanced double-unregister (nested sessions); keep builtins.
    if (m_BuiltinSnapshot.count(name)) return;
    m_Commands.erase(name);
}

// ============================================================
// 执行
// ============================================================

bool ConsoleCommandRegistry::Execute(const std::string& input, std::string& output) {
    RegisterBuiltins();

    if (input.empty()) {
        output = "";
        return true;
    }

    // 按空白字符分割参数
    std::vector<std::string> args;
    std::istringstream iss(input);
    std::string token;
    while (iss >> token) {
        args.push_back(token);
    }

    if (args.empty()) {
        output = "";
        return true;
    }

    const std::string& cmdName = args[0];

    auto it = m_Commands.find(cmdName);
    if (it == m_Commands.end()) {
        output = "^1Unknown command:^7 '" + cmdName + "'.\n"
                 "  Type 'help' for available commands or 'cmdlist' for categorized list.";
        return false;
    }

    try {
        it->second.callback(args, output);
    } catch (const std::exception& e) {
        output = "^1Error executing '" + cmdName + "':^7 " + e.what();
        return false;
    }

    return true;
}

// ============================================================
// 查询
// ============================================================

const ConsoleCommand* ConsoleCommandRegistry::Find(const std::string& name) const {
    auto it = m_Commands.find(name);
    if (it != m_Commands.end())
        return &it->second;
    return nullptr;
}

std::vector<std::string> ConsoleCommandRegistry::GetCompletions(const std::string& prefix) const {
    std::vector<std::string> results;
    for (const auto& [name, _] : m_Commands) {
        if (name.size() >= prefix.size() &&
            name.compare(0, prefix.size(), prefix) == 0) {
            results.push_back(name);
        }
    }
    std::sort(results.begin(), results.end());
    return results;
}

bool ConsoleCommandRegistry::ParseKeyName(const std::string& name,
                                          KeyCode* outKey) {
    if (!outKey || name.empty()) return false;
    if (name.size() == 1) {
        const char c = name[0];
        if (c >= 'a' && c <= 'z') {
            *outKey = static_cast<KeyCode>(c - 'a');
            return true;
        }
        if (c >= 'A' && c <= 'Z') {
            *outKey = static_cast<KeyCode>(c - 'A');
            return true;
        }
        if (c >= '0' && c <= '9') {
            *outKey = static_cast<KeyCode>(
                static_cast<int>(KeyCode::Num0) + (c - '0'));
            return true;
        }
        return false;
    }
    struct NamedKey {
        const char* name;
        KeyCode code;
    };
    static const NamedKey kNamedKeys[] = {
        {"escape", KeyCode::Escape},   {"enter", KeyCode::Enter},
        {"tab", KeyCode::Tab},         {"space", KeyCode::Space},
        {"backspace", KeyCode::Backspace},
        {"leftshift", KeyCode::LeftShift},
        {"rightshift", KeyCode::RightShift},
        {"leftctrl", KeyCode::LeftCtrl},
        {"rightctrl", KeyCode::RightCtrl},
        {"leftalt", KeyCode::LeftAlt}, {"rightalt", KeyCode::RightAlt},
        {"up", KeyCode::Up},           {"down", KeyCode::Down},
        {"left", KeyCode::Left},       {"right", KeyCode::Right},
        {"f1", KeyCode::F1},           {"f2", KeyCode::F2},
        {"f3", KeyCode::F3},           {"f4", KeyCode::F4},
        {"f5", KeyCode::F5},           {"f6", KeyCode::F6},
        {"f7", KeyCode::F7},           {"f8", KeyCode::F8},
        {"f9", KeyCode::F9},           {"f10", KeyCode::F10},
        {"f11", KeyCode::F11},         {"f12", KeyCode::F12},
        {"graveaccent", KeyCode::GraveAccent},
        {"minus", KeyCode::Minus},     {"equal", KeyCode::Equal},
        {"leftbracket", KeyCode::LeftBracket},
        {"rightbracket", KeyCode::RightBracket},
        {"semicolon", KeyCode::Semicolon},
        {"apostrophe", KeyCode::Apostrophe},
        {"comma", KeyCode::Comma},     {"period", KeyCode::Period},
        {"slash", KeyCode::Slash},     {"backslash", KeyCode::Backslash},
    };
    const std::string lowered = ToLower(name);
    for (const auto& entry : kNamedKeys) {
        if (lowered == entry.name) {
            *outKey = entry.code;
            return true;
        }
    }
    return false;
}

std::string ConsoleCommandRegistry::KeyName(KeyCode key) {
    const int value = static_cast<int>(key);
    if (value >= static_cast<int>(KeyCode::A) &&
        value <= static_cast<int>(KeyCode::Z))
        return std::string(1, static_cast<char>('A' + value));
    if (value >= static_cast<int>(KeyCode::Num0) &&
        value <= static_cast<int>(KeyCode::Num9))
        return std::string(
            1, static_cast<char>('0' + value - static_cast<int>(KeyCode::Num0)));
    struct NamedKey {
        const char* name;
        KeyCode code;
    };
    static const NamedKey kNamedKeys[] = {
        {"Escape", KeyCode::Escape},   {"Enter", KeyCode::Enter},
        {"Tab", KeyCode::Tab},         {"Space", KeyCode::Space},
        {"Backspace", KeyCode::Backspace},
        {"LeftShift", KeyCode::LeftShift},
        {"RightShift", KeyCode::RightShift},
        {"LeftCtrl", KeyCode::LeftCtrl},
        {"RightCtrl", KeyCode::RightCtrl},
        {"LeftAlt", KeyCode::LeftAlt}, {"RightAlt", KeyCode::RightAlt},
        {"Up", KeyCode::Up},           {"Down", KeyCode::Down},
        {"Left", KeyCode::Left},       {"Right", KeyCode::Right},
        {"F1", KeyCode::F1},           {"F2", KeyCode::F2},
        {"F3", KeyCode::F3},           {"F4", KeyCode::F4},
        {"F5", KeyCode::F5},           {"F6", KeyCode::F6},
        {"F7", KeyCode::F7},           {"F8", KeyCode::F8},
        {"F9", KeyCode::F9},           {"F10", KeyCode::F10},
        {"F11", KeyCode::F11},         {"F12", KeyCode::F12},
        {"GraveAccent", KeyCode::GraveAccent},
        {"Minus", KeyCode::Minus},     {"Equal", KeyCode::Equal},
        {"LeftBracket", KeyCode::LeftBracket},
        {"RightBracket", KeyCode::RightBracket},
        {"Semicolon", KeyCode::Semicolon},
        {"Apostrophe", KeyCode::Apostrophe},
        {"Comma", KeyCode::Comma},     {"Period", KeyCode::Period},
        {"Slash", KeyCode::Slash},     {"Backslash", KeyCode::Backslash},
    };
    for (const auto& entry : kNamedKeys)
        if (key == entry.code) return entry.name;
    return "<key " + std::to_string(value) + ">";
}

void ConsoleCommandRegistry::BindKey(KeyCode key,
                                     const std::string& commandLine) {
    m_KeyBindings[key] = commandLine;
}

bool ConsoleCommandRegistry::UnbindKey(KeyCode key) {
    return m_KeyBindings.erase(key) > 0;
}

bool ConsoleCommandRegistry::FindKeyBinding(
    KeyCode key, std::string* outCommand) const {
    const auto it = m_KeyBindings.find(key);
    if (it == m_KeyBindings.end()) return false;
    if (outCommand) *outCommand = it->second;
    return true;
}

std::vector<std::pair<KeyCode, std::string>>
ConsoleCommandRegistry::GetKeyBindings() const {
    std::vector<std::pair<KeyCode, std::string>> result(
        m_KeyBindings.begin(), m_KeyBindings.end());
    std::sort(result.begin(), result.end(),
              [](const auto& a, const auto& b) {
                  return static_cast<int>(a.first) <
                         static_cast<int>(b.first);
              });
    return result;
}

void ConsoleCommandRegistry::PollKeyBindings() {
    if (m_KeyBindings.empty()) return;
    // Snapshot the keys first: executing a command may itself rebind.
    std::vector<KeyCode> keys;
    keys.reserve(m_KeyBindings.size());
    for (const auto& [key, command] : m_KeyBindings) {
        (void)command;
        keys.push_back(key);
    }
    for (const KeyCode key : keys) {
        const auto it = m_KeyBindings.find(key);
        if (it == m_KeyBindings.end()) continue;
        if (Input::IsKeyPressed(key)) {
            std::string output;
            Execute(it->second, output);
        }
    }
}

void ConsoleCommandRegistry::Clear() {
    m_Commands.clear();
    m_KeyBindings.clear();
    m_BuiltinSnapshot.clear();
    m_ShadowedBuiltins.clear();
    m_RegisteringBuiltins = false;
    m_BuiltinsRegistered = false;
}

} // namespace Engine
