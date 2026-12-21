#include "Engine/Rendering/TextRenderer.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include <glad/gl.h>
#include <iostream>
#include <vector>
#include <algorithm>

// FreeType 引入
#include <ft2build.h>
#include FT_FREETYPE_H

namespace Engine {

TextRenderer::TextRenderer() {}

TextRenderer::~TextRenderer() {
    if (m_Face) FT_Done_Face(m_Face);
    if (m_FT)   FT_Done_FreeType(m_FT);
    if (m_FontTextureID) {
        // 析构时可能无有效 GL 上下文，标记等待自动清理
        m_FontTextureID = 0;
    }
}

bool TextRenderer::Initialize(IRenderContext& context) {
    auto& gl = static_cast<OpenGLContext&>(context).GetGL();    
    m_GLContext = &gl;

    // 默认屏幕尺寸（实际值通过 UpdateScreenSize 设置）
    m_ScreenWidth = 1280;
    m_ScreenHeight = 720;

    // 1. 初始化 FreeType
    if (FT_Init_FreeType(&m_FT)) {
        std::cerr << "[TextRenderer] ERROR: Failed to init FreeType Library\n";
        return false;
    }

    // 2. 加载字体文件
    // Windows: 微软雅黑；Linux/Mac 需相应调整
    const char* fontPaths[] = {
        "C:/Windows/Fonts/msyh.ttc",       // Windows 10/11 微软雅黑
        "C:/Windows/Fonts/msyh.ttf",        // 备选
        "C:/Windows/Fonts/simhei.ttf",      // 黑体
        "C:/Windows/Fonts/arial.ttf",       // Arial (纯英文)
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc", // Linux
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", // Linux (fonts-noto-cjk)
        "/System/Library/Fonts/PingFang.ttc", // macOS
    };

    bool fontLoaded = false;
    for (auto path : fontPaths) {
        if (FT_New_Face(m_FT, path, 0, &m_Face) == 0) {
            fontLoaded = true;
            std::cout << "[TextRenderer] Loaded font: " << path << "\n";
            break;
        }
    }

    if (!fontLoaded) {
        std::cerr << "[TextRenderer] ERROR: No font found! Text will not render.\n";
        // 继续运行，不崩溃
        return true;
    }

    // 设置基础像素大小（用于高质量位图渲染）
    FT_Set_Pixel_Sizes(m_Face, 0, kBaseFontSize);

    // 3. 创建空的 1024x1024 GL_RED 动态图集纹理
    gl.GenTextures(1, &m_FontTextureID);
    gl.BindTexture(GL_TEXTURE_2D, m_FontTextureID);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_R8, m_AtlasWidth, m_AtlasHeight, 0,
                   GL_RED, GL_UNSIGNED_BYTE, nullptr);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.BindTexture(GL_TEXTURE_2D, 0);

    return true;
}

// ─── 帧级合批 ───
void TextRenderer::BeginTextBatch(IPrimitiveBatch& batch) {
    m_BatchTarget = &batch;
    // 帧级计数从这里归零：EndTextBatch 只报告本帧真实发生的提交次数。
    m_FrameQuadCount = 0;
    m_LastFrameSubmitCount = 0;
}

void TextRenderer::EndTextBatch() {
    IPrimitiveBatch* target = m_BatchTarget;
    m_BatchTarget = nullptr;
    if (!target) return;
    if (m_FrameQuadCount == 0) return; // 本帧没有任何字形：不提交，也不计入 DrawCall

    // 整帧文本在此一次性提交：N 行文本 / N 个字形 = 1 次 DrawElements。
    target->Commit();
    m_LastFrameSubmitCount = 1;
}

// ─── UTF-8 解码 ───
std::vector<uint32> TextRenderer::DecodeUTF8(const std::string& text) {
    std::vector<uint32> result;
    size_t i = 0;
    while (i < text.length()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        uint32 codePoint = 0;
        int bytes = 0;

        if (c <= 0x7F) {
            codePoint = c;
            bytes = 1;
        } else if ((c & 0xE0) == 0xC0) {
            codePoint = c & 0x1F;
            bytes = 2;
        } else if ((c & 0xF0) == 0xE0) {
            codePoint = c & 0x0F;
            bytes = 3;
        } else if ((c & 0xF8) == 0xF0) {
            codePoint = c & 0x07;
            bytes = 4;
        } else {
            // 无效起始字节，跳过
            i++;
            continue;
        }

        // 解码后续字节
        for (int j = 1; j < bytes; ++j) {
            if (i + j < text.length()) {
                codePoint = (codePoint << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3F);
            }
        }
        result.push_back(codePoint);
        i += bytes;
    }
    return result;
}

// ─── 字形动态加载 ───
void TextRenderer::LoadGlyph(uint32 codePoint) {
    if (m_Glyphs.count(codePoint)) return; // 已加载
    if (!m_Face) return; // 无字体文件

    auto& gl = *static_cast<GladGLContext*>(m_GLContext);

    // 渲染字形到位图
    if (FT_Load_Char(m_Face, codePoint, FT_LOAD_RENDER)) {
        return; // 加载失败（字符不存在）
    }

    FT_Bitmap* bitmap = &m_Face->glyph->bitmap;

    // 检查图集是否需要换行
    if (m_AtlasX + static_cast<int>(bitmap->width) > m_AtlasWidth) {
        m_AtlasX = 0;
        m_AtlasY += m_MaxRowHeight + 1; // 1 像素间距
        m_MaxRowHeight = 0;
    }
    // 图集耗尽：显式记录（不再静默丢字），并把状态暴露给调用方用于 HUD/日志告警。
    if (m_AtlasY + static_cast<int>(bitmap->rows) > m_AtlasHeight) {
        m_AtlasFull = true;
        ++m_DroppedGlyphCount;
        return;
    }

    // 上传字形像素到 GPU
    gl.BindTexture(GL_TEXTURE_2D, m_FontTextureID);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1); // FreeType 位图是 1 字节对齐
    if (bitmap->width > 0 && bitmap->rows > 0 && bitmap->buffer) {
        gl.TexSubImage2D(GL_TEXTURE_2D, 0,
                          m_AtlasX, m_AtlasY,
                          bitmap->width, bitmap->rows,
                          GL_RED, GL_UNSIGNED_BYTE,
                          bitmap->buffer);
    }
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4); // 恢复默认
    gl.BindTexture(GL_TEXTURE_2D, 0);

    // 记录字形信息
    GlyphInfo info;
    info.u0 = static_cast<float>(m_AtlasX) / m_AtlasWidth;
    info.v0 = static_cast<float>(m_AtlasY) / m_AtlasHeight;
    info.u1 = static_cast<float>(m_AtlasX + bitmap->width) / m_AtlasWidth;
    info.v1 = static_cast<float>(m_AtlasY + bitmap->rows) / m_AtlasHeight;
    info.width   = static_cast<float>(bitmap->width);
    info.height  = static_cast<float>(bitmap->rows);
    info.bearingX = static_cast<float>(m_Face->glyph->bitmap_left);
    info.bearingY = static_cast<float>(m_Face->glyph->bitmap_top);
    info.advance = static_cast<float>(m_Face->glyph->advance.x >> 6); // 1/64 像素 → 像素

    m_Glyphs[codePoint] = info;

    // 更新图集分配
    m_AtlasX += bitmap->width + 1; // 1 像素间隙
    if (static_cast<int>(bitmap->rows) > m_MaxRowHeight)
        m_MaxRowHeight = bitmap->rows;
}

// ─── 字距 ───
float TextRenderer::GetKerning(uint32 leftCodePoint, uint32 rightCodePoint) {
    if (!m_Face) return 0.0f;
    const uint64 pairKey =
        (static_cast<uint64>(leftCodePoint) << 32) | static_cast<uint32>(rightCodePoint);

    auto it = m_KerningPairs.find(pairKey);
    if (it != m_KerningPairs.end()) return it->second;

    FT_UInt leftIndex  = FT_Get_Char_Index(m_Face, leftCodePoint);
    FT_UInt rightIndex = FT_Get_Char_Index(m_Face, rightCodePoint);

    float kerning = 0.0f;
    FT_Vector delta{};
    if (leftIndex && rightIndex &&
        FT_Get_Kerning(m_Face, leftIndex, rightIndex, FT_KERNING_DEFAULT, &delta) == 0) {
        kerning = static_cast<float>(delta.x) / 64.0f;   // 26.6 定点 → 像素
    }

    m_KerningPairs.emplace(pairKey, kerning);
    return kerning;
}

float TextRenderer::MeasureLine(const std::vector<uint32>& chars, float scale) {
    float width = 0.0f;
    bool hasPrev = false;
    uint32 prev = 0;
    for (uint32 c : chars) {
        LoadGlyph(c);
        auto it = m_Glyphs.find(c);
        if (it == m_Glyphs.end()) {
            prev = c;
            hasPrev = true;
            continue;
        }
        if (hasPrev) width += GetKerning(prev, c) * scale;
        width += it->second.advance * scale;
        prev = c;
        hasPrev = true;
    }
    return width;
}

Vec2 TextRenderer::MeasureText(const std::string& text, float fontSize) {
    std::vector<uint32> chars = DecodeUTF8(text);
    float scale = fontSize / static_cast<float>(kBaseFontSize);
    float width = 0.0f;
    for (uint32 c : chars) {
        LoadGlyph(c);
        auto it = m_Glyphs.find(c);
        if (it != m_Glyphs.end()) {
            width += it->second.advance * scale;
        }
    }
    return Vec2(width, fontSize);
}

void TextRenderer::NormalizeCoords(float& x, float& y, CoordSpace space) const {
    switch (space) {
        case CoordSpace::Normalized:
            break;
        case CoordSpace::Relative:
            x = x * 2.0f - 1.0f;
            y = y * 2.0f - 1.0f;
            break;
        case CoordSpace::Screen:
            x = (x / m_ScreenWidth) * 2.0f - 1.0f;
            y = 1.0f - (y / m_ScreenHeight) * 2.0f;
            break;
    }
}

// ─── 字形运行（唯一的顶点发射点，不提交） ───
void TextRenderer::EmitGlyphRun(IPrimitiveBatch& batch, const std::vector<uint32>& chars,
                                float startX, float baselineY,
                                const TextConfig& cfg, float scale) {
    float cursorX = startX;
    bool hasPrev = false;
    uint32 prev = 0;

    for (uint32 c : chars) {
        LoadGlyph(c);
        auto it = m_Glyphs.find(c);
        if (it == m_Glyphs.end()) {
            prev = c;
            hasPrev = true;
            continue;
        }

        const GlyphInfo& info = it->second;

        // 字距：只在同一行内、两个字形都存在时应用（行首不应用）。
        if (hasPrev) cursorX += GetKerning(prev, c) * scale;

        // 计算像素位置（FreeType 原点在基线）
        float xpos = cursorX + info.bearingX * scale;
        // Y：基准线在(cursorY + baseline)，bearingY 向上为正。
        // 屏幕 Y 向下为正，所以实际像素 y = cursorY + (kBaseFontSize - bearingY) * scale
        float ypos = baselineY + (static_cast<float>(kBaseFontSize) - info.bearingY) * scale;

        float w = info.width * scale;
        float h = info.height * scale;

        // 生成四边形顶点（像素坐标）
        Vec3 corners[4] = {
            Vec3(xpos,       ypos + h, 0), // 左下
            Vec3(xpos,       ypos,     0), // 左上
            Vec3(xpos + w,   ypos,     0), // 右上
            Vec3(xpos + w,   ypos + h, 0), // 右下
        };
        Vec2 uvs[4] = {
            {info.u0, info.v1}, // 左下
            {info.u0, info.v0}, // 左上
            {info.u1, info.v0}, // 右上
            {info.u1, info.v1}, // 右下
        };

        uint32 base = batch.GetVertexCount();
        for (int j = 0; j < 4; ++j) {
            batch.Vertex(corners[j], Vec3(0, 0, 1), uvs[j], cfg.color);
        }
        batch.Index(base);
        batch.Index(base + 1);
        batch.Index(base + 2);
        batch.Index(base);
        batch.Index(base + 2);
        batch.Index(base + 3);
        ++m_FrameQuadCount;

        cursorX += info.advance * scale;
        prev = c;
        hasPrev = true;
    }
}

void TextRenderer::DrawText(IPrimitiveBatch& batch, const std::string& text,
                             float x, float y, const TextConfig& cfg) {
    if (text.empty() || !m_FontTextureID || !m_Face) return;

    std::vector<uint32> chars = DecodeUTF8(text);
    float scale = cfg.fontSize / static_cast<float>(kBaseFontSize);

    // ── 坐标变换 ──
    float nx = x, ny = y;
    // 如果使用归一化坐标或相对坐标，转换到像素
    if (cfg.space == CoordSpace::Normalized) {
        nx = (x + 1.0f) * 0.5f * m_ScreenWidth;
        ny = (1.0f - y) * 0.5f * m_ScreenHeight; // NDC Y 翻转
    } else if (cfg.space == CoordSpace::Relative) {
        nx = x * m_ScreenWidth;
        ny = y * m_ScreenHeight;
    }
    // Screen 空间：直接使用像素坐标

    // ── 对齐处理（含字距的精确宽度） ──
    float startX = nx;
    if (cfg.align == TextAlign::Center || cfg.align == TextAlign::Right) {
        const float totalWidth = MeasureLine(chars, scale);
        if (cfg.align == TextAlign::Center) startX -= totalWidth * 0.5f;
        else if (cfg.align == TextAlign::Right) startX -= totalWidth;
    }

    // ── 发射字形 ──
    EmitGlyphRun(batch, chars, startX, ny, cfg, scale);

    // 注意：**不在此提交**。整帧文本由 BeginTextBatch/EndTextBatch 统一提交。
}

void TextRenderer::DrawTextMultiline(IPrimitiveBatch& batch, const std::string& text,
                                      float x, float y, float maxWidth,
                                      const TextConfig& cfg) {
    if (text.empty()) return;
    if (!m_FontTextureID || !m_Face) return;

    std::vector<uint32> chars = DecodeUTF8(text);
    float scale = cfg.fontSize / static_cast<float>(kBaseFontSize);
    float lineHeight = cfg.fontSize * cfg.lineSpacing;

    // ── 坐标变换（与 DrawText 一致） ──
    float nx = x, ny = y;
    if (cfg.space == CoordSpace::Normalized) {
        nx = (x + 1.0f) * 0.5f * m_ScreenWidth;
        ny = (1.0f - y) * 0.5f * m_ScreenHeight;
    } else if (cfg.space == CoordSpace::Relative) {
        nx = x * m_ScreenWidth;
        ny = y * m_ScreenHeight;
    }

    // ── 断行：显式 '\n' + maxWidth 自动换行（CJK 允许逐字断，拉丁尽量在空格处断） ──
    std::vector<std::vector<uint32>> lines;
    std::vector<uint32> line;
    float lineWidth = 0.0f;
    uint32 prevInLine = 0;
    bool hasPrevInLine = false;

    auto advanceOf = [&](uint32 c) -> float {
        LoadGlyph(c);
        auto it = m_Glyphs.find(c);
        return (it == m_Glyphs.end()) ? 0.0f : it->second.advance * scale;
    };
    auto pushLine = [&]() {
        lines.push_back(line);
        line.clear();
        lineWidth = 0.0f;
        hasPrevInLine = false;
        prevInLine = 0;
    };

    for (size_t i = 0; i < chars.size(); ++i) {
        uint32 c = chars[i];

        if (c == '\n') {
            pushLine();
            continue;
        }

        // 行首空白直接吞掉（换行后残留的空格不要浮动一格）
        if (line.empty() && (c == ' ' || c == '\t')) continue;

        float tokenWidth = advanceOf(c);
        if (hasPrevInLine) tokenWidth += GetKerning(prevInLine, c) * scale;

        if (maxWidth > 0.0f && !line.empty() && (lineWidth + tokenWidth) > maxWidth) {
            // 拉丁文本优先在最近的空格处断开；CJK 无空格时逐字断。
            size_t breakAt = line.size();
            for (size_t k = line.size(); k > 0; --k) {
                if (line[k - 1] == ' ' || line[k - 1] == '\t') { breakAt = k - 1; break; }
            }
            if (breakAt == 0 || breakAt == line.size()) {
                // 没有可用空格：整行已满，直接换行（CJK 逐字断的行在这里成立）
                pushLine();
            } else {
                std::vector<uint32> carry(line.begin() + static_cast<ptrdiff_t>(breakAt + 1), line.end());
                line.resize(breakAt);
                lines.push_back(line);
                line = carry;
                lineWidth = 0.0f;
                hasPrevInLine = false;
                for (uint32 cc : line) {
                    if (hasPrevInLine) lineWidth += GetKerning(prevInLine, cc) * scale;
                    lineWidth += advanceOf(cc);
                    prevInLine = cc;
                    hasPrevInLine = true;
                }
            }
        }

        line.push_back(c);
        lineWidth += tokenWidth;
        prevInLine = c;
        hasPrevInLine = true;
    }
    // 尾行（含以 '\n' 结尾产生的空行不重复追加）
    if (!line.empty()) lines.push_back(line);

    // ── 逐行发射（同一批次内累积，绝不递归调用会提交的路径） ──
    float cursorY = ny;
    for (const auto& oneLine : lines) {
        float startX = nx;
        if (cfg.align == TextAlign::Center || cfg.align == TextAlign::Right) {
            const float lineW = MeasureLine(oneLine, scale);
            if (cfg.align == TextAlign::Center) startX -= lineW * 0.5f;
            else if (cfg.align == TextAlign::Right) startX -= lineW;
        }
        EmitGlyphRun(batch, oneLine, startX, cursorY, cfg, scale);
        cursorY += lineHeight;
    }
}

} // namespace Engine
