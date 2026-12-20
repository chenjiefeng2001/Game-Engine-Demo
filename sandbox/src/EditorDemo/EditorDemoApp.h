#pragma once

/**
 * @file EditorDemoApp.h
 * @brief 引擎编辑器演示 — 完整的 3D 编辑测试场景
 *
 * 使用 simple.vert/simple.frag（Lambert 光照）渲染场景。
 * 顶点格式：{x,y,z, nx,ny,nz} interleaved，通过属性描述符传递。
 */

#include <Engine/Application.h>
#include <Engine/ConsolePanel.h>
#include <Engine/Editor/EngineEditor.h>
#include <Engine/Editor/ViewportPanel.h>
#include <Engine/Editor/ViewportSerializer.h>
#include <Engine/InspectorPanel.h>
#include <Engine/SceneHierarchyPanel.h>
#include <Engine/Core/Scene/Scene.h>
#include <Engine/Core/GameObject/GameObject.h>
#include <Engine/Core/GameObject/SpriteComponent.h>
#include <Engine/Core/GameObject/MeshRendererComponent.h>
#include <Engine/Core/GameObject/LightComponent.h>
#include <Engine/Animation/SkinningComponent.h>
#include <Engine/Animation/SkinnedMeshDraw.h>
#include <Engine/Animation/Skeleton.h>
#include <Engine/Animation/AnimationLocalTimeline.h>
#include <Engine/Animation/AnimationKeyFrame.h>
#include <Engine/Core/RenderResources/Shader.h>
#include <Engine/Core/RenderResources/VertexArray.h>
#include <Engine/Core/RenderResources/VertexBuffer.h>
#include <Engine/Core/RenderResources/IndexBuffer.h>
#include <Engine/Core/EventBus.h>
#include <Engine/OpenGL/OpenGLContext.h>
#include <iostream>
#include <memory>
#include <filesystem>
#include <vector>

#include "EditorDemoTest.h"
#include "GP01ProductionSession.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace Engine {

class EditorDemoApp : public Application {
public:
    EditorDemoApp(IGraphicsFactory &factory) : Application(factory), m_Test(this) {
        m_UseEngineEditorDockspace = true;
        m_DrawPerformanceWindow = false;
        m_RenderDefaultQuad = false;
    }

    ~EditorDemoApp() override {
        // 9.347/9.348: persist the live viewport config (camera pose/roll,
        // tool, view mode, completed ruler annotations) for the next run,
        // preserving any other saved viewports/preset/UI scale.
        ViewportSerializer::EditorSettings settings;
        if (std::filesystem::exists("engine/editor_settings.json"))
            settings = ViewportSerializer::LoadEditorSettings();
        if (settings.viewports.empty())
            settings.viewports.push_back(m_Editor.CaptureViewportConfig());
        else
            settings.viewports.front() = m_Editor.CaptureViewportConfig();
        if (settings.activePreset.empty())
            settings.activePreset = "Level Design";
        if (!std::isfinite(settings.uiScale) || settings.uiScale <= 0.0f)
            settings.uiScale = 1.0f;
        (void)ViewportSerializer::SaveEditorSettings(settings);
        std::cout << "=== EditorDemo Shutdown ===" << std::endl;
    }

protected:
    void OnStartup() override {
        // ── 1. 编辑器框架 ──
        m_Editor.Init(this);
        m_Editor.RegisterSceneHierarchy(&m_HierarchyPanel);
        m_Editor.RegisterInspector(&m_InspectorPanel);
        m_Editor.RegisterConsole(&m_ConsolePanel);
        // Console 溯源点击 → 按名定位并选中（层级树经 EventBus 同步）
        m_ConsolePanel.SetPingObjectCallback(
            [this](const std::string& objectName) {
                if (!m_Scene) return;
                if (GameObject* found = m_Scene->FindObject(objectName))
                    m_Editor.OnSelectionChanged(found);
            });
        // Console 文件:行点击 → VS Code 跳转（code -g）；路径来自引擎
        // 日志自带的 __FILE__（内部字符串），整参加引号后执行。
        m_ConsolePanel.SetOpenInIdeCallback(
            [](const std::string& file, int line) {
                const std::string cmd =
                    "code -g \"" + file + ":" + std::to_string(line) + "\"";
                const int rc = std::system(cmd.c_str());
                if (rc != 0) {
                    Engine::Log::Warn(
                        "[EditorDemo] open-in-ide failed (rc={}): {}:{}",
                        rc, file, line);
                }
            });
        m_Editor.RegisterPerformance(&m_PerfWindow);
        m_HierarchyPanel.Init();          // EventBus 订阅：视口点选 → 树高亮

        // ── 2. 默认资产（simple.vert + simple.frag，Lambert 光照） ──
        InitializeRenderingResources();

        // ── 3. 场景：优先 GP01 生产工程，缺失则退回演示场景 ──
        bool gp01 = false;
        if (std::filesystem::exists("assets/gp01/manifest.json")) {
            m_GP01.Init(&m_Editor,
                [this](std::shared_ptr<Scene> s) {
                    m_Scene = s;
                    m_HierarchyPanel.SetScene(s.get());
                    m_Editor.GetSceneManager().SetEditorScene(s.get());
                    m_Editor.GetSceneViewerPanel().SetEditorScene(s.get());
                });
            // S1：播放状态回写通道 —— 无论 Play 从哪个入口发起
            //（Production 窗口 / 工具栏 / 菜单），工具栏都反映真实状态
            m_GP01.SetPlayStateCallback([this](bool playing) {
                m_Editor.GetToolbar().SetPlayState(playing
                    ? Toolbar::PlayState::Playing
                    : Toolbar::PlayState::Stopped);
            });
            gp01 = m_GP01.LoadProject("assets/gp01/manifest.json",
                                      "assets/gp01/Main.scene");
            if (!gp01) m_Scene.reset();       // 回退演示场景
        }
          if (!gp01) BuildTestScene();
          AttachAnimatedSkinningActor();

        // S1 双 PIE 合一：菜单/工具栏的 Play/Stop 一律走 GP01 内容管线，
        // 引擎内置 PIE 从 UI 不可达（GP-DX-010 R1 三层叠加风险消除）
        m_Editor.SetExternalPlayback(
            [this]() -> bool { return m_GP01.Play(); },
            [this]() { m_GP01.Stop(); });

        // Sprite 抽屉（P0：提示分配入口；纹理经 Content 面板指派）
        m_InspectorPanel.RegisterDrawer<SpriteComponent>([](GameObject* obj) {
            if (!ImGui::CollapsingHeader("SpriteComponent")) return;
            auto* sp = obj->GetComponent<SpriteComponent>();
            ImGui::TextDisabled("texture: %s", sp && sp->GetTexture() ? "(assigned)" : "(none)");
            ImGui::TextDisabled("assign via Content (Registry) panel");
        });

        // ── 4. 桥接 ──
        m_Editor.GetSceneManager().SetEditorScene(m_Scene.get());
        m_HierarchyPanel.SetScene(m_Scene.get());

        // ── 5. DND 回调 ──
        m_Editor.GetViewport().SetDropAssetCallback([this](const std::string& assetPath, const float* dropPos3) {
            auto newObj = std::make_shared<GameObject>("New Model");
            newObj->GetTransform().SetPosition(dropPos3[0], dropPos3[1], dropPos3[2]);
            newObj->GetTransform().SetScale(0.5f);
            auto* mr = newObj->AddComponent<MeshRendererComponent>();
            mr->TargetMesh = m_CubeMesh;
            mr->TargetMaterial = m_DefaultMaterial;
            m_Scene->AddObject(newObj);
            m_Editor.OnSelectionChanged(newObj.get());
            Engine::Log::Info("[EditorDemo] DND at ({:.1f}, {:.1f}, {:.1f})",
                              dropPos3[0], dropPos3[1], dropPos3[2]);
        });

        // ── 6. 右键创建回调 ──
        m_Editor.GetViewport().SetSceneCreateCallback([this](const std::string& type) {
            auto& cam = m_Editor.GetViewport().GetCamera();
            Vec3 fwd = cam.GetFocusPoint() - cam.GetPosition();
            float len = std::sqrt(fwd.x*fwd.x + fwd.y*fwd.y + fwd.z*fwd.z);
            if (len > 0.001f) { fwd.x /= len; fwd.y /= len; fwd.z /= len; }
            Vec3 spawnPos = cam.GetPosition() + fwd * 3.0f;

            auto cube = std::make_shared<GameObject>("New Cube");
            cube->GetTransform().SetPosition(spawnPos.x, spawnPos.y, spawnPos.z);
            cube->GetTransform().SetScale(0.5f);
            auto* mr = cube->AddComponent<MeshRendererComponent>();
            mr->TargetMesh = m_CubeMesh;
            mr->TargetMaterial = m_DefaultMaterial;
            m_Scene->AddObject(cube);
            m_Editor.OnSelectionChanged(cube.get());
        });

        // ── 7. SceneViewerPanel ──
        m_Editor.GetSceneViewerPanel().SetEditorScene(m_Scene.get());
        m_Editor.GetSceneViewerPanel().SetFocusRequestCallback(
            [this](const Vec3& center, float radius) {
                (void)radius;
                m_Editor.GetViewport().GetCamera().SetFocusPoint(center);
                m_Editor.GetViewport().GetCamera().SetDistance(5.0f);
            });

        // ── 8. 渲染注入器（MRT 单次 Pass + Billboard） ──
        m_Editor.SetSceneRenderInjector([this](const float* viewProj16, const float* camPos3, bool isPicking) {
            RenderActiveScene(viewProj16, camPos3);
            // 渲染完网格后再渲染 Billboard（使图标浮在网格之上但写入 ID Buffer）
            RenderBillboards(viewProj16, camPos3);
            // 如果是拾取 Pass，可以跳过光照计算优化性能
            (void)isPicking;
        });

        // ── 9. Billboard 渲染资源 ──
        InitBillboardResources();

        m_Test.Init();

        // ── 10. 相机 ──
        m_Editor.GetViewport().GetCamera().SetPosition(Vec3(0.0f, 3.0f, 8.0f));
        m_Editor.GetViewport().GetCamera().SetFocusPoint(Vec3(0.0f, 0.0f, 0.0f));

        // 9.347: restore a previously persisted viewport config (if present)
        // after the default camera setup so user state wins.
        if (std::filesystem::exists("engine/editor_settings.json")) {
            const auto settings = ViewportSerializer::LoadEditorSettings();
            if (!settings.viewports.empty() &&
                !m_Editor.ApplyViewportConfig(settings.viewports.front())) {
                Log::Warn("[EditorDemo] persisted viewport config rejected");
            }
        }

        std::cout << "=== EditorDemo Started ===" << std::endl;
        std::cout << "  Scene: " << m_Scene->GetName()
                  << " (" << m_Scene->GetObjectCount() << " objects)" << std::endl;
    }

    // ═══════════════════════════════════════════════════════════════
    // 默认资产（simple.vert + simple.frag，顶点 {pos3 + normal3}）
    // ═══════════════════════════════════════════════════════════════

    void InitializeRenderingResources() {
        m_SimpleShader = m_Factory.CreateShader("assets/shaders/simple.vert", "assets/shaders/simple.frag");
        if (!m_SimpleShader) {
            std::cout << "[ERROR] Failed to load simple.vert/simple.frag" << std::endl;
            return;
        }

        m_DefaultMaterial = std::make_shared<Material>(m_SimpleShader);
        m_DefaultMaterial->BaseColor[0] = 0.8f;
        m_DefaultMaterial->BaseColor[1] = 0.8f;
        m_DefaultMaterial->BaseColor[2] = 0.8f;
        m_DefaultMaterial->BaseColor[3] = 1.0f;

        // 标准立方体 — 8 顶点 interleaved {x,y,z, nx,ny,nz}，36 索引
        // 法线是面向外的面法线（对于立方体 8 个独立顶点用 face normal 近似）
        float vertices[] = {
            // 背面 (z = -0.5), 法线朝 -Z
            -0.5f,-0.5f,-0.5f,  0.f,0.f,-1.f,
             0.5f,-0.5f,-0.5f,  0.f,0.f,-1.f,
             0.5f, 0.5f,-0.5f,  0.f,0.f,-1.f,
            -0.5f, 0.5f,-0.5f,  0.f,0.f,-1.f,
            // 正面 (z = +0.5), 法线朝 +Z
            -0.5f,-0.5f, 0.5f,  0.f,0.f, 1.f,
             0.5f,-0.5f, 0.5f,  0.f,0.f, 1.f,
             0.5f, 0.5f, 0.5f,  0.f,0.f, 1.f,
            -0.5f, 0.5f, 0.5f,  0.f,0.f, 1.f,
            // 左面 (x = -0.5), 法线朝 -X
            -0.5f,-0.5f,-0.5f, -1.f,0.f,0.f,
            -0.5f, 0.5f,-0.5f, -1.f,0.f,0.f,
            -0.5f, 0.5f, 0.5f, -1.f,0.f,0.f,
            -0.5f,-0.5f, 0.5f, -1.f,0.f,0.f,
            // 右面 (x = +0.5), 法线朝 +X
             0.5f,-0.5f,-0.5f,  1.f,0.f,0.f,
             0.5f, 0.5f,-0.5f,  1.f,0.f,0.f,
             0.5f, 0.5f, 0.5f,  1.f,0.f,0.f,
             0.5f,-0.5f, 0.5f,  1.f,0.f,0.f,
            // 底面 (y = -0.5), 法线朝 -Y
            -0.5f,-0.5f,-0.5f,  0.f,-1.f,0.f,
             0.5f,-0.5f,-0.5f,  0.f,-1.f,0.f,
             0.5f,-0.5f, 0.5f,  0.f,-1.f,0.f,
            -0.5f,-0.5f, 0.5f,  0.f,-1.f,0.f,
            // 顶面 (y = +0.5), 法线朝 +Y
            -0.5f, 0.5f,-0.5f,  0.f,1.f,0.f,
             0.5f, 0.5f,-0.5f,  0.f,1.f,0.f,
             0.5f, 0.5f, 0.5f,  0.f,1.f,0.f,
            -0.5f, 0.5f, 0.5f,  0.f,1.f,0.f,
        };
        uint32_t indices[] = {
            0,1,2,2,3,0,     4,5,6,6,7,4,
            8,9,10,10,11,8,  12,13,14,14,15,12,
            16,17,18,18,19,16, 20,21,22,22,23,20
        };

        auto vb = m_Factory.CreateVertexBuffer(vertices, sizeof(vertices));
        auto ib = m_Factory.CreateIndexBuffer(indices, 36);

        // 使用 3D 属性描述符：pos(loc=0, size=3, stride=24, offset=0)
        //                  + normal(loc=1, size=3, stride=24, offset=12)
        VertexAttribute attrs[2] = {
            {0, 3, 6 * sizeof(float), 0},           // aPos
            {1, 3, 6 * sizeof(float), 3 * sizeof(float)} // aNormal
        };

        auto vao = m_Factory.CreateVertexArray();
        vao->AddVertexBuffer(vb, attrs, 2);
        vao->SetIndexBuffer(ib);

        m_CubeMesh = std::make_shared<ComponentMesh>(vao, 36);
        std::cout << "  CubeMesh: 24 verts (pos+normal), 36 idx, shader=simple" << std::endl;
    }

    void AttachDefaultMeshRenderer(const std::shared_ptr<GameObject>& obj) {
        if (!m_CubeMesh || !m_DefaultMaterial) return;
        auto* renderer = obj->AddComponent<MeshRendererComponent>();
        renderer->TargetMesh = m_CubeMesh;
        renderer->TargetMaterial = m_DefaultMaterial;
    }

    // ═══════════════════════════════════════════════════════════════
    // Lambert 光照渲染管线
    // ═══════════════════════════════════════════════════════════════

    void RenderActiveScene(const float* viewProj16, const float* camPos3) {
        Scene* scn = m_GP01.RenderScene();          // Play 期间渲染运行态克隆
        if (!scn) return;
        auto* oglCtx = static_cast<OpenGLContext*>(GetRenderContext());
        if (!oglCtx) return;

        glm::mat4 vp = glm::make_mat4(viewProj16);
        glm::vec3 camPos = glm::make_vec3(camPos3);

        // ── 1. 收集灯光 ──
        glm::vec3 lightDir = glm::normalize(glm::vec3(-0.5f, -1.0f, -0.5f));
        glm::vec3 lightColor = glm::vec3(0.0f);
        for (auto& obj : scn->GetObjects()) {
            if (!obj || !obj->IsActive()) continue;
            CollectLights(obj.get(), lightDir, lightColor);
            CollectChildLights(obj, lightDir, lightColor);
        }

        // ── 2. 渲染网格 ──
        for (auto& obj : scn->GetObjects()) {
            if (!obj || !obj->IsActive()) continue;
            RenderGameObject(obj.get(), vp, lightDir, lightColor);
            RenderChildren(obj, vp, lightDir, lightColor);
        }
    }

    void CollectLights(GameObject* obj,
                       glm::vec3& outLightDir,
                       glm::vec3& outLightColor) {
        if (!obj || !obj->HasComponent<LightComponent>()) return;
        auto* light = obj->GetComponent<LightComponent>();
        if (light->Type == LightType::Directional) {
            Vec3 fwd = obj->GetTransform().GetForward();
            outLightDir = glm::normalize(glm::vec3(fwd.x, fwd.y, fwd.z));
            outLightColor = glm::vec3(light->Color.x, light->Color.y, light->Color.z) * light->Intensity;
        }
    }

    void CollectChildLights(const std::shared_ptr<GameObject>& parent,
                            glm::vec3& outDir, glm::vec3& outCol) {
        for (const auto& child : parent->GetChildren()) {
            if (!child || !child->IsActive()) continue;
            CollectLights(child.get(), outDir, outCol);
            CollectChildLights(child, outDir, outCol);
        }
    }

    void RenderChildren(const std::shared_ptr<GameObject>& parent,
                        const glm::mat4& vp,
                        const glm::vec3& lightDir,
                        const glm::vec3& lightColor) {
        for (const auto& child : parent->GetChildren()) {
            if (!child || !child->IsActive()) continue;
            RenderGameObject(child.get(), vp, lightDir, lightColor);
            RenderChildren(child, vp, lightDir, lightColor);
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // GPU 蒙皮绘制分支
    //
    // 顶点布局与 assets/shaders/skinned_lit.* 一致（location 0..5）。
    // skinned_lit 的顶点着色器没有 u_Model，蒙皮在模型空间完成，因此
    // 这里把物体变换预先乘进 u_ViewProjection，避免改动已验证的 shader。
    // ═══════════════════════════════════════════════════════════════

    // 与 GPU 像素测试一致的交错的骨骼顶点布局。
    struct GpuSkinVertex {
        float position[3];
        float normal[3];
        float texCoord[2];
        float tangent[3];
        int   boneIndices[4];
        float boneWeights[4];
    };

    // 由 SkinnedMesh 构建 GPU 顶点数组；顶点布局在此固化。
    void BuildSkinnedMeshResource(const Engine::SkinnedMesh& src,
                                  std::shared_ptr<ComponentMesh>& outMesh,
                                  uint32& outIndexCount) {
        outMesh.reset();
        outIndexCount = 0;
        if (!src.IsValid()) return;

        std::vector<GpuSkinVertex> verts(src.GetVertexCount());
        for (size_t i = 0; i < src.GetVertexCount(); ++i) {
            const Engine::SkinnedVertex& v = src.GetVertices()[i];
            GpuSkinVertex& g = verts[i];
            g.position[0] = v.position.x; g.position[1] = v.position.y;
            g.position[2] = v.position.z;
            g.normal[0]   = v.normal.x;   g.normal[1]   = v.normal.y;
            g.normal[2]   = v.normal.z;
            g.texCoord[0] = v.texCoord.x; g.texCoord[1] = v.texCoord.y;
            g.tangent[0]  = v.tangent.x;  g.tangent[1]  = v.tangent.y;
            g.tangent[2]  = v.tangent.z;
            for (int k = 0; k < 4; ++k) {
                g.boneIndices[k] = static_cast<int>(v.boneIndices[k]);
                g.boneWeights[k] = v.boneWeights[k];
            }
        }

        const auto& indices = src.GetIndices();
        auto vb = m_Factory.CreateVertexBuffer(
            reinterpret_cast<float*>(verts.data()),
            static_cast<uint32>(verts.size() * sizeof(GpuSkinVertex)));
        // CreateIndexBuffer 接受非 const 指针，因此用本地副本，
        // 避免改动 SkinnedMesh 的只读契约。
        std::vector<uint32> indexCopy(indices.begin(), indices.end());
        auto ib = m_Factory.CreateIndexBuffer(indexCopy.data(),
                                              static_cast<uint32>(indexCopy.size()));
        auto vao = m_Factory.CreateVertexArray();

        const uint32 stride = static_cast<uint32>(sizeof(GpuSkinVertex));
        VertexAttribute attrs[6] = {
            { 0, 3, stride, offsetof(GpuSkinVertex, position)   },
            { 1, 3, stride, offsetof(GpuSkinVertex, normal)     },
            { 2, 2, stride, offsetof(GpuSkinVertex, texCoord)   },
            { 3, 3, stride, offsetof(GpuSkinVertex, tangent)    },
            { 4, 4, stride, offsetof(GpuSkinVertex, boneIndices) },
            { 5, 4, stride, offsetof(GpuSkinVertex, boneWeights) },
        };
        vao->AddVertexBuffer(vb, attrs, 6);
        vao->SetIndexBuffer(ib);

        outIndexCount = static_cast<uint32>(indices.size());
        outMesh = std::make_shared<ComponentMesh>(vao, outIndexCount);
    }

    // 从骨骼矩阵绘制一次。矩阵数量不足时不绘制，避免用未初始化数据出图。
    // 绘制步骤本身走 DrawSkinnedMeshIndexed，与 headless 验证共用同一份实现。
    void RenderSkinnedGameObject(const std::shared_ptr<ComponentMesh>& mesh,
                                 const Material& material,
                                 const Engine::SkinningComponent& skin,
                                 const glm::mat4& vp,
                                 const glm::mat4& model) {
        if (!mesh || !material.ShaderProgram) return;
        const auto& matrices = skin.GetSkinningMatrices();
        if (matrices.empty() || mesh->IndexCount == 0) return;

        auto* oglCtx = static_cast<OpenGLContext*>(GetRenderContext());
        if (!oglCtx) return;
        auto& gl = oglCtx->GetGL();

        // 骨骼矩阵在模型空间生效，物体变换随后由 u_ViewProjection 施加。
        const glm::mat4 vpModel = vp * model;
        Engine::Mat4 vpMat;
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                vpMat(row, col) = vpModel[col][row];
            }
        }

        Engine::DrawSkinnedMeshIndexed(
            *material.ShaderProgram, *mesh->VAO, mesh->IndexCount, matrices, vpMat,
            [this, &gl](uint32 indexCount) {
                gl.DrawElements(GL_TRIANGLES, static_cast<int>(indexCount),
                                GL_UNSIGNED_INT, nullptr);
            });
    }

    void RenderGameObject(GameObject* obj,
                          const glm::mat4& vp,
                          const glm::vec3& lightDir,
                          const glm::vec3& lightColor) {
        if (!obj) return;
        if (!obj->HasComponent<MeshRendererComponent>()) return;

        auto* mr = obj->GetComponent<MeshRendererComponent>();
        if (!mr->TargetMesh || !mr->TargetMaterial) return;

        glm::mat4 model = glm::make_mat4(obj->GetTransform().GetWorldMatrix().Data());

        // ── 骨骼网格分支 ──
        // 存在 SkinningComponent 时走 GPU 蒙皮：顶点先被骨骼矩阵变换，
        // 再套用物体变换与视图投影。矩阵来自场景更新后的真实姿势，
        // 这里不推进任何动画时间。
        if (auto* skin = obj->GetComponent<Engine::SkinningComponent>()) {
            RenderSkinnedGameObject(mr->TargetMesh, *mr->TargetMaterial, *skin,
                                    vp, model);
            return;
        }

        auto& shader = *mr->TargetMaterial->ShaderProgram;
        shader.Bind();

        shader.SetMat4("u_MVP", glm::value_ptr(vp * model));
        shader.SetMat4("u_Model", glm::value_ptr(model));

        // 光照参数
        shader.SetVec3("u_LightDir", glm::value_ptr(lightDir));
        shader.SetVec3("u_LightColor", glm::value_ptr(lightColor));

        // 基础色
        shader.SetVec4("u_BaseColor", mr->TargetMaterial->BaseColor);

        // 选中高亮
        auto selectedPtr = m_Editor.GetSelectedObject();
        bool isSelected = (selectedPtr && selectedPtr.get() == obj);
        shader.SetInt("u_IsSelected", isSelected ? 1 : 0);

        // ★ 注入视图调试模式
        shader.SetInt("u_ViewMode", static_cast<int>(m_Editor.GetViewport().GetConfig().CurrentMode));

        // 设置实体 ID（用于拾取 Pass 和正常 Pass 中的 ID 写入）
        shader.SetInt("u_EntityID", static_cast<int>(obj->GetID()));

        mr->TargetMesh->VAO->Bind();
        auto* oglCtx = static_cast<OpenGLContext*>(GetRenderContext());
        if (oglCtx) {
            oglCtx->GetGL().DrawElements(GL_TRIANGLES,
                                         static_cast<int>(mr->TargetMesh->IndexCount),
                                         GL_UNSIGNED_INT, nullptr);
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 场景构建
    // ═══════════════════════════════════════════════════════════════

    // ═══════════════════════════════════════════════════════════════
    // Animation runtime 可达性（§8.10 之后的最小纵向切片）
    // ═══════════════════════════════════════════════════════════════
    //
    // Animation 子系统此前在 engine 与 sandbox 中零外部引用。这里把一个
    // **已完整实现**的 SkinningComponent 挂进演示场景，使既有链路真正被驱动：
    //
    //   EditorDemoApp::OnUpdate(dt)
    //     -> EngineEditor::OnUpdate(dt)        （既有，未改动）
    //       -> Scene::Update(dt)               （Play 状态下）
    //         -> GameObject::Update(dt)
    //           -> SkinningComponent::OnUpdate
    //             -> 时间线推进 / 姿势求值 / 蒙皮矩阵缓存
    //
    // 本方法只负责**装配**，不新增任何逐帧调用 —— 驱动完全由既有 Play 路径完成。
    //
    // 边界：本方法装配的是**组件与 GPU 资源**，姿势推进由既有帧循环完成。
    // 骨骼网格的 GPU 蒙皮与渲染**已接通**（RenderGameObject 的蒙皮分支 +
    // Engine::DrawSkinnedMeshIndexed，见同文件 RenderSkinnedGameObject）。
    //
    // 但"渲染已接通"不等于"动画会在编辑器里播放"：姿势推进与被绘制的对象
    // 目前不是同一个场景（EngineEditor 更新编辑场景，而 RenderScene 在 Play
    // 期间绘制运行态克隆）。该语义断裂归 HRC owner，详见
    // docs/Handoff-Scene-Lifecycle-For-Animation.md。

    void AttachAnimatedSkinningActor()
    {
        if (!m_Scene || m_AnimatedSkinActor) return;

        auto skeleton = std::make_shared<Engine::Skeleton>();
        {
            Engine::Mat4 bind;
            skeleton->AddRootBone("root", bind);
            skeleton->AddBone("mid", "root", bind);
            skeleton->AddBone("tip", "mid", bind);
        }

        auto timeline = std::make_shared<Engine::AnimationLocalTimeline>("EditorDemoLift");
        auto& track = timeline->AddFloatTrack("root.position");
        track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
        track.AddKeyFrame(Engine::KeyFrameVec3{ 0.0f, Engine::Vec3(0.0f, 0.0f, 0.0f) });
        track.AddKeyFrame(Engine::KeyFrameVec3{ 1.0f, Engine::Vec3(0.0f, 0.5f, 0.0f) });
        timeline->SetDuration(1.0f);
        timeline->Play();

        auto obj = std::make_shared<GameObject>("AnimatedSkinActor");
        auto* skin = obj->AddComponent<SkinningComponent>();
        if (!skin) return;
        skin->SetSkeleton(skeleton);
        skin->SetAnimation(timeline);

        // 骨骼网格：确定性的四边形，完全绑定到 root 骨骼，
        // 因此 root 沿 +Y 位移时整个网格随之移动。
        std::vector<Engine::SkinnedVertex> verts;
        verts.resize(4);
        const float quad[4][2] = { {-0.45f, -0.45f}, { 0.45f, -0.45f},
                                   { 0.45f,  0.45f}, {-0.45f,  0.45f} };
        for (int i = 0; i < 4; ++i) {
            verts[i].position = Engine::Vec3(quad[i][0], quad[i][1], 0.0f);
            verts[i].normal   = Engine::Vec3(0.0f, 0.0f, 1.0f);
            verts[i].tangent  = Engine::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
            verts[i].texCoord = Engine::Vec2(static_cast<float>(i), 0.0f);
            verts[i].boneIndices[0] = 0;
            verts[i].boneWeights[0] = 1.0f;
        }
        const std::vector<uint32> skinnedIdx = { 0, 1, 2, 2, 3, 0 };
        auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(verts, skinnedIdx);
        skin->SetSkinnedMesh(skinnedMesh);

        // GPU 资源 + skinned_lit 材质（沿用同一套 VertexBuffer/VAO 接口）。
        if (!m_SkinnedShader) {
            m_SkinnedShader = m_Factory.CreateShader("assets/shaders/skinned_lit.vert",
                                                     "assets/shaders/skinned_lit.frag");
        }
        uint32 skinnedIndexCount = 0;
        BuildSkinnedMeshResource(*skinnedMesh, m_SkinnedMesh, skinnedIndexCount);
        if (m_SkinnedMesh && m_SkinnedShader) {
            m_SkinnedMaterial = std::make_shared<Material>(m_SkinnedShader);
            auto* mr = obj->AddComponent<MeshRendererComponent>();
            mr->TargetMesh = m_SkinnedMesh;
            mr->TargetMaterial = m_SkinnedMaterial;
        }

        m_Scene->AddObject(obj);
        m_AnimatedSkinActor      = obj;
        m_AnimatedSkinSkeleton   = skeleton;
        m_AnimatedSkinTimeline   = timeline;
    }

    void BuildTestScene()
    {
        m_Scene = std::make_shared<Scene>("EditorDemoScene");

        // ── 方向光 ──
        {
            auto obj = std::make_shared<GameObject>("Directional Light");
            obj->GetTransform().SetRotation(45.0f, -30.0f, 0.0f);
            auto* lc = obj->AddComponent<LightComponent>();
            lc->Type = LightType::Directional;
            lc->Color = Vec3(1.0f, 0.95f, 0.9f);
            lc->Intensity = 1.2f;
            m_Scene->AddObject(obj);
        }

        // ── 主物体群 ──
        for (int i = 0; i < 3; ++i) {
            auto obj = std::make_shared<GameObject>(i == 0 ? "Red Cube" :
                                                     i == 1 ? "Green Cube" : "Blue Cube");
            obj->GetTransform().SetPosition(-3.0f + i * 3.0f, 0.0f, 0.0f);
            if (i == 0) obj->GetTransform().SetRotation(0.0f, 30.0f, 0.0f);
            if (i == 2) obj->GetTransform().SetRotation(0.0f, -30.0f, 0.0f);
            obj->GetTransform().SetScale(1.0f);
            AttachDefaultMeshRenderer(obj);
            m_Scene->AddObject(obj);
        }

        // ── 层级树 ──
        {
            auto parent = std::make_shared<GameObject>("Parent");
            parent->GetTransform().SetPosition(0.0f, 2.5f, 0.0f);
            AttachDefaultMeshRenderer(parent);
            m_Scene->AddObject(parent);
            auto child = std::make_shared<GameObject>("Child");
            child->GetTransform().SetPosition(1.5f, 0.0f, 0.0f);
            child->GetTransform().SetScale(0.6f);
            AttachDefaultMeshRenderer(child);
            parent->AddChild(child);
            auto gchild = std::make_shared<GameObject>("Grandchild");
            gchild->GetTransform().SetPosition(0.0f, 0.0f, 1.5f);
            gchild->GetTransform().SetScale(0.4f);
            AttachDefaultMeshRenderer(gchild);
            child->AddChild(gchild);
        }

        // ── 地面 ──
        {
            auto ground = std::make_shared<GameObject>("Ground");
            ground->GetTransform().SetPosition(0.0f, -0.5f, 0.0f);
            ground->GetTransform().SetScale(Vec3(10.0f, 0.1f, 10.0f));
            ground->AddComponent<SpriteComponent>();
            m_Scene->AddObject(ground);
        }

        // ── 标记点 ──
        for (int i = 0; i < 6; ++i) {
            auto obj = std::make_shared<GameObject>("Marker_" + std::to_string(i));
            float angle = float(i) * 3.14159f * 2.0f / 6.0f;
            obj->GetTransform().SetPosition(cosf(angle) * 5.0f, 0.0f, sinf(angle) * 5.0f);
            obj->GetTransform().SetScale(0.3f);
            AttachDefaultMeshRenderer(obj);
            m_Scene->AddObject(obj);
        }

        std::cout << "  Built scene with " << m_Scene->GetObjectCount() << " objects" << std::endl;
    }

    // ═══════════════════════════════════════════════════════════════
    // Billboard 渲染
    // ═══════════════════════════════════════════════════════════════

    void InitBillboardResources() {
        m_BillboardShader = m_Factory.CreateShader("assets/shaders/billboard.vert", "assets/shaders/billboard.frag");
        if (!m_BillboardShader) {
            std::cout << "[ERROR] Failed to load billboard shader" << std::endl;
            return;
        }

        // 标准四边形（单位正方形），顶点格式：{x, y, z, u, v}
        float quadVerts[] = {
            -0.5f, -0.5f, 0.0f,  0.0f, 0.0f,
             0.5f, -0.5f, 0.0f,  1.0f, 0.0f,
             0.5f,  0.5f, 0.0f,  1.0f, 1.0f,
            -0.5f,  0.5f, 0.0f,  0.0f, 1.0f
        };
        uint32_t quadIdx[] = { 0, 1, 2, 2, 3, 0 };

        auto vb = m_Factory.CreateVertexBuffer(quadVerts, sizeof(quadVerts));
        auto ib = m_Factory.CreateIndexBuffer(quadIdx, 6);

        VertexAttribute attrs[2] = {
            {0, 3, 5 * sizeof(float), 0},                // aPos(loc=0, 3 floats, stride=20, offset=0)
            {1, 2, 5 * sizeof(float), 3 * sizeof(float)} // aTexCoord(loc=1, 2 floats, stride=20, offset=12)
        };
        auto vao = m_Factory.CreateVertexArray();
        vao->AddVertexBuffer(vb, attrs, 2);
        vao->SetIndexBuffer(ib);
        m_BillboardMesh = std::make_shared<ComponentMesh>(vao, 6);
        std::cout << "  Billboard quad: 4 verts (pos+uv), 6 idx, shader=billboard" << std::endl;
    }

    void RenderBillboards(const float* viewProj16, const float* camPos3) {
        Scene* scn = m_GP01.RenderScene();
        if (!scn || !m_BillboardShader || !m_BillboardMesh) return;
        auto* oglCtx = static_cast<OpenGLContext*>(GetRenderContext());
        if (!oglCtx) return;

        glm::mat4 vp = glm::make_mat4(viewProj16);
        glm::vec3 camPos = glm::make_vec3(camPos3);

        // ★ CPU 计算世界空间 Right 和 Up 向量
        // 使用 EditorCamera 的 GetForwardVector/GetRightVector/GetUpVector
        auto& cam = m_Editor.GetViewport().GetCamera();
        Vec3 fwd = cam.GetForwardVector();
        Vec3 right = cam.GetRightVector();
        Vec3 up = cam.GetUpVector();

        m_BillboardShader->Bind();
        m_BillboardShader->SetMat4("u_ViewProj", glm::value_ptr(vp));
        float r[3] = {right.x, right.y, right.z};
        float u[3] = {up.x, up.y, up.z};
        float s[2] = {0.5f, 0.5f};
        m_BillboardShader->SetVec3("u_CamRight", r);
        m_BillboardShader->SetVec3("u_CamUp", u);
        m_BillboardShader->SetVec2("u_Scale", s);
        m_BillboardShader->SetInt("u_IconTex", 0);   // GP1-DX: sprite 走单元0

        auto& gladGL = oglCtx->GetGL();

        for (auto& obj : scn->GetObjects()) {
            if (!obj || !obj->IsActive()) continue;

            bool hasMesh = obj->HasComponent<MeshRendererComponent>();
            bool hasLight = obj->HasComponent<LightComponent>();
            bool hasSprite = obj->HasComponent<SpriteComponent>();

            if (hasMesh) continue; // 网格物体已有视觉表示

            // GP1-DX: Sprite 实体渲染真实贴图（尺寸随 transform.scale）
            float sc[2] = { s[0], s[1] };
            if (hasSprite) {
                auto* sp = obj->GetComponent<SpriteComponent>();
                if (sp && sp->GetTexture()) {
                    sp->GetTexture()->Bind(0);
                    Vec3 scl = obj->GetTransform().GetScale();
                    sc[0] = 0.9f * (scl.x > 0.05f ? scl.x : 0.4f);
                    sc[1] = 0.9f * (scl.z > 0.05f ? scl.z : 0.4f);
                    m_BillboardShader->SetVec2("u_Scale", sc);
                } else {
                    continue;                        // 未绑定贴图不画占位
                }
            } else if (!hasLight) {
                continue;
            }

            Vec3 pos = obj->GetTransform().GetPosition();
            float wp[3] = {pos.x, pos.y, pos.z};
            m_BillboardShader->SetVec3("u_WorldPos", wp);
            m_BillboardShader->SetInt("u_EntityID", (int)obj->GetID());

            m_BillboardMesh->VAO->Bind();
            gladGL.DrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
        }
    }

    void OnUpdate(float32 dt) override {
        m_Editor.OnUpdate(dt);
        m_Test.OnUpdate(dt);
        m_GP01.Tick(dt);                          // GP01 Play 驱动 + F5
    }
    void OnRender() override {}
    void OnImGui() override { m_Editor.OnImGui(); m_Test.OnImGui(); m_GP01.DrawWindows(); }

private:
    EngineEditor m_Editor;
    std::shared_ptr<Scene> m_Scene;
    // Animation runtime 可达性切片所持有的资源（须由 App 持有，避免被回收）
    std::shared_ptr<GameObject>                m_AnimatedSkinActor;
    std::shared_ptr<Engine::Skeleton>          m_AnimatedSkinSkeleton;
    std::shared_ptr<Engine::AnimationLocalTimeline> m_AnimatedSkinTimeline;

    std::shared_ptr<Shader> m_SimpleShader;
    std::shared_ptr<Shader> m_BillboardShader;  // Billboard 着色器
    std::shared_ptr<ComponentMesh> m_BillboardMesh;       // Billboard 四边形网格
    std::shared_ptr<ComponentMesh> m_CubeMesh;
    std::shared_ptr<Material> m_DefaultMaterial;
    // GPU 蒙皮资源：skinned_lit shader + 由 SkinnedMesh 构建的顶点数组
    std::shared_ptr<Shader> m_SkinnedShader;
    std::shared_ptr<ComponentMesh> m_SkinnedMesh;
    std::shared_ptr<Material> m_SkinnedMaterial;

    SceneHierarchyPanel m_HierarchyPanel;
    InspectorPanel m_InspectorPanel;
    ConsolePanel m_ConsolePanel;
    EditorDemoTest m_Test;
    GP01ProductionSession m_GP01;
};

} // namespace Engine