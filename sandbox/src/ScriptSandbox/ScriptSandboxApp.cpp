/**
 * @file ScriptSandboxApp.cpp
 * @brief Editor Workflow v1.1 - Milestone 4 DX implementation
 *
 * Include order: nlohmann chain first, then spdlog chain (MSVC macro conflict workaround).
 * All editor state accessed via m_Ed (pimpl pattern).
 */

#include "ScriptSandboxApp.h"

// nlohmann chain first
#include <Engine/Core/Content/ContentAsset.h>
#include <Engine/Core/Content/SceneSerializerV1.h>

// spdlog chain second
#include <Engine/Core/Resources/ResourceManager.h>
#include <Engine/Core/RenderResources/Texture.h>
#include <Engine/Core/Renderer/SpriteBatch.h>
#include <Engine/Core/Renderer/OrthographicCamera.h>
#include <Engine/Core/Log.h>
#include <Engine/Scripting/LuaEngine.h>
#include <Engine/Scripting/ScriptAPI.h>
#include <Engine/Scripting/GameplayAPI.h>
#include <Engine/Platform/FileDialog.h>
#include "GLFWScriptInputProvider.h"

#include <imgui.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <set>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace Engine::Sandbox {

static std::unique_ptr<GLFWScriptInputProvider> g_inputOwner;

// ============ EditorState (pimpl definition - only visible in this TU) ============

struct ScriptSandboxApp::EditorState {
    uint32_t selected = 0;
    std::unique_ptr<Content::ContentRegistry> registry;
    std::unordered_map<uint32_t, Content::EntityContentBinding> bindings;
    static constexpr const char* sceneFile = "sandbox_scene.json";
    static constexpr const char* manifestFile = "sandbox_manifest.json";
    bool sceneLoaded = false;

    // M4-B script editor
    char  scriptBuf[16384] = {};
    bool  scriptDirty = false;
    std::string scriptPath;
    bool  scriptPanelOpen = false;

    // Console / Asset Browser
    char cmdBuf[256] = {};
    std::vector<std::string> scrollback;
    char assetSearch[128] = {};
    int  assetFilter = 0;

    void Log(const std::string& msg) {
        scrollback.push_back(msg);
        if (scrollback.size() > 256) scrollback.erase(scrollback.begin());
    }
};

// ============ Lifecycle ============

ScriptSandboxApp::ScriptSandboxApp(IGraphicsFactory& f)
    : Application(f), m_TexMgr(std::make_unique<TextureManager>(f))
{
    m_Ed = std::make_unique<EditorState>();
    m_Ed->registry = std::make_unique<Content::ContentRegistry>();
}

ScriptSandboxApp::~ScriptSandboxApp() = default;

void ScriptSandboxApp::AppendLog(const std::string& s) { m_Ed->Log(s); }

// ============ OnStartup (M4-A: empty scene default) ============

void ScriptSandboxApp::OnStartup() {
    m_InputMgr.Init(&GetWindow());
    if (!g_inputOwner)
        g_inputOwner = std::make_unique<GLFWScriptInputProvider>();
    Scripting::GameplayAPI::SetInputProvider(g_inputOwner.get());
    Scripting::GameplayAPI::SetScene(&m_Scene);

    if (m_Ed->registry->LoadManifest(m_Ed->manifestFile))
        AppendLog("[registry] manifest loaded (" + std::to_string(m_Ed->registry->Count()) + ")");
    else
        AppendLog("[registry] fresh session");

    auto* ctx = GetWindow().GetContext();
    m_Batch = m_Factory.CreateSpriteBatch(*ctx);
    m_Shader = m_Factory.CreateShader(
        "assets/shaders/sprite_batch.vert", "assets/shaders/sprite_batch.frag");
    m_Tex = m_TexMgr->Load("assets/textures/test.png");

    if (std::filesystem::exists(m_Ed->sceneFile)) {
        AppendLog("[scene] restoring...");
        LoadScene();
    } else {
        AppendLog("Welcome! Empty scene ready.");
        AppendLog("Hierarchy: Create Entity | AssetBrowser: Import assets");
    }

    const std::string defaultScript = "assets/scripts/sandbox_player.lua";
    if (std::filesystem::exists(defaultScript)) {
        Scripting::ScriptInstance::Config cfg;
        if (m_Player.Initialize(defaultScript, cfg)) {
            m_Ed->scriptPath = defaultScript;
            if (!m_Player.OnCreate())
                AppendLog("[script] OnCreate failed: " + m_Player.GetLastError());
            else
                AppendLog("[script] sandbox_player.lua loaded");
        } else {
            AppendLog("[script] load failed: " + m_Player.GetLastError());
        }
    }
}

void ScriptSandboxApp::NewScene() {
    m_Player.Shutdown();
    for (auto& [h, b] : m_Ed->bindings)
        Scripting::GameplayAPI::HandleDestroy(h);
    m_Ed->bindings.clear(); m_Scene.Clear(); m_Ed->selected = 0;
    Scripting::GameplayAPI::Reset();
    Scripting::GameplayAPI::SetScene(&m_Scene);
    if (g_inputOwner)
        Scripting::GameplayAPI::SetInputProvider(g_inputOwner.get());
    m_Ed->sceneLoaded = false;
    AppendLog("[scene] New empty scene");
}

void ScriptSandboxApp::OnUpdate(float32 dt) {
    if (Input::IsKeyPressed(KeyCode::F5)) {
        AppendLog("[reload] F5");
        if (!m_Ed->scriptPath.empty() && m_Player.Reload())
            AppendLog("[reload] OK"); else AppendLog("[reload] FAILED");
    }
    if (m_Ed->sceneLoaded || m_Player.IsValid())
        m_Player.OnUpdate(dt);
}

void ScriptSandboxApp::OnRender() {
    auto* ctx = GetWindow().GetContext();
    ctx->ClearColor(0.08f, 0.09f, 0.12f, 1.f);
    m_Shader->Bind();
    m_Shader->SetMat4("u_ViewProjection", m_Camera.GetViewProjectionMatrixPtr());
    m_Batch->Begin(m_Tex);

    float px=2.f, py=0.f;
    { float dx,dy,dz; Scripting::GameplayAPI::HandleGetPosition(1,dx,dy,dz); px=dx; py=dy; }

    {   SpriteData c; c.transform.x=-3.f; c.transform.y=0.f;
        c.transform.scaleX=.8f; c.transform.scaleY=.8f; c.colorB=1.f;
        m_Batch->Draw(c); }
    {   SpriteData p; p.transform.x=px; p.transform.y=py;
        p.transform.scaleX=.6f; p.transform.scaleY=.6f; p.colorG=1.f;
        m_Batch->Draw(p); }

    m_Batch->End();
}

// ============ Hierarchy ============

void ScriptSandboxApp::DrawHierarchyPanel() {
    ImGui::Begin("Hierarchy");
    if (ImGui::Button("Create Entity")) {
        auto h = Scripting::GameplayAPI::HandleSpawn(
            "Entity_" + std::to_string(Scripting::GameplayAPI::HandleCount()+1));
        m_Ed->bindings[h] = {}; m_Ed->selected = h;
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete") && m_Ed->selected) {
        Scripting::GameplayAPI::HandleDestroy(m_Ed->selected);
        m_Ed->bindings.erase(m_Ed->selected); m_Ed->selected = 0;
    }
    ImGui::Separator();
    for (auto& o : m_Scene.GetObjects()) {
        uint32_t h = 0;
        for (auto& [hh, b] : m_Ed->bindings)
            if (Scripting::GameplayAPI::HandleGetName(hh) == o->GetName()) { h = hh; break; }
        if (ImGui::Selectable((o->GetName() + " [" + std::to_string(h) + "]").c_str(),
                              m_Ed->selected == h)) m_Ed->selected = h;
    }
    ImGui::End();
}

// ============ Inspector ============

void ScriptSandboxApp::DrawInspectorPanel() {
    ImGui::Begin("Inspector");
    if (!m_Ed->selected) { ImGui::TextDisabled("No selection"); ImGui::End(); return; }

    float x=0,y=0,z=0;
    Scripting::GameplayAPI::HandleGetPosition(m_Ed->selected,x,y,z);
    float pos[3]={x,y,z};
    if(ImGui::DragFloat3("Position",pos,.05f))
        Scripting::GameplayAPI::HandleSetPosition(m_Ed->selected,pos[0],pos[1],pos[2]);

    auto it=m_Ed->bindings.find(m_Ed->selected);
    if(it==m_Ed->bindings.end())
        it=m_Ed->bindings.emplace(m_Ed->selected,Content::EntityContentBinding{}).first;
    auto& b=it->second;

    ImGui::Separator();
    ImGui::Text("Sprite: %s", b.spriteGuid.IsNull()?"<none>":
               m_Ed->registry->ResolvePath(b.spriteGuid).c_str());
    ImGui::Text("Script: %s", b.scriptGuid.IsNull()?"<none>":
               m_Ed->registry->ResolvePath(b.scriptGuid).c_str());
    if(ImGui::Button("Clear Assets")){
        b.spriteGuid=ResourceGUID{};b.scriptGuid=ResourceGUID{};
    }
    ImGui::Separator();
    ImGui::TextDisabled("Assign via Asset Browser double-click");
    ImGui::End();
}

// ============ Asset Browser ============

void ScriptSandboxApp::DrawAssetBrowser() {
    ImGui::SetNextWindowSize(ImVec2(360,320),ImGuiCond_FirstUseEver);
    ImGui::Begin("Asset Browser");

    ImGui::InputText("##search",m_Ed->assetSearch,sizeof(m_Ed->assetSearch));
    ImGui::SameLine();
    const char* fl[]={"All","Texture","Script"};
    for(int i=0;i<3;++i){
        if(i>0)ImGui::SameLine();
        if(ImGui::Button(fl[i]))m_Ed->assetFilter=i;
    }
    ImGui::SameLine();

    if(ImGui::Button("Import...")){
        auto path = FileDialog::OpenFile(
            "Textures (*.png)\0*.png\0Scripts (*.lua)\0*.lua\0All\0*.*\0");
        if(!path.empty()){
            auto type=(path.size()>4&&path.substr(path.size()-4)==".lua")
                ?Content::AssetType::Script:Content::AssetType::Texture;
            m_Ed->registry->Import(path,type);
            AppendLog("[import] "+path);
        }
    }
    ImGui::Separator();

    auto entries=m_Ed->registry->GetAllEntries();
    std::string q(m_Ed->assetSearch);
    int shown=0;
    for(auto&e:entries){
        bool match=q.empty()||e.path.find(q)!=std::string::npos;
        bool typeOK=(m_Ed->assetFilter==0)||
                    (m_Ed->assetFilter==1&&e.type==Content::AssetType::Texture)||
                    (m_Ed->assetFilter==2&&e.type==Content::AssetType::Script);
        if(!match||!typeOK)continue;
        ++shown;
        ImGui::PushID(static_cast<int>(e.guid.low));
        if(ImGui::Selectable(e.path.c_str(),false,ImGuiSelectableFlags_AllowDoubleClick)){
            if(ImGui::IsMouseDoubleClicked(0)&&m_Ed->selected){
                if(e.type==Content::AssetType::Texture)
                    m_Ed->bindings[m_Ed->selected].spriteGuid=e.guid;
                else
                    m_Ed->bindings[m_Ed->selected].scriptGuid=e.guid;
            }
        }
        ImGui::PopID();
    }

    ImGui::TextDisabled("%d shown",shown);
    ImGui::End();
}

// ============ Script Editor MVP ============

void ScriptSandboxApp::OpenScriptEditor(const std::string& path) {
    m_Ed->scriptPath=path;
    std::ifstream f(path,std::ios::binary);
    if(!f.is_open()){AppendLog("[editor] cannot open: "+path);return;}
    std::string content((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
    size_t copyLen=content.size()<sizeof(m_Ed->scriptBuf)-1?content.size():sizeof(m_Ed->scriptBuf)-1;
    memcpy(m_Ed->scriptBuf,content.c_str(),copyLen);
    m_Ed->scriptBuf[copyLen]=0;m_Ed->scriptDirty=false;m_Ed->scriptPanelOpen=true;
}

void ScriptSandboxApp::DrawScriptEditor() {
    if(!m_Ed->scriptPanelOpen)return;
    ImGui::SetNextWindowSize(ImVec2(640,480),ImGuiCond_FirstUseEver);
    ImGui::Begin("Script Editor",&m_Ed->scriptPanelOpen);
    ImGui::Text("%s%s",m_Ed->scriptPath.c_str(),m_Ed->scriptDirty?" *":"");
    ImGui::Separator();
    ImGui::InputTextMultiline("##src",m_Ed->scriptBuf,sizeof(m_Ed->scriptBuf),
                              ImVec2(-1,-ImGui::GetFrameHeightWithSpacing()*2),
                              ImGuiInputTextFlags_AllowTabInput);
    if(ImGui::Button("Save")){
        std::ofstream f(m_Ed->scriptPath,std::ios::binary|std::ios::trunc);
        f.write(m_Ed->scriptBuf,strlen(m_Ed->scriptBuf));f.close();
        m_Ed->scriptDirty=false;AppendLog("[editor] saved");
    }
    ImGui::Separator();
    std::string lastErr=m_Player.GetLastError();
    if(lastErr.empty()){
        const auto* engine=m_Player.GetEngine();
        if(engine) lastErr=engine->GetLastError().message;
    }
    if(!lastErr.empty()){
        ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(1.f,.3f,.3f,1.f));
        ImGui::TextWrapped("Error: %s",lastErr.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

// ============ HUD Overlay ============

void ScriptSandboxApp::DrawHudOverlay() {
    const char*hud=Scripting::ScriptAPI::GetHudText();
    if(hud&&hud[0]){
        ImVec2 ds=ImGui::GetIO().DisplaySize;
        ImVec2 ts=ImGui::CalcTextSize(hud);
        ImGui::SetNextWindowPos(ImVec2((ds.x-ts.x)*.5f,ds.y*.08f));
        ImGui::SetNextWindowBgAlpha(.6f);
        ImGui::Begin("##hud",nullptr,
            ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|
            ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(.2f,1.f,.3f,1.f));
        ImGui::TextUnformatted(hud);ImGui::PopStyleColor();ImGui::End();
        Scripting::ScriptAPI::ClearHudText();
    }
}

// ============ OnImGui ============

void ScriptSandboxApp::DrawConsolePanel() {
    ImGui::Begin("Console");
    ImGui::Text("api=%.1f entities=%u sel=%u",
        Scripting::ScriptAPI::GetApiVersion(),
        Scripting::GameplayAPI::HandleCount(), m_Ed->selected);
    ImGui::Separator();
    ImGui::BeginChild("#log", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()),
                      false, ImGuiWindowFlags_HorizontalScrollbar);
    for (auto& line : m_Ed->scrollback)
        ImGui::TextUnformatted(line.c_str());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.f);
    ImGui::EndChild();
    bool exec = ImGui::InputText("##cmd", m_Ed->cmdBuf, sizeof(m_Ed->cmdBuf),
                                 ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    exec |= ImGui::Button("Run");
    if (exec && m_Ed->cmdBuf[0]) {
        AppendLog("> " + std::string(m_Ed->cmdBuf));
        if (m_Player.Execute(m_Ed->cmdBuf)) {
            AppendLog("[ok]");
        } else {
            std::string error = m_Player.GetLastError();
            if (error.empty()) {
                const auto* engine = m_Player.GetEngine();
                if (engine) error = engine->GetLastError().message;
            }
            AppendLog("[err] " + (error.empty() ? "script player not initialized" : error));
        }
        m_Ed->cmdBuf[0] = 0;
    }
    ImGui::End();
}

void ScriptSandboxApp::OnImGui() {
    DrawHierarchyPanel();
    DrawInspectorPanel();

    ImGui::Begin("Scene");
    if (ImGui::Button("Save Scene")) SaveScene();
    ImGui::SameLine();
    if (ImGui::Button("Load Scene")) LoadScene();
    ImGui::SameLine();
    if (ImGui::Button("New Scene")) NewScene();
    ImGui::Separator();
    ImGui::Text("WASD move | F5 reload | Restart restores saved scene");
    ImGui::End();

    DrawAssetBrowser();
    DrawConsolePanel();
    DrawScriptEditor();
    DrawHudOverlay();
}

void ScriptSandboxApp::SaveScene() {
    std::vector<Content::EntityContentBinding> ord;
    for(auto&o:m_Scene.GetObjects()){
        Content::EntityContentBinding b;
        for(auto&[h,eb]:m_Ed->bindings)
            if(Scripting::GameplayAPI::HandleGetName(h)==o->GetName()){b=eb;break;}
        ord.push_back(b);
    }
    auto snap=Content::CaptureScene(m_Scene,ord);
    if(Content::SaveSnapshotToFile(snap,m_Ed->sceneFile)&&
       m_Ed->registry->SaveManifest(m_Ed->manifestFile))
        AppendLog("[scene] saved "+std::to_string(snap.entities.size())+" entities");
    else AppendLog("[scene] SAVE FAILED");
}

void ScriptSandboxApp::LoadScene() {
    Content::SceneSnapshot snap;std::string err;
    if(!Content::LoadSnapshotFromFile(m_Ed->sceneFile,snap,err)){
        AppendLog("[scene] LOAD FAILED: "+err);return;}
    m_Ed->registry->LoadManifest(m_Ed->manifestFile);

    m_Player.Shutdown();
    for(auto&[h,b]:m_Ed->bindings)
        Scripting::GameplayAPI::HandleDestroy(h);
    m_Ed->bindings.clear();m_Scene.Clear();m_Ed->selected=0;
    Scripting::GameplayAPI::Reset();
    Scripting::GameplayAPI::SetScene(&m_Scene);
    if (g_inputOwner)
        Scripting::GameplayAPI::SetInputProvider(g_inputOwner.get());

    auto r=Content::InstantiateScene(snap,m_Scene,*m_TexMgr,*m_Ed->registry);
    if(!r.ok){AppendLog("[scene] FAILED");return;}

    for(size_t i=0;i<m_Scene.GetObjects().size();++i){
        auto h=Scripting::GameplayAPI::HandleAdopt(m_Scene.GetObjects()[i]);
        m_Ed->bindings[h]=r.bindings[i];
    }
    AppendLog("[scene] loaded "+std::to_string(snap.entities.size())+" entities");
}

} // namespace Engine::Sandbox
