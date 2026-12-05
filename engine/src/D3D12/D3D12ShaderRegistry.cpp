/**
 * @file D3D12ShaderRegistry.cpp
 * @brief HLSL -> DXBC 运行时编译与 StringID 注册表
 *
 * 使用 Windows SDK 的 d3dcompiler（d3dcompiler.lib / d3dcompiler.dll），
 * 目标 SM5.1 —— D3D12 Feature Level 11_0/12_0 都接受该字节码。
 * 不做 SPIR-V -> DXIL 转换；这是项目文档明确废弃的路线。
 */

#include "Engine/Core/RHI/D3D12ShaderRegistry.h"
#include "Engine/Core/Log.h"

#define D3D12MA_D3D12_HEADERS_ALONE 1
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl.h>

#pragma comment(lib, "d3dcompiler.lib")

namespace Engine {
namespace RHI {
namespace {

const char* StageTarget(ShaderStageType stage) noexcept {
    switch (stage) {
        case ShaderStageType::Vertex:   return "vs_5_1";
        case ShaderStageType::Fragment: return "ps_5_1";
        case ShaderStageType::Geometry: return "gs_5_1";
        case ShaderStageType::Compute:  return "cs_5_1";
        default:                        return nullptr;
    }
}

bool CompileHlsl(const std::string& source, ShaderStageType stage,
                 std::vector<uint8_t>& out, std::string* why) {
    const char* target = StageTarget(stage);
    if (!target) {
        if (why) *why = "unsupported shader stage";
        return false;
    }

    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    Microsoft::WRL::ComPtr<ID3DBlob> errors;
    const UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    const HRESULT hr = D3DCompile(
        source.data(), source.size(), nullptr, nullptr, nullptr,
        "main", target, flags, 0, &blob, &errors);

    if (FAILED(hr) || !blob) {
        if (why) {
            *why = errors && errors->GetBufferPointer()
                ? static_cast<const char*>(errors->GetBufferPointer())
                : "D3DCompile failed";
        }
        return false;
    }

    const auto* begin = static_cast<const uint8_t*>(blob->GetBufferPointer());
    out.assign(begin, begin + blob->GetBufferSize());
    return true;
}

const char* kFallbackVS = R"hlsl(
struct VSIn  { float3 pos : POSITION; float4 color : COLOR; };
struct VSOut { float4 pos : SV_POSITION; float4 color : COLOR; };
VSOut main(VSIn input) {
    VSOut output;
    output.pos = float4(input.pos, 1.0f);
    output.color = input.color;
    return output;
}
)hlsl";

const char* kFallbackPS = R"hlsl(
struct VSOut { float4 pos : SV_POSITION; float4 color : COLOR; };
float4 main(VSOut input) : SV_Target { return input.color; }
)hlsl";

const char* kFallbackCS = R"hlsl(
[numthreads(64, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID) { }
)hlsl";

} // namespace

D3D12ShaderRegistry& D3D12ShaderRegistry::Get() {
    static D3D12ShaderRegistry registry;
    return registry;
}

bool D3D12ShaderRegistry::RegisterHlsl(
    const std::string& name, ShaderStageType stage, const std::string& source) {
    std::vector<uint8_t> bytes;
    std::string why;
    if (!CompileHlsl(source, stage, bytes, &why)) {
        Log::Error("[D3D12] shader '{}' compile failed: {}", name, why);
        return false;
    }
    return RegisterCompiled(name, stage, std::move(bytes));
}

bool D3D12ShaderRegistry::RegisterBytecode(
    const std::string& name, ShaderStageType stage, const void* data, size_t size) {
    if (!data || size == 0) return false;
    const auto* bytes = static_cast<const uint8_t*>(data);
    return RegisterCompiled(name, stage, std::vector<uint8_t>(bytes, bytes + size));
}

bool D3D12ShaderRegistry::RegisterCompiled(
    const std::string& name, ShaderStageType stage, std::vector<uint8_t>&& bytes) {
    if (bytes.empty()) return false;
    m_Shaders[Key{StringID::Runtime(name).Value(), static_cast<uint8_t>(stage)}]
        = std::move(bytes);
    return true;
}

void D3D12ShaderRegistry::EnsureFallbacks() const {
    if (m_FallbacksReady) return;
    std::string why;
    if (!CompileHlsl(kFallbackVS, ShaderStageType::Vertex, m_FallbackVS, &why)
        || !CompileHlsl(kFallbackPS, ShaderStageType::Fragment, m_FallbackPS, &why)
        || !CompileHlsl(kFallbackCS, ShaderStageType::Compute, m_FallbackCS, &why)) {
        Log::Error("[D3D12] fallback shader compilation failed: {}", why);
    }
    m_FallbacksReady = true;
}

const D3D12_SHADER_BYTECODE* D3D12ShaderRegistry::Find(
    StringID id, ShaderStageType stage) const {
    if (stage != ShaderStageType::Vertex
        && stage != ShaderStageType::Fragment
        && stage != ShaderStageType::Compute) {
        return nullptr;
    }

    const auto found = m_Shaders.find(
        Key{id.Value(), static_cast<uint8_t>(stage)});
    const std::vector<uint8_t>* bytes = found != m_Shaders.end() ? &found->second : nullptr;

    if (!bytes) {
        EnsureFallbacks();
        switch (stage) {
            case ShaderStageType::Vertex:   bytes = &m_FallbackVS; break;
            case ShaderStageType::Fragment: bytes = &m_FallbackPS; break;
            case ShaderStageType::Compute:  bytes = &m_FallbackCS; break;
            default: return nullptr;
        }
    }
    if (bytes->empty()) return nullptr;

    static thread_local D3D12_SHADER_BYTECODE bytecodes[3] = {};
    const size_t slot = stage == ShaderStageType::Vertex ? 0
        : stage == ShaderStageType::Fragment ? 1 : 2;
    auto& bc = bytecodes[slot];
    bc.pShaderBytecode = bytes->data();
    bc.BytecodeLength = bytes->size();
    return &bc;
}

size_t D3D12ShaderRegistry::Count() const noexcept { return m_Shaders.size(); }

bool RegisterD3D12Shader(
    const std::string& name, ShaderStageType stage, const std::string& hlslSource) {
    return D3D12ShaderRegistry::Get().RegisterHlsl(name, stage, hlslSource);
}

} // namespace RHI
} // namespace Engine
