#pragma once

/**
 * @file D3D12ShaderRegistry.h
 * @brief D3D12 着色器注册表：StringID -> 已编译 DXBC 字节码
 *
 * 与 Vulkan 的 ShaderRegistry 平行，但存储的是 D3DCompile 产出的 DXBC，
 * 不是 SPIR-V。禁止把 SPIR-V 转换后当 DXIL 使用（项目 ADR 已废弃该路线）。
 *
 * 注册名必须与 PSO 描述符里的 StringID::Runtime(name) / SID(name) 完全一致，
 * 因为 StringID 是单向 FNV-1a 哈希，无法从 ID 反解名称。
 */

#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RenderResources/ShaderStage.h"
#include "Engine/Core/StringID.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct D3D12_SHADER_BYTECODE;

namespace Engine {
namespace RHI {

class D3D12ShaderRegistry {
public:
    static D3D12ShaderRegistry& Get();

    /** 立即把 HLSL 源码编译为 DXBC 并按名称注册；失败返回 false。 */
    bool RegisterHlsl(const std::string& name, ShaderStageType stage,
                      const std::string& source);

    /** 直接注册已编译字节码（离线 DXC/fxc 产物）。 */
    bool RegisterBytecode(const std::string& name, ShaderStageType stage,
                          const void* data, size_t size);

    /**
     * 按 PSO 描述符中的 StringID 查找。未注册时返回内建兜底着色器
     * （POSITION+COLOR 直通 VS / 返回 COLOR 的 PS / 空 CS），
     * 保证任何合法 PSO 描述符都能得到可用管线。
     */
    const D3D12_SHADER_BYTECODE* Find(StringID id, ShaderStageType stage) const;

    size_t Count() const noexcept;

private:
    struct Key {
        uint64_t id;
        uint8_t stage;
        bool operator==(const Key& o) const noexcept { return id == o.id && stage == o.stage; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const noexcept {
            return std::hash<uint64_t>{}(k.id) ^ (static_cast<size_t>(k.stage) << 56);
        }
    };

    D3D12ShaderRegistry() = default;

    bool RegisterCompiled(const std::string& name, ShaderStageType stage,
                          std::vector<uint8_t>&& bytes);
    void EnsureFallbacks() const;

    std::unordered_map<Key, std::vector<uint8_t>, KeyHash> m_Shaders;
    mutable std::vector<uint8_t> m_FallbackVS;
    mutable std::vector<uint8_t> m_FallbackPS;
    mutable std::vector<uint8_t> m_FallbackCS;
    mutable bool m_FallbacksReady = false;
};

/** 便捷自由函数，导出给沙盒/工具在启动时注册自定义 HLSL。 */
bool RegisterD3D12Shader(const std::string& name, ShaderStageType stage,
                         const std::string& hlslSource);

} // namespace RHI
} // namespace Engine
