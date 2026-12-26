#include "Engine/Editor/Animation/CurveEditor.h"
#include "Engine/Editor/IconsFontAwesome6.h"
#include "Engine/Core/Log.h"
#include "Engine/Platform/FileDialog.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <cmath>
#include <algorithm>
#include <fstream>
#include <limits>
#include <sstream>
#include <glm/glm.hpp>

namespace Engine {
namespace Animation {

    static ImU32 Col(uint32 r, uint32 g, uint32 b, uint32 a = 255) {
        return IM_COL32(r, g, b, a);
    }

    // ══════════════════════════════════════════════════════════════
    // 数值评估
    // ══════════════════════════════════════════════════════════════
    float AnimTrack::Evaluate(float time) const {
        if (keyframes.empty()) return 0.0f;
        if (!std::isfinite(time)) return 0.0f;
        std::vector<Keyframe> sorted = keyframes;
        std::stable_sort(sorted.begin(), sorted.end(),
                         [](const Keyframe& a, const Keyframe& b) {
                             return a.time < b.time;
                         });
        if (!std::isfinite(sorted.front().time) ||
            !std::isfinite(sorted.front().value) ||
            !std::isfinite(sorted.back().time) ||
            !std::isfinite(sorted.back().value))
            return 0.0f;
        if (time <= sorted.front().time) return sorted.front().value;
        if (time >= sorted.back().time) return sorted.back().value;

        for (size_t i = 0; i + 1 < sorted.size(); ++i) {
            const Keyframe& kf0 = sorted[i];
            const Keyframe& kf1 = sorted[i + 1];
            if (!std::isfinite(kf0.time) || !std::isfinite(kf0.value) ||
                !std::isfinite(kf1.time) || !std::isfinite(kf1.value))
                return 0.0f;
            if (!(time >= kf0.time && time <= kf1.time)) continue;
            const float dt = kf1.time - kf0.time;
            if (dt <= 1e-8f) {
                if (time >= kf1.time) continue;
                return kf0.value;
            }
            if (time >= kf1.time) return kf1.value;
            if (kf0.outMode == Keyframe::TangentMode::Stepped ||
                kf0.outMode == Keyframe::TangentMode::Constant)
                return kf0.value;
            const float t = (time - kf0.time) / dt;
            if (kf0.outMode == Keyframe::TangentMode::Linear ||
                kf1.inMode == Keyframe::TangentMode::Linear)
                return kf0.value + (kf1.value - kf0.value) * t;
            const float m0 = kf0.outTangent * dt;
            const float m1 = kf1.inTangent * dt;
            if (!std::isfinite(m0) || !std::isfinite(m1)) return kf0.value;
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float result =
                (2.0f * t3 - 3.0f * t2 + 1.0f) * kf0.value +
                (t3 - 2.0f * t2 + t) * m0 +
                (-2.0f * t3 + 3.0f * t2) * kf1.value +
                (t3 - t2) * m1;
            return std::isfinite(result) ? result : kf0.value;
        }
        return sorted.back().value;
    }

    CurveEditor::CurveEditor() {
        m_ScaleX = 100.0f; // 1秒 = 100像素
        m_ScaleY = 50.0f;  // 1单位 = 50像素
        m_ScrollX = 0.0f;
        m_ScrollY = 0.0f;
    }

    AnimTrack& CurveEditor::AddTrack(const std::string& name) {
        m_Tracks.emplace_back();
        m_Tracks.back().name = name;
        return m_Tracks.back();
    }

    void CurveEditor::RemoveTrack(int index) {
        if (index >= 0 && index < (int)m_Tracks.size())
            m_Tracks.erase(m_Tracks.begin() + index);
    }

    void CurveEditor::AddEvent(const std::string& name, float time) {
        m_Events.push_back({time, name, "", ""});
    }

    void CurveEditor::RemoveEvent(int index) {
        if (index >= 0 && index < (int)m_Events.size())
            m_Events.erase(m_Events.begin() + index);
    }

    void CurveEditor::CreateDefaultTestData() {
        m_Tracks.clear(); m_Events.clear();
        auto& posX = AddTrack("Position.x");
        posX.color = Col(255, 100, 100);
        posX.keyframes = { {0.0f, 0.0f}, {1.0f, 2.0f}, {2.0f, 0.0f} };
        auto& posY = AddTrack("Position.y");
        posY.color = Col(100, 255, 100);
        posY.keyframes = { {0.0f, 0.0f}, {0.5f, 1.0f}, {1.0f, 0.0f} };
        m_Duration = 2.0f;
    }

    bool CurveEditor::SaveToFile(const std::string& path) const {
        if (path.empty() || !std::isfinite(m_Duration) ||
            m_Duration <= 0.0f || !std::isfinite(m_Playhead))
            return false;
        try {
            nlohmann::json root;
            root["version"] = 1;
            root["duration"] = m_Duration;
            root["playhead"] = m_Playhead;
            nlohmann::json tracks = nlohmann::json::array();
            for (const AnimTrack& track : m_Tracks) {
                if (!std::isfinite(track.minValue) ||
                    !std::isfinite(track.maxValue) ||
                    !std::isfinite(track.color.Value.x) ||
                    !std::isfinite(track.color.Value.y) ||
                    !std::isfinite(track.color.Value.z) ||
                    !std::isfinite(track.color.Value.w))
                    return false;
                nlohmann::json tj;
                tj["name"] = track.name;
                tj["path"] = track.path;
                tj["property"] = track.property;
                tj["minValue"] = track.minValue;
                tj["maxValue"] = track.maxValue;
                tj["expanded"] = track.expanded;
                tj["color"] = {track.color.Value.x, track.color.Value.y,
                               track.color.Value.z, track.color.Value.w};
                nlohmann::json keys = nlohmann::json::array();
                for (const Keyframe& kf : track.keyframes) {
                    if (!std::isfinite(kf.time) ||
                        !std::isfinite(kf.value) ||
                        !std::isfinite(kf.inTangent) ||
                        !std::isfinite(kf.outTangent))
                        return false;
                    nlohmann::json kj;
                    kj["time"] = kf.time;
                    kj["value"] = kf.value;
                    kj["inTangent"] = kf.inTangent;
                    kj["outTangent"] = kf.outTangent;
                    kj["inMode"] = static_cast<int>(kf.inMode);
                    kj["outMode"] = static_cast<int>(kf.outMode);
                    kj["selected"] = kf.selected;
                    keys.push_back(std::move(kj));
                }
                tj["keyframes"] = std::move(keys);
                tracks.push_back(std::move(tj));
            }
            root["tracks"] = std::move(tracks);
            nlohmann::json events = nlohmann::json::array();
            for (const AnimEvent& event : m_Events) {
                if (!std::isfinite(event.time)) return false;
                nlohmann::json ej;
                ej["time"] = event.time;
                ej["name"] = event.name;
                ej["parameter"] = event.parameter;
                events.push_back(std::move(ej));
            }
            root["events"] = std::move(events);
            std::ofstream file(path);
            if (!file.is_open()) return false;
            file << root.dump(2);
            return file.good();
        } catch (const std::exception& e) {
            Log::Warn("[CurveEditor] save failed: {}", e.what());
            return false;
        }
    }

    bool CurveEditor::LoadFromFile(const std::string& path) {
        if (path.empty()) return false;
        try {
            std::ifstream file(path);
            if (!file.is_open()) return false;
            nlohmann::json root;
            file >> root;
            if (!root.is_object()) return false;
            if (root.contains("version") &&
                !root["version"].is_number_integer())
                return false;
            if (!root.contains("duration") ||
                !root["duration"].is_number())
                return false;
            const float duration = root["duration"].get<float>();
            if (!std::isfinite(duration) || duration <= 0.0f) return false;
            float playhead = 0.0f;
            if (root.contains("playhead")) {
                if (!root["playhead"].is_number()) return false;
                playhead = root["playhead"].get<float>();
                if (!std::isfinite(playhead)) return false;
            }

            auto readOptionalString = [](const nlohmann::json& obj,
                                         const char* key,
                                         std::string& out) -> bool {
                const auto it = obj.find(key);
                if (it == obj.end()) return true;
                if (!it->is_string()) return false;
                out = it->get<std::string>();
                return true;
            };
            auto readOptionalFloat = [](const nlohmann::json& obj,
                                        const char* key, float& out) -> bool {
                const auto it = obj.find(key);
                if (it == obj.end()) return true;
                if (!it->is_number()) return false;
                const float value = it->get<float>();
                if (!std::isfinite(value)) return false;
                out = value;
                return true;
            };
            auto readOptionalMode = [](const nlohmann::json& obj,
                                       const char* key,
                                       Keyframe::TangentMode& out) -> bool {
                const auto it = obj.find(key);
                if (it == obj.end()) return true;
                if (!it->is_number_integer()) return false;
                const int value = it->get<int>();
                if (value < 0 || value > 4) return false;
                out = static_cast<Keyframe::TangentMode>(value);
                return true;
            };

            std::vector<AnimTrack> tracks;
            if (root.contains("tracks")) {
                if (!root["tracks"].is_array()) return false;
                for (const auto& tj : root["tracks"]) {
                    if (!tj.is_object()) return false;
                    AnimTrack track;
                    if (!readOptionalString(tj, "name", track.name) ||
                        !readOptionalString(tj, "path", track.path) ||
                        !readOptionalString(tj, "property", track.property))
                        return false;
                    if (!readOptionalFloat(tj, "minValue",
                                           track.minValue) ||
                        !readOptionalFloat(tj, "maxValue",
                                           track.maxValue))
                        return false;
                    const auto expandedIt = tj.find("expanded");
                    if (expandedIt != tj.end()) {
                        if (!expandedIt->is_boolean()) return false;
                        track.expanded = expandedIt->get<bool>();
                    }
                    const auto colorIt = tj.find("color");
                    if (colorIt != tj.end()) {
                        if (!colorIt->is_array() ||
                            colorIt->size() != 4)
                            return false;
                        float c[4] = {};
                        for (int i = 0; i < 4; ++i) {
                            if (!(*colorIt)[i].is_number()) return false;
                            c[i] = (*colorIt)[i].get<float>();
                            if (!std::isfinite(c[i])) return false;
                        }
                        track.color = ImColor(c[0], c[1], c[2], c[3]);
                    }
                    const auto keysIt = tj.find("keyframes");
                    if (keysIt != tj.end()) {
                        if (!keysIt->is_array()) return false;
                        for (const auto& kj : *keysIt) {
                            if (!kj.is_object()) return false;
                            Keyframe kf;
                            if (!readOptionalFloat(kj, "time", kf.time) ||
                                !readOptionalFloat(kj, "value", kf.value) ||
                                !readOptionalFloat(kj, "inTangent",
                                                   kf.inTangent) ||
                                !readOptionalFloat(kj, "outTangent",
                                                   kf.outTangent) ||
                                !readOptionalMode(kj, "inMode", kf.inMode) ||
                                !readOptionalMode(kj, "outMode",
                                                  kf.outMode))
                                return false;
                            const auto selectedIt = kj.find("selected");
                            if (selectedIt != kj.end()) {
                                if (!selectedIt->is_boolean()) return false;
                                kf.selected = selectedIt->get<bool>();
                            }
                            track.keyframes.push_back(std::move(kf));
                        }
                    }
                    tracks.push_back(std::move(track));
                }
            }

            std::vector<AnimEvent> events;
            if (root.contains("events")) {
                if (!root["events"].is_array()) return false;
                for (const auto& ej : root["events"]) {
                    if (!ej.is_object()) return false;
                    AnimEvent event;
                    if (!ej.contains("time") || !ej["time"].is_number())
                        return false;
                    event.time = ej["time"].get<float>();
                    if (!std::isfinite(event.time)) return false;
                    if (!ej.contains("name") || !ej["name"].is_string())
                        return false;
                    event.name = ej["name"].get<std::string>();
                    if (!readOptionalString(ej, "parameter",
                                            event.parameter))
                        return false;
                    events.push_back(std::move(event));
                }
            }

            m_Duration = duration;
            m_Playhead = playhead;
            m_Tracks = std::move(tracks);
            m_Events = std::move(events);
            m_SelectedTrack = -1;
            m_SelectedKeyframe = -1;
            m_DraggingPlayhead = false;
            m_DraggingKeyframe = false;
            return true;
        } catch (const std::exception& e) {
            Log::Warn("[CurveEditor] load failed: {}", e.what());
            return false;
        }
    }

    // ══════════════════════════════════════════════════════════════
    // 工业级坐标映射
    // ══════════════════════════════════════════════════════════════
    float CurveEditor::TimeToScreen(float time, float startX) const { 
        return startX + (time * m_ScaleX) - m_ScrollX; 
    }
    float CurveEditor::ScreenToTime(float screenX, float startX) const { 
        return (screenX - startX + m_ScrollX) / m_ScaleX; 
    }
    float CurveEditor::ValueToScreen(float value, float centerY) const { 
        return centerY - (value * m_ScaleY) + m_ScrollY; 
    }
    float CurveEditor::ScreenToValue(float screenY, float centerY) const { 
        return (centerY - screenY + m_ScrollY) / m_ScaleY; 
    }

    // ══════════════════════════════════════════════════════════════
    // OnImGui 主渲染
    // ══════════════════════════════════════════════════════════════
    void CurveEditor::OnImGui() {
        ImGui::Begin(m_Title.c_str());

        DrawToolbar();

        ImVec2 avail = ImGui::GetContentRegionAvail();
        float topHeight = avail.y * 0.35f;
        float bottomHeight = avail.y - topHeight - 8.0f; // 留出 splitter 空间

        // ── 顶部：DopeSheet (关键帧概览) ──
        if (ImGui::BeginChild("##DopeSheet", ImVec2(avail.x, topHeight), true)) {
            DrawDopeSheet();
        }
        ImGui::EndChild();

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 4));
        ImGui::Separator();
        ImGui::PopStyleVar();

        // ── 底部：CurveArea (曲线图) ──
        if (ImGui::BeginChild("##CurveArea", ImVec2(avail.x, bottomHeight), true)) {
            DrawCurveArea();
        }
        ImGui::EndChild();

        ImGui::End();
    }

    void CurveEditor::DrawToolbar() {
        if (ImGui::Button(ICON_FA_PLUS " Track")) AddTrack("NewTrack");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_CIRCLE " Event")) AddEvent("NewEvent", m_Playhead);
        ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
        if (ImGui::Button(ICON_FA_SYNC " Auto Tangents")) {
            for (auto& track : m_Tracks)
                for (auto& kf : track.keyframes) { kf.inMode = Keyframe::TangentMode::Auto; kf.outMode = Keyframe::TangentMode::Auto; }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FLOPPY_DISK " Save")) {
            const std::string path = FileDialog::SaveFile(
                "Curve Editor JSON (*.json)\0*.json\0", "curve.json");
            if (!path.empty() && !SaveToFile(path))
                Log::Warn("[CurveEditor] save failed: {}", path);
        }
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_FOLDER_OPEN " Load")) {
            const std::string path = FileDialog::OpenFile(
                "Curve Editor JSON (*.json)\0*.json\0");
            if (!path.empty() && !LoadFromFile(path))
                Log::Warn("[CurveEditor] load failed: {}", path);
        }
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f), "Time: %.2fs", m_Playhead);
    }

    // ══════════════════════════════════════════════════════════════
    // DopeSheet (关键帧概览)
    // ══════════════════════════════════════════════════════════════
    void CurveEditor::DrawDopeSheet() {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        ImVec2 winPos = ImGui::GetWindowPos();
        ImVec2 winSize = ImGui::GetWindowSize();

        float headerH = 24.0f;
        float trackH = 22.0f;
        float labelW = 150.0f;
        float startX = winPos.x + labelW;

        // 1. 处理缩放与平移
        if (ImGui::IsWindowHovered()) {
            if (ImGui::GetIO().MouseWheel != 0.0f) {
                float mouseTime = ScreenToTime(ImGui::GetMousePos().x, startX);
                m_ScaleX = std::clamp(m_ScaleX + ImGui::GetIO().MouseWheel * 10.0f, 10.0f, 1000.0f);
                m_ScrollX = (mouseTime * m_ScaleX) - (ImGui::GetMousePos().x - startX); // 保持鼠标所指时间不变
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                m_ScrollX -= ImGui::GetIO().MouseDelta.x;
            }
        }

        // 2. 绘制时间尺
        drawList->AddRectFilled(winPos, ImVec2(winPos.x + winSize.x, winPos.y + headerH), Col(40, 42, 48));
        drawList->AddLine(ImVec2(startX, winPos.y), ImVec2(startX, winPos.y + winSize.y), Col(80, 80, 80));

        DrawTimeline();
        DrawEventMarkers();

        // 3. 绘制轨道
        ImGui::SetCursorPos(ImVec2(0, headerH));
        for (int i = 0; i < (int)m_Tracks.size(); ++i) {
            auto& track = m_Tracks[i];
            float y = ImGui::GetCursorScreenPos().y;

            // 轨道背景
            bool isSelected = (m_SelectedTrack == i);
            drawList->AddRectFilled(ImVec2(winPos.x, y), ImVec2(winPos.x + labelW, y + trackH), isSelected ? Col(60, 80, 120) : Col(30, 30, 35));
            drawList->AddText(ImVec2(winPos.x + 8, y + 4), track.color, track.name.c_str());
            drawList->AddLine(ImVec2(winPos.x, y + trackH), ImVec2(winPos.x + winSize.x, y + trackH), Col(50, 50, 50));

            // 关键帧
            for (auto& kf : track.keyframes) {
                float px = TimeToScreen(kf.time, startX);
                if (px < startX) continue;
                ImVec2 kp(px, y + trackH * 0.5f);
                drawList->AddTriangleFilled(ImVec2(kp.x, kp.y - 5), ImVec2(kp.x - 4, kp.y + 3), ImVec2(kp.x + 4, kp.y + 3),
                                            kf.selected ? Col(255, 200, 50) : Col(200, 200, 200));
            }

            // 选中轨道交互
            ImGui::InvisibleButton(("##trk" + std::to_string(i)).c_str(), ImVec2(winSize.x, trackH));
            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) m_SelectedTrack = i;
        }

        // 4. 播放头
        float playPx = TimeToScreen(m_Playhead, startX);
        if (playPx >= startX) {
            drawList->AddLine(ImVec2(playPx, winPos.y), ImVec2(playPx, winPos.y + winSize.y), Col(255, 50, 50), 2.0f);
            drawList->AddTriangleFilled(ImVec2(playPx - 6, winPos.y), ImVec2(playPx + 6, winPos.y), ImVec2(playPx, winPos.y + 8), Col(255, 50, 50));
        }

        // 拖动播放头
        ImGui::SetCursorPos(ImVec2(labelW, 0));
        ImGui::InvisibleButton("##HeaderInteract", ImVec2(winSize.x - labelW, headerH));
        if (ImGui::IsItemActive()) {
            m_Playhead = std::clamp(ScreenToTime(ImGui::GetMousePos().x, startX), 0.0f, m_Duration);
        }
    }

    // ══════════════════════════════════════════════════════════════
    // CurveArea (真实曲线编辑器)
    // ══════════════════════════════════════════════════════════════
    void CurveEditor::DrawCurveArea() {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        ImVec2 winPos = ImGui::GetWindowPos();
        ImVec2 winSize = ImGui::GetWindowSize();
        
        float labelW = 150.0f;
        float startX = winPos.x + labelW;
        float centerY = winPos.y + winSize.y * 0.5f;

        drawList->AddRectFilled(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y), Col(20, 20, 25));
        drawList->AddLine(ImVec2(winPos.x, centerY + m_ScrollY), ImVec2(winPos.x + winSize.x, centerY + m_ScrollY), Col(100, 100, 100)); // Zero Line
        DrawTimeline();

        // 缩放平移交互
        if (ImGui::IsWindowHovered()) {
            if (ImGui::GetIO().MouseWheel != 0.0f && ImGui::GetIO().KeyCtrl) {
                m_ScaleY = std::clamp(m_ScaleY + ImGui::GetIO().MouseWheel * 5.0f, 5.0f, 500.0f);
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                m_ScrollY += ImGui::GetIO().MouseDelta.y;
            }
        }

        if (m_SelectedTrack < 0 || m_SelectedTrack >= (int)m_Tracks.size()) {
            DrawEventMarkers();
            drawList->AddText(ImVec2(winPos.x + winSize.x/2 - 50, centerY), Col(150, 150, 150), "Select a track to edit curves.");
            return;
        }

        auto& track = m_Tracks[m_SelectedTrack];

        // 绘制曲线与关键帧
        for (size_t i = 0; i < track.keyframes.size(); ++i) {
            auto& kf = track.keyframes[i];
            if (!std::isfinite(kf.time) || !std::isfinite(kf.value))
                continue;
            ImVec2 p0(TimeToScreen(kf.time, startX),
                      ValueToScreen(kf.value, centerY));
            if (i + 1 < track.keyframes.size()) {
                const auto& nextKf = track.keyframes[i + 1];
                if (std::isfinite(nextKf.time) &&
                    std::isfinite(nextKf.value))
                    DrawBezierCurve(drawList, kf, nextKf, startX, centerY,
                                    static_cast<ImU32>(track.color), 2.0f);
            }
            drawList->AddCircleFilled(p0, kf.selected ? 5.0f : 4.0f,
                                      kf.selected ? Col(255, 255, 0)
                                                  : Col(255, 255, 255));
        }
        DrawKeyframeHandles();
        DrawEventMarkers();

        // 关键帧框选与拖动逻辑
        ImGui::SetCursorPos(ImVec2(labelW, 0));
        ImGui::InvisibleButton("##CurveInteract", ImVec2(winSize.x - labelW, winSize.y));
        bool isHovered = ImGui::IsItemHovered();
        bool isActive = ImGui::IsItemActive();

        if (isHovered && ImGui::IsMouseClicked(0)) {
            ImVec2 mouse = ImGui::GetMousePos();
            m_SelectedKeyframe = -1;
            for (size_t i = 0; i < track.keyframes.size(); ++i) {
                ImVec2 kp(TimeToScreen(track.keyframes[i].time, startX), ValueToScreen(track.keyframes[i].value, centerY));
                float dx = mouse.x - kp.x, dy = mouse.y - kp.y;
                if (std::sqrt(dx*dx + dy*dy) < 8.0f) {
                    m_SelectedKeyframe = i;
                    for(auto& k : track.keyframes) k.selected = false;
                    track.keyframes[i].selected = true;
                    break;
                }
            }
        }

        if (isActive && ImGui::IsMouseDragging(0) && m_SelectedKeyframe >= 0) {
            float newTime = ScreenToTime(ImGui::GetMousePos().x, startX);
            float newVal = ScreenToValue(ImGui::GetMousePos().y, centerY);
            track.keyframes[m_SelectedKeyframe].time = std::clamp(newTime, 0.0f, m_Duration);
            track.keyframes[m_SelectedKeyframe].value = newVal;
        }

        // 播放头
        float playPx = TimeToScreen(m_Playhead, startX);
        if (playPx >= startX) drawList->AddLine(ImVec2(playPx, winPos.y), ImVec2(playPx, winPos.y + winSize.y), Col(255, 50, 50), 1.0f);
    }

    void CurveEditor::DrawTimeline() {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        if (winSize.x <= 0.0f || winSize.y <= 0.0f) return;
        if (!std::isfinite(m_ScaleX) || m_ScaleX <= 0.0f ||
            !std::isfinite(m_Duration) || m_Duration <= 0.0f)
            return;
        const float labelW = 150.0f;
        const float startX = winPos.x + labelW;
        const float headerH = 20.0f;
        drawList->AddRectFilled(
            winPos, ImVec2(winPos.x + winSize.x, winPos.y + headerH),
            Col(36, 38, 44));
        drawList->AddLine(ImVec2(startX, winPos.y),
                          ImVec2(startX, winPos.y + winSize.y),
                          Col(80, 80, 80));
        const float steps[] = {0.05f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f};
        float step = 10.0f;
        for (float candidate : steps) {
            step = candidate;
            if (candidate * m_ScaleX >= 60.0f) break;
        }
        int ticks = 0;
        for (float t = 0.0f; t <= m_Duration + step * 0.5f && ticks < 5000;
             t += step, ++ticks) {
            const float px = TimeToScreen(t, startX);
            if (px < startX - 0.5f || px > winPos.x + winSize.x) continue;
            drawList->AddLine(ImVec2(px, winPos.y + headerH),
                              ImVec2(px, winPos.y + winSize.y),
                              Col(60, 60, 60, 90));
            char buffer[24];
            snprintf(buffer, sizeof(buffer), "%.2f", t);
            drawList->AddText(ImVec2(px + 3.0f, winPos.y + 2.0f),
                              Col(200, 200, 200), buffer);
        }
    }

    void CurveEditor::DrawEventMarkers() {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        if (winSize.x <= 0.0f || winSize.y <= 0.0f) return;
        const float startX = winPos.x + 150.0f;
        for (const AnimEvent& event : m_Events) {
            if (!std::isfinite(event.time)) continue;
            const float px = TimeToScreen(event.time, startX);
            if (px < startX || px > winPos.x + winSize.x) continue;
            drawList->AddLine(ImVec2(px, winPos.y + 18.0f),
                              ImVec2(px, winPos.y + winSize.y),
                              Col(255, 190, 60, 170), 1.5f);
            const float markerY = winPos.y + 22.5f;
            const ImVec2 diamond[4] = {
                ImVec2(px, markerY - 5.0f), ImVec2(px + 5.0f, markerY),
                ImVec2(px, markerY + 5.0f), ImVec2(px - 5.0f, markerY)};
            drawList->AddConvexPolyFilled(diamond, 4, Col(255, 190, 60, 230));
            if (!event.name.empty())
                drawList->AddText(ImVec2(px + 7.0f, winPos.y + 18.0f),
                                  Col(255, 225, 140), event.name.c_str());
        }
    }

    void CurveEditor::DrawKeyframeHandles() {
        if (m_SelectedTrack < 0 ||
            m_SelectedTrack >= static_cast<int>(m_Tracks.size()))
            return;
        AnimTrack& track = m_Tracks[m_SelectedTrack];
        if (m_SelectedKeyframe < 0 ||
            m_SelectedKeyframe >= static_cast<int>(track.keyframes.size()))
            return;
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        const float startX = winPos.x + 150.0f;
        const float centerY = winPos.y + winSize.y * 0.5f;
        auto drawHandle = [&](const Keyframe& a, const Keyframe& b,
                              bool drawOut, bool drawIn) {
            const float dt = b.time - a.time;
            if (!std::isfinite(dt) || dt <= 1e-6f) return;
            if (!std::isfinite(a.value) || !std::isfinite(b.value)) return;
            const ImVec2 p0(TimeToScreen(a.time, startX),
                            ValueToScreen(a.value, centerY));
            const ImVec2 p3(TimeToScreen(b.time, startX),
                            ValueToScreen(b.value, centerY));
            const float dx = dt * m_ScaleX / 3.0f;
            const ImVec2 c1(p0.x + dx,
                            p0.y - (a.outTangent * dt / 3.0f) * m_ScaleY);
            const ImVec2 c2(p3.x - dx,
                            p3.y - (b.inTangent * dt / 3.0f) * m_ScaleY);
            if (drawOut && std::isfinite(c1.x) && std::isfinite(c1.y)) {
                drawList->AddLine(p0, c1, Col(255, 220, 120, 220), 1.2f);
                drawList->AddRectFilled(ImVec2(c1.x - 3.0f, c1.y - 3.0f),
                                        ImVec2(c1.x + 3.0f, c1.y + 3.0f),
                                        Col(255, 220, 120));
            }
            if (drawIn && std::isfinite(c2.x) && std::isfinite(c2.y)) {
                drawList->AddLine(p3, c2, Col(255, 220, 120, 220), 1.2f);
                drawList->AddRectFilled(ImVec2(c2.x - 3.0f, c2.y - 3.0f),
                                        ImVec2(c2.x + 3.0f, c2.y + 3.0f),
                                        Col(255, 220, 120));
            }
        };
        const int index = m_SelectedKeyframe;
        if (index > 0)
            drawHandle(track.keyframes[index - 1], track.keyframes[index],
                       false, true);
        if (index + 1 < static_cast<int>(track.keyframes.size()))
            drawHandle(track.keyframes[index], track.keyframes[index + 1],
                       true, false);
    }

    void CurveEditor::DrawBezierCurve(ImDrawList* drawList,
                                      const Keyframe& kf1,
                                      const Keyframe& kf2, float startX,
                                      float centerY, ImU32 color,
                                      float thickness) const {
        if (!drawList) return;
        const ImVec2 p0(TimeToScreen(kf1.time, startX),
                        ValueToScreen(kf1.value, centerY));
        const ImVec2 p3(TimeToScreen(kf2.time, startX),
                        ValueToScreen(kf2.value, centerY));
        if (!std::isfinite(p0.x) || !std::isfinite(p0.y) ||
            !std::isfinite(p3.x) || !std::isfinite(p3.y))
            return;
        if (kf1.outMode == Keyframe::TangentMode::Stepped ||
            kf1.outMode == Keyframe::TangentMode::Constant) {
            const ImVec2 corner(p3.x, p0.y);
            drawList->AddLine(p0, corner, color, thickness);
            drawList->AddLine(corner, p3, color, thickness);
            return;
        }
        if (kf1.outMode == Keyframe::TangentMode::Linear ||
            kf2.inMode == Keyframe::TangentMode::Linear) {
            drawList->AddLine(p0, p3, color, thickness);
            return;
        }
        const float dt = kf2.time - kf1.time;
        if (!std::isfinite(dt) || dt <= 1e-6f) {
            drawList->AddLine(p0, p3, color, thickness);
            return;
        }
        const float dx = dt * m_ScaleX / 3.0f;
        const ImVec2 c1(p0.x + dx,
                        p0.y - (kf1.outTangent * dt / 3.0f) * m_ScaleY);
        const ImVec2 c2(p3.x - dx,
                        p3.y - (kf2.inTangent * dt / 3.0f) * m_ScaleY);
        if (!std::isfinite(c1.x) || !std::isfinite(c1.y) ||
            !std::isfinite(c2.x) || !std::isfinite(c2.y)) {
            drawList->AddLine(p0, p3, color, thickness);
            return;
        }
        drawList->AddBezierCubic(p0, c1, c2, p3, color, thickness);
    }

}} // namespace Engine::Animation
