#include "Engine/InspectorPanel.h"
#include <nlohmann/json.hpp>
#include "Engine/UiHelpers.h"
#include "Engine/Editor/UndoSystem.h"
#include "Engine/Editor/EditorInspectorTools.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/Component.h"
#include "Engine/Core/GameObject/SpriteComponent.h"
#include "Engine/Core/GameObject/TransformComponent.h"
#include "Engine/Core/GameObject/MeshRendererComponent.h"
#include "Engine/Core/Physics/PhysicsComponent.h"
#include "Engine/Core/Log.h"
#include "Engine/Editor/Reflect.h"
#include "Engine/Editor/IconsFontAwesome6.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <cstring>
#include <algorithm>
#include <sstream>
#include <vector>
#include <functional>

namespace Engine {

    // ── 全局延迟操作队列：解决遍历时删除组件导致的迭代器失效崩溃 ──
    static std::vector<std::function<void()>> s_DeferredActions;

    // ============================================================
    // UI 辅助函数 (绝对稳定的排版)
    // ============================================================
    namespace UI {

        bool BeginPropertyGrid(const char* id) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 4));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
            // 保持右侧控件列占满剩余空间
            return ImGui::BeginTable(id, 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp);
        }

        void EndPropertyGrid() {
            ImGui::EndTable();
            ImGui::PopStyleVar(2);
        }

        void DrawLabel(const char* label) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            ImGui::TableSetColumnIndex(1);
            // 修复栈泄露：使用 SetNextItemWidth 代替 PushItemWidth
            ImGui::SetNextItemWidth(-FLT_MIN); 
        }

        bool DrawVec3Control(const char* label, Vec3& values, float resetValue = 0.0f) {
            bool changed = false;
            ImGuiIO& io = ImGui::GetIO();
            auto boldFont = io.Fonts->Fonts[0]; // 假定索引 0 是粗体或基础字体

            DrawLabel(label);

            // 【核心修复】：利用传入的 label 作为 ID 作用域，隔离 Position/Rotation/Scale 的 X,Y,Z 控件！
            ImGui::PushID(label);

            ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

            float lineHeight = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2.0f;
            ImVec2 buttonSize = { lineHeight + 3.0f, lineHeight };
            
            // 计算等比三等分的输入框宽度
            float totalWidth = ImGui::GetContentRegionAvail().x;
            float inputWidth = (totalWidth - buttonSize.x * 3.0f - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;

            auto DrawSingleAxis = [&](const char* id, const char* btnLabel, float& val, ImVec4 btnCol, ImVec4 btnHover, ImVec4 btnActive) {
                ImGui::PushStyleColor(ImGuiCol_Button, btnCol);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, btnHover);
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, btnActive);
                ImGui::PushFont(boldFont);
                if (ImGui::Button(btnLabel, buttonSize)) { val = resetValue; changed = true; }
                ImGui::PopFont();
                ImGui::PopStyleColor(3);

                ImGui::SameLine();
                ImGui::SetNextItemWidth(inputWidth);
                if (ImGui::DragFloat(id, &val, 0.1f, 0.0f, 0.0f, "%.2f")) changed = true;
            };

            DrawSingleAxis("##X", "X", values.x, ImVec4(0.8f, 0.1f, 0.15f, 1.0f), ImVec4(0.9f, 0.2f, 0.2f, 1.0f), ImVec4(0.8f, 0.1f, 0.15f, 1.0f));
            ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x);
            DrawSingleAxis("##Y", "Y", values.y, ImVec4(0.2f, 0.7f, 0.2f, 1.0f), ImVec4(0.3f, 0.8f, 0.3f, 1.0f), ImVec4(0.2f, 0.7f, 0.2f, 1.0f));
            ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x);
            DrawSingleAxis("##Z", "Z", values.z, ImVec4(0.1f, 0.25f, 0.8f, 1.0f), ImVec4(0.2f, 0.35f, 0.9f, 1.0f), ImVec4(0.1f, 0.25f, 0.8f, 1.0f));

            ImGui::PopStyleVar();
            
            // 记得弹出 ID 作用域
            ImGui::PopID();

            return changed;
        }

        // ── 工业级组件折叠头 ──
        bool DrawComponentHeader(const char* title, bool* enabled, bool* removeComponent, std::function<void()> customMenu = nullptr, bool readOnly = false) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 4));
            float lineHeight = ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y * 2.0f;
            
            // PushID 防止同名组件碰撞
            ImGui::PushID(title);

            if (enabled && !(*enabled)) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 1.0f));
            
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed |
                                       ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowOverlap |
                                       ImGuiTreeNodeFlags_FramePadding;

            bool open = ImGui::TreeNodeEx("##header", flags, "%s", title);
            
            if (enabled && !(*enabled)) ImGui::PopStyleColor();

            // 动态对齐右侧按钮，防偏移
            float windowWidth = ImGui::GetWindowWidth();
            
            if (enabled) {
                ImGui::SameLine(windowWidth - lineHeight * 2.5f - 10.0f);
                ImGui::BeginDisabled(readOnly);
                ImGui::Checkbox("##enabled", enabled);
                ImGui::EndDisabled();
            }

            ImGui::SameLine(windowWidth - lineHeight - 8.0f);
            if (ImGui::Button(ICON_FA_GEAR, ImVec2(lineHeight, lineHeight))) {
                ImGui::OpenPopup("ComponentSettings");
            }

            bool remove = false;
            if (ImGui::BeginPopup("ComponentSettings")) {
                ImGui::BeginDisabled(readOnly);
                if (removeComponent && ImGui::MenuItem(ICON_FA_TRASH " Remove Component")) {
                    remove = true;
                }
                if (customMenu) customMenu();
                ImGui::EndDisabled();
                ImGui::EndPopup();
            }
            if (removeComponent) *removeComponent = remove;

            ImGui::PopID();
            ImGui::PopStyleVar();
            return open;
        }
    }

    // ============================================================
    // 内置组件绘制器
    // ============================================================
    namespace {

        void DrawTransformWidget(GameObject* obj, const DrawContext& ctx) {
            if (!UI::DrawComponentHeader(ICON_FA_ARROWS " Transform", nullptr, nullptr)) return;

            auto& transform = obj->GetTransform();
            Vec3 pos   = transform.GetPosition();
            Vec3 rot   = transform.GetRotation();
            Vec3 scale = transform.GetScale();

            // 多选编辑：主目标之外的值参与"混合"判定，标签后追加标记
            //（Unity/Unreal 的 mixed value 语义）。
            auto FieldLabel = [&](const char* label,
                                  TransformEditField field,
                                  const Vec3& primaryValue) {
                if (!ctx.isMultiSelect) return std::string(label);
                std::vector<Vec3> samples;
                samples.reserve(ctx.multiTargets.size());
                for (GameObject* target : ctx.multiTargets) {
                    if (!target) continue;
                    const auto& xf = target->GetTransform();
                    switch (field) {
                        case TransformEditField::Position:
                            samples.push_back(xf.GetPosition());
                            break;
                        case TransformEditField::Rotation:
                            samples.push_back(xf.GetRotation());
                            break;
                        case TransformEditField::Scale:
                            samples.push_back(xf.GetScale());
                            break;
                    }
                }
                (void)primaryValue;
                if (!IsMixedInspectorVec3(samples)) return std::string(label);
                return std::string(label) + " *";
            };

            auto ApplyField = [&](TransformEditField field, const Vec3& before,
                                  Vec3& after) {
                if (field == TransformEditField::Position)
                    transform.SetPosition(after);
                else if (field == TransformEditField::Rotation)
                    transform.SetRotation(after);
                else
                    transform.SetScale(after);

                ctx.recordUndo();
                if (ctx.onTransformEdited)
                    ctx.onTransformEdited(field, before, after);
                if (ctx.notifyModified) {
                    switch (field) {
                        case TransformEditField::Position:
                            ctx.notifyModified("Position");
                            break;
                        case TransformEditField::Rotation:
                            ctx.notifyModified("Rotation");
                            break;
                        case TransformEditField::Scale:
                            ctx.notifyModified("Scale");
                            break;
                    }
                }
            };

            if (UI::BeginPropertyGrid("TransformGrid")) {
                ImGui::BeginDisabled(ctx.isReadOnly);
                {
                    const Vec3 before = pos;
                    if (UI::DrawVec3Control(
                            FieldLabel("Position", TransformEditField::Position, pos)
                                .c_str(),
                            pos)) {
                        ApplyField(TransformEditField::Position, before, pos);
                    }
                }
                {
                    const Vec3 before = rot;
                    if (UI::DrawVec3Control(
                            FieldLabel("Rotation", TransformEditField::Rotation, rot)
                                .c_str(),
                            rot)) {
                        ApplyField(TransformEditField::Rotation, before, rot);
                    }
                }
                {
                    const Vec3 before = scale;
                    if (UI::DrawVec3Control(
                            FieldLabel("Scale", TransformEditField::Scale, scale)
                                .c_str(),
                            scale, 1.0f)) {
                        ApplyField(TransformEditField::Scale, before, scale);
                    }
                }
                ImGui::EndDisabled();
                UI::EndPropertyGrid();
            }
            ImGui::TreePop(); // TreeNodeEx 展开时必须 Pop
        }

        void DrawMeshRendererWidget(GameObject* obj, const DrawContext& ctx) {
            auto* mr = obj->GetComponent<MeshRendererComponent>();
            if (!mr) return;

            bool enabled = mr->IsEnabled();
            bool remove = false;
            
            bool open = UI::DrawComponentHeader(ICON_FA_CUBES " Mesh Renderer", &enabled, &remove, nullptr, ctx.isReadOnly);
            
            // 无论组件头是否展开，均需处理启用/禁用和删除逻辑
            if (!ctx.isReadOnly) {
                if (enabled != mr->IsEnabled()) {
                    mr->SetEnabled(enabled);
                    if (ctx.notifyModified) ctx.notifyModified("MeshRenderer.Enabled");
                }
                if (remove) {
                    s_DeferredActions.push_back([obj]() { obj->RemoveComponent<MeshRendererComponent>(); });
                    if (ctx.notifyModified) ctx.notifyModified("MeshRenderer.Removed");
                }
            }

            if (open) {
                if (UI::BeginPropertyGrid("MeshRendererGrid")) {
                    ImGui::BeginDisabled(ctx.isReadOnly);
                    UI::DrawLabel("Mesh");
                    std::string meshName = mr->TargetMesh ? "Mesh Selected" : "None";
                    ImGui::Button(meshName.c_str(), ImVec2(-1, 0));
                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
                            ctx.recordUndo(); // 处理拖入逻辑
                        }
                        ImGui::EndDragDropTarget();
                    }

                    UI::DrawLabel("Material");
                    std::string matName = mr->TargetMaterial ? "Material Selected" : "None";
                    ImGui::Button(matName.c_str(), ImVec2(-1, 0));

                    if (mr->TargetMaterial) {
                        UI::DrawLabel("Base Color");
                        // 修复指针转换警告，直接取地址
                        float* bc = &mr->TargetMaterial->BaseColor[0];
                        if (ImGui::ColorEdit4("##BaseColor", bc, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar)) {
                            ctx.recordUndo();
                            if (ctx.notifyModified) ctx.notifyModified("MeshRenderer.BaseColor");
                        }
                    }
                    ImGui::EndDisabled();

                    UI::EndPropertyGrid();
                }
                ImGui::TreePop();
            }
        }

        void DrawPhysicsWidget(GameObject* obj, const DrawContext& ctx) {
            auto* physics = obj->GetComponent<PhysicsComponent>();
            if (!physics) return;

            bool enabled = physics->IsEnabled();
            bool remove = false;
            
            bool open = UI::DrawComponentHeader(ICON_FA_BOWLING_BALL " Physics 2D", &enabled, &remove, [&]() {
                if (ImGui::MenuItem("Reset Body Velocity")) {
                    if (physics->GetBody()) physics->GetBody()->SetLinearVelocity({0, 0});
                    if (ctx.notifyModified) ctx.notifyModified("Physics2D.Velocity");
                }
            }, ctx.isReadOnly);

            if (!ctx.isReadOnly) {
                if (enabled != physics->IsEnabled()) {
                    physics->SetEnabled(enabled);
                    if (ctx.notifyModified) ctx.notifyModified("Physics2D.Enabled");
                }
                if (remove) {
                    s_DeferredActions.push_back([obj]() { obj->RemoveComponent<PhysicsComponent>(); });
                    if (ctx.notifyModified) ctx.notifyModified("Physics2D.Removed");
                }
            }

            if (open) {
                if (UI::BeginPropertyGrid("PhysicsGrid")) {
                    ImGui::BeginDisabled(ctx.isReadOnly);
                    auto* body = physics->GetBody();
                    
                    UI::DrawLabel("Body State");
                    ImGui::TextDisabled(body ? "Active" : "Uninitialized");

                    if (body) {
                        UI::DrawLabel("Body Type");
                        int type = static_cast<int>(body->GetType());
                        const char* typeNames[] = { "Static", "Kinematic", "Dynamic" };
                        if (ImGui::Combo("##BodyType", &type, typeNames, 3)) {
                            // 修复（GP1-DX 审计 P1-b）：原实现只改 UI 状态未落盘，
                            // 下一帧被 GetType() 弹回
                            body->SetType(static_cast<BodyType>(type));
                            ctx.recordUndo();
                            if (ctx.notifyModified) ctx.notifyModified("Physics2D.BodyType");
                        }

                        UI::DrawLabel("Linear Damping");
                        float linDamp = body->GetLinearDamping();
                        if (ImGui::DragFloat("##LinDamp", &linDamp, 0.01f, 0.0f, 10.0f)) {
                            body->SetLinearDamping(linDamp);
                            ctx.recordUndo();
                            if (ctx.notifyModified) ctx.notifyModified("Physics2D.LinearDamping");
                        }

                        UI::DrawLabel("Angular Damping");
                        float angDamp = body->GetAngularDamping();
                        if (ImGui::DragFloat("##AngDamp", &angDamp, 0.01f, 0.0f, 10.0f)) {
                            body->SetAngularDamping(angDamp);
                            ctx.recordUndo();
                            if (ctx.notifyModified) ctx.notifyModified("Physics2D.AngularDamping");
                        }
                    }
                    ImGui::EndDisabled();
                    UI::EndPropertyGrid();
                }
                ImGui::TreePop();
            }
        }

    } // anonymous namespace

    // ============================================================
    // InspectorPanel 实现
    // ============================================================

    InspectorPanel::InspectorPanel() = default;

    void InspectorPanel::SetTarget(GameObject* target) {
        if (m_Locked) return;
        m_Target = target;
        m_MultiTargets.clear();
    }

    void InspectorPanel::SetMultiTarget(const std::vector<GameObject*>& targets) {
        if (m_Locked) return;
        m_MultiTargets = SanitizeInspectorMultiTargets(targets);
        if (!m_MultiTargets.empty())
            m_Target = m_MultiTargets.front();
    }

    void InspectorPanel::ClearMultiTarget() {
        if (m_Locked) return;
        m_MultiTargets.clear();
    }

    namespace {
        const char* TransformFieldName(TransformEditField field) {
            switch (field) {
                case TransformEditField::Position: return "Position";
                case TransformEditField::Rotation: return "Rotation";
                case TransformEditField::Scale:    return "Scale";
            }
            return "Transform";
        }

        // 快照键必须与 ApplyObjectSnapshot 的约定一致（小写字面量），
        // 否则撤销/重做会静默跳过该字段。
        const char* TransformFieldSnapshotKey(TransformEditField field) {
            switch (field) {
                case TransformEditField::Position: return "position";
                case TransformEditField::Rotation: return "rotation";
                case TransformEditField::Scale:    return "scale";
            }
            return "";
        }

        Vec3 ReadTransformField(const TransformComponent& xf,
                                TransformEditField field) {
            switch (field) {
                case TransformEditField::Position: return xf.GetPosition();
                case TransformEditField::Rotation: return xf.GetRotation();
                case TransformEditField::Scale:    return xf.GetScale();
            }
            return Vec3(0, 0, 0);
        }

        void WriteTransformField(TransformComponent& xf,
                                 TransformEditField field, const Vec3& value) {
            switch (field) {
                case TransformEditField::Position: xf.SetPosition(value); break;
                case TransformEditField::Rotation: xf.SetRotation(value); break;
                case TransformEditField::Scale:    xf.SetScale(value); break;
            }
        }
    } // anonymous namespace

    int InspectorPanel::ApplyMultiTransformDelta(TransformEditField field,
                                                 GameObject* primary,
                                                 const Vec3& before,
                                                 const Vec3& after) {
        if (m_Locked || !primary) return 0;
        if (m_MultiTargets.size() < 2) return 0;
        if (std::find(m_MultiTargets.begin(), m_MultiTargets.end(), primary) ==
            m_MultiTargets.end()) {
            return 0;
        }

        int changed = 0;
        for (GameObject* target : m_MultiTargets) {
            if (!target || target == primary) continue;

            auto& xf = target->GetTransform();
            Vec3 value = ReadTransformField(xf, field);
            const Vec3 previous = value;
            if (!ApplyInspectorTransformDelta(before, after, value)) continue;
            if (value.x == previous.x && value.y == previous.y &&
                value.z == previous.z) {
                continue;
            }

            WriteTransformField(xf, field, value);

            nlohmann::json oldJ, newJ;
            const char* snapshotKey = TransformFieldSnapshotKey(field);
            oldJ[snapshotKey] = { previous.x, previous.y, previous.z };
            newJ[snapshotKey] = { value.x, value.y, value.z };
            UndoManager::RecordPropertyChange(target, "Transform", oldJ, newJ);

            OnPropertyModified(target, TransformFieldName(field));
            ++changed;
        }
        return changed;
    }

    DrawContext InspectorPanel::MakeDrawContext(GameObject* obj) {
        DrawContext ctx;
        ctx.objectPtr = obj;
        ctx.objectId = obj ? obj->GetID() : 0;
        ctx.debugMode = m_DebugMode;
        ctx.isMultiSelect = IsMultiSelection();
        ctx.isPrefabOverride = false;
        ctx.isReadOnly = !IsInspectorEditingAllowed(m_Locked);
        ctx.searchFilter = m_Filter.searchText;

        ctx.recordUndo = [this, obj]() {
            if (m_UndoCallback && obj)
                m_UndoCallback(obj);
        };
        ctx.notifyModified = [this, obj](const char* propertyName) {
            OnPropertyModified(obj, propertyName);
        };

        if (IsMultiSelection()) {
            ctx.multiTargets = m_MultiTargets;
            ctx.onTransformEdited =
                [this, obj](TransformEditField field, const Vec3& before,
                            const Vec3& after) {
                    ApplyMultiTransformDelta(field, obj, before, after);
                };
        }

        return ctx;
    }

    void InspectorPanel::OnPropertyModified(GameObject* obj, const char* propertyName) {
        if (obj && m_ModifyCallback)
            m_ModifyCallback(obj, propertyName ? propertyName : "");
    }

    void InspectorPanel::OnImGui() {
        if (!m_Visible) return;

        if (!m_BuiltinsRegistered) {
            RegisterBuiltins();
            m_BuiltinsRegistered = true;
        }

        ImGui::SetNextWindowSize(ImVec2(400, 600), ImGuiCond_FirstUseEver);
        ImGui::Begin("Inspector", &m_Visible);

        DrawToolbar();

        if (!m_Target && m_MultiTargets.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("No entity selected.");
            ImGui::End();
            return;
        }

        // 多选摘要：主目标编辑 + 余项按偏移量跟随
        if (IsMultiSelection()) {
            ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f),
                               "%zu objects selected (multi-edit)",
                               m_MultiTargets.size());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Transform edits on the primary object are "
                                  "applied as an offset to every other\n"
                                  "selected object; each target records its own "
                                  "undo step.");
            }
        }

        GameObject* obj = m_Target;
        if (!obj) {
            ImGui::End();
            return;
        }

        // S4b 记录端：帧首建立/保持撤销基线快照（目标切换即重建）
        EnsureUndoSnapshot(obj);
        DrawContext ctx = MakeDrawContext(obj);

        // ── 绘制实体头部 (Entity Header) ──
        DrawHeader(obj, ctx);
        ImGui::Separator();
        ImGui::Spacing();

        int visibleComponents = 0;

        // ── 绘制 Transform (永远在最上面) ──
        if (PassesFilter("Transform")) {
            DrawTransformComponent(obj, ctx);
            ++visibleComponents;
        }
        ImGui::Spacing();

        // ── 绘制其余所有组件 ──
        obj->ForEachComponent([this, obj, &ctx, &visibleComponents](Component& comp) {
            const size_t typeId = typeid(comp).hash_code();
            auto it = m_DrawerRegistry.find(typeId);
            const char* displayName =
                (it != m_DrawerRegistry.end() && !it->second.displayName.empty())
                    ? it->second.displayName.c_str()
                    : comp.GetTypeDisplayName();
            if (!IsInspectorComponentVisible(displayName, comp.IsEnabled(),
                                             m_Filter.searchText,
                                             m_Filter.matchCase,
                                             m_Filter.showDisabled))
                return;
            ++visibleComponents;

            ImGui::PushID((void*)typeId); // 防止组件之间的 ID 冲突
            if (it != m_DrawerRegistry.end()) {
                const auto& drawer = it->second;
                if (drawer.drawFn) {
                    drawer.drawFn(obj, ctx);
                }
            } else {
                // 如果没有注册特定的 Drawer，使用默认警告块
                bool enabled = comp.IsEnabled();
                bool remove = false;
                if (UI::DrawComponentHeader(displayName, &enabled, &remove,
                                            nullptr, ctx.isReadOnly)) {
                    ImGui::Indent();
                    ImGui::TextDisabled("No custom editor available.");
                    ImGui::Unindent();
                    ImGui::TreePop(); // 必须 Pop
                }
                if (!ctx.isReadOnly) {
                    if (enabled != comp.IsEnabled()) {
                        comp.SetEnabled(enabled);
                        if (ctx.notifyModified) ctx.notifyModified("Component.Enabled");
                    }
                    if (remove) {
                        Engine::Log::Warn("Cannot safely remove unregistered component via Editor.");
                    }
                }
            }
            ImGui::PopID();
            ImGui::Spacing();
        });

        if (visibleComponents == 0) {
            ImGui::TextDisabled("No components match the filter.");
        }

        // ── 添加组件按钮 ──
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Add Component 假入口已摘除（GP1-DX 审计 P1-b）：原弹窗的
        // Selectable 点击无任何挂载逻辑（引擎无 type-erased 组件工厂），
        // 属虚假可供性。Sprite 走 Content 面板 Assign；MeshRenderer/Physics
        // 由实体创建路径自带。通用组件工厂如成为生产需求，走 GP ledger 晋升。

        if (m_DebugMode) DrawDebugInfo(obj);

        ImGui::End();

        // ── 统一在帧末尾执行延迟清理，绝对防止迭代器失效！ ──
        for (auto& action : s_DeferredActions) {
            action();
        }
        s_DeferredActions.clear();
    }

    // ── S4b 记录端：帧首快照 vs 当前值 → PropertyChangeCommand ──

    void InspectorPanel::CaptureUndoSnap(UndoSnap& s, GameObject* o) {
        const auto& xf = o->GetTransform();
        const Vec3 r = xf.GetRotation();
        s.obj = o;
        s.name = o->GetName();
        s.active = o->IsActive();
        s.pos[0] = xf.GetPosition().x; s.pos[1] = xf.GetPosition().y; s.pos[2] = xf.GetPosition().z;
        s.rot[0] = r.x; s.rot[1] = r.y; s.rot[2] = r.z;
        s.scl[0] = xf.GetScale().x; s.scl[1] = xf.GetScale().y; s.scl[2] = xf.GetScale().z;
        s.valid = true;
    }

    void InspectorPanel::EnsureUndoSnapshot(GameObject* obj) {
        if (m_UndoPrev.valid && m_UndoPrev.obj == obj) return;
        m_UndoPrev = {};
        CaptureUndoSnap(m_UndoPrev, obj);
    }

    void InspectorPanel::FlushUndoFromSnapshot(GameObject* obj) {
        if (!obj) return;

        // 基线不可用（首次选中/刚切换目标）：只重建基线，不产生命令
        if (!m_UndoPrev.valid || m_UndoPrev.obj != obj) {
            EnsureUndoSnapshot(obj);
            return;
        }

        const auto& xf = obj->GetTransform();
        const Vec3 np = xf.GetPosition();
        const Vec3 nr = xf.GetRotation();
        const Vec3 ns = xf.GetScale();

        nlohmann::json oldJ, newJ;
        oldJ["name"] = m_UndoPrev.name;
        newJ["name"] = obj->GetName();
        oldJ["active"] = m_UndoPrev.active;
        newJ["active"] = obj->IsActive();
        oldJ["position"] = { m_UndoPrev.pos[0], m_UndoPrev.pos[1], m_UndoPrev.pos[2] };
        newJ["position"] = { np.x, np.y, np.z };
        oldJ["rotation"] = { m_UndoPrev.rot[0], m_UndoPrev.rot[1], m_UndoPrev.rot[2] };
        newJ["rotation"] = { nr.x, nr.y, nr.z };
        oldJ["scale"] = { m_UndoPrev.scl[0], m_UndoPrev.scl[1], m_UndoPrev.scl[2] };
        newJ["scale"] = { ns.x, ns.y, ns.z };

        if (oldJ != newJ)
            UndoManager::RecordPropertyChange(obj, "Transform", oldJ, newJ);

        // 基线推进到当前值 —— 连续帧的拖拽经 TryMerge 合并为单一命令
        m_UndoPrev.name = obj->GetName();
        m_UndoPrev.active = obj->IsActive();
        m_UndoPrev.pos[0] = np.x; m_UndoPrev.pos[1] = np.y; m_UndoPrev.pos[2] = np.z;
        m_UndoPrev.rot[0] = nr.x; m_UndoPrev.rot[1] = nr.y; m_UndoPrev.rot[2] = nr.z;
        m_UndoPrev.scl[0] = ns.x; m_UndoPrev.scl[1] = ns.y; m_UndoPrev.scl[2] = ns.z;
        m_UndoPrev.valid = true;
    }

    void InspectorPanel::DrawToolbar() {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 2));

        if (m_Locked) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.4f, 0.0f, 1.0f));
        if (ImGui::Button(m_Locked ? ICON_FA_LOCK " Locked" : ICON_FA_UNLOCK " Lock")) ToggleLocked();
        if (m_Locked) ImGui::PopStyleColor();

        ImGui::SameLine();

        if (m_DebugMode) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.3f, 0.5f, 0.8f, 1.0f));
        if (ImGui::Button(ICON_FA_BUG " Debug")) ToggleDebugMode();
        if (m_DebugMode) ImGui::PopStyleColor();

        ImGui::PopStyleVar();

        char searchBuf[128] = {};
        std::strncpy(searchBuf, m_Filter.searchText.c_str(), sizeof(searchBuf) - 1);
        ImGui::PushItemWidth(-150.0f);
        if (ImGui::InputTextWithHint("##InspectorSearch", "Search components...",
                                     searchBuf, sizeof(searchBuf))) {
            m_Filter.searchText = searchBuf;
        }
        ImGui::PopItemWidth();
        ImGui::SameLine();
        ImGui::Checkbox("Aa", &m_Filter.matchCase);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Match case");
        ImGui::SameLine();
        ImGui::Checkbox("Disabled", &m_Filter.showDisabled);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show disabled components");
        ImGui::Separator();
    }

    void InspectorPanel::DrawHeader(GameObject* obj, const DrawContext& ctx) {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 8));
        ImGui::BeginDisabled(ctx.isReadOnly);
        
        // Active Checkbox
        bool active = obj->IsActive();
        if (ImGui::Checkbox("##Active", &active)) {
            obj->SetActive(active);
            ctx.recordUndo();
            if (ctx.notifyModified) ctx.notifyModified("Active");
        }
        
        ImGui::SameLine();
        
        // Name Input
        char nameBuf[256];
        std::strncpy(nameBuf, obj->GetName().c_str(), sizeof(nameBuf) - 1);
        nameBuf[sizeof(nameBuf) - 1] = '\0';

        ImGui::PushItemWidth(-1);
        ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[0]); // 假设有大号字体
        if (ImGui::InputText("##Name", nameBuf, sizeof(nameBuf))) {
            obj->SetName(nameBuf);
            ctx.recordUndo();
            if (ctx.notifyModified) ctx.notifyModified("Name");
        }
        ImGui::PopFont();
        ImGui::PopItemWidth();
        ImGui::EndDisabled();

        ImGui::PopStyleVar();
    }

    void InspectorPanel::DrawTransformComponent(GameObject* obj, const DrawContext& ctx) {
        DrawTransformWidget(obj, ctx);
    }

    void InspectorPanel::DrawDebugInfo(GameObject* obj) {
        ImGui::Separator();
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), ICON_FA_WRENCH " Developer Debug Info");

        if (ImGui::TreeNode("Object State")) {
            ImGui::Text("Entity ID: %u", obj->GetID());
            ImGui::Text("Global Active: %s", obj->IsActiveInHierarchy() ? "True" : "False");
            ImGui::Text("Children Count: %zu", obj->GetChildren().size());
            ImGui::TreePop();
        }
    }

    // ============================================================
    // 绘制器注册
    // ============================================================

    bool InspectorPanel::PassesFilter(const std::string& name) const {
        return InspectorTextMatchesFilter(name, m_Filter.searchText,
                                          m_Filter.matchCase);
    }

    void InspectorPanel::RegisterDrawerByType(size_t typeId, ComponentDrawer drawer) {
        m_DrawerRegistry[typeId] = std::move(drawer);
    }

    void InspectorPanel::UnregisterDrawerByType(size_t typeId) {
        m_DrawerRegistry.erase(typeId);
    }

    void InspectorPanel::RegisterBuiltins() {
        // Physics
        ComponentDrawer physicsDrawer;
        physicsDrawer.displayName = "Physics";
        physicsDrawer.category = "Physics";
        physicsDrawer.orderInInspector = 20;
        physicsDrawer.builtin = true;
        physicsDrawer.drawFn = [](GameObject* obj, const DrawContext& ctx) { DrawPhysicsWidget(obj, ctx); };
        RegisterDrawerByType(typeid(PhysicsComponent).hash_code(), std::move(physicsDrawer));

        // MeshRenderer
        ComponentDrawer meshDrawer;
        meshDrawer.displayName = "Mesh Renderer";
        meshDrawer.category = "Rendering";
        meshDrawer.orderInInspector = 15;
        meshDrawer.builtin = true;
        meshDrawer.drawFn = [](GameObject* obj, const DrawContext& ctx) { DrawMeshRendererWidget(obj, ctx); };
        RegisterDrawerByType(typeid(MeshRendererComponent).hash_code(), std::move(meshDrawer));
    }

} // namespace Engine
