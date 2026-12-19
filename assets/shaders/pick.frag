#version 460 core
// 拾取 Pass Fragment Shader
// 将 Entity ID 写入 layout(location=1) 的拾取纹理
layout(location = 1) out int EntityID;

// 9.330: per-instance pick ID (flat varying from pick/mesh_pick vertex shaders)
flat in int v_EntityID;

void main() {
    EntityID = v_EntityID;
}