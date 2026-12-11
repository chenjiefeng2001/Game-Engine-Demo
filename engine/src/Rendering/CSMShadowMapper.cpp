/**
 * @file CSMShadowMapper.cpp
 * @brief 级联阴影贴图 (CSM) 实现 — 分割 + Texel Snap + Frustum Culling
 *
 * 核心算法：
 *   1. 根据视锥体计算 4 个级联的远近裁剪面（对数/均匀混合分割）
 *   2. 对每个级联计算光源正交投影矩阵
 *   3. Texel Snap：将投影中心对齐到纹素边界，防止阴影边缘闪烁
 *   4. 生成 CSMUBOData 供着色器使用
 *
 * 使用方式：
 * @code
 *   CSMShadowMapper csm;
 *   csm.SetView(viewMatrix, projMatrix);
 *   csm.SetLight(direction, position);
 *   csm.CalculateCascades(heplerFrustum[0..7]);
 *
 *   // 获取 GPU 数据
 *   const auto& csmData = csm.GetCSMData();
 *   // 上传到 UBO
 * @endcode
 */

#include "Engine/Rendering/CSMShadowMapper.h"

// CSMShadowMapper now lives in Engine/Rendering/CSMShadowMapper.h;
// this TU remains so the build's explicit source list stays stable.
