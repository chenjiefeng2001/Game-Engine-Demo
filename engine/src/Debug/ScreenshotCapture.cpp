#include "Engine/Debug/ScreenshotCapture.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace {

uint32_t Crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
    static const auto table = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc;
}

uint32_t Adler32Update(uint32_t adler, const uint8_t* data, size_t len) {
    uint32_t a = adler & 0xFFFFu;
    uint32_t b = (adler >> 16) & 0xFFFFu;
    for (size_t i = 0; i < len; ++i) {
        a += data[i];
        if (a >= 65521u) a -= 65521u;
        b += a;
        if (b >= 65521u) b -= 65521u;
    }
    return (b << 16) | a;
}

void WriteU32BE(std::ofstream& f, uint32_t v) {
    const char bytes[4] = {
        static_cast<char>((v >> 24) & 0xFFu),
        static_cast<char>((v >> 16) & 0xFFu),
        static_cast<char>((v >> 8) & 0xFFu),
        static_cast<char>(v & 0xFFu),
    };
    f.write(bytes, sizeof(bytes));
}

void WritePngChunk(std::ofstream& f, const char type[4], const uint8_t* data,
                   size_t len) {
    WriteU32BE(f, static_cast<uint32_t>(len));
    uint32_t crc = 0xFFFFFFFFu;
    const auto* typeBytes = reinterpret_cast<const uint8_t*>(type);
    f.write(type, 4);
    crc = Crc32Update(crc, typeBytes, 4);
    if (len > 0 && data != nullptr) {
        f.write(reinterpret_cast<const char*>(data),
                static_cast<std::streamsize>(len));
        crc = Crc32Update(crc, data, len);
    }
    WriteU32BE(f, crc ^ 0xFFFFFFFFu);
}

bool WritePngFile(const std::string& path, int width, int height,
                  const std::vector<uint8_t>& pixels) {
    if (width <= 0 || height <= 0) return false;
    const size_t stride = static_cast<size_t>(width) * 3u;
    const size_t rowLen = 1u + stride;  // filter byte + RGB
    if (pixels.size() < stride * static_cast<size_t>(height)) return false;

    std::ofstream f(path, std::ios::binary);
    if (!f) return false;

    static const uint8_t kSignature[8] = {0x89, 0x50, 0x4E, 0x47,
                                          0x0D, 0x0A, 0x1A, 0x0A};
    f.write(reinterpret_cast<const char*>(kSignature), sizeof(kSignature));

    uint8_t ihdr[13] = {};
    ihdr[0] = static_cast<uint8_t>((width >> 24) & 0xFF);
    ihdr[1] = static_cast<uint8_t>((width >> 16) & 0xFF);
    ihdr[2] = static_cast<uint8_t>((width >> 8) & 0xFF);
    ihdr[3] = static_cast<uint8_t>(width & 0xFF);
    ihdr[4] = static_cast<uint8_t>((height >> 24) & 0xFF);
    ihdr[5] = static_cast<uint8_t>((height >> 16) & 0xFF);
    ihdr[6] = static_cast<uint8_t>((height >> 8) & 0xFF);
    ihdr[7] = static_cast<uint8_t>(height & 0xFF);
    ihdr[8] = 8;  // bit depth
    ihdr[9] = 2;  // color type: truecolor RGB
    WritePngChunk(f, "IHDR", ihdr, sizeof(ihdr));

    const size_t rows = static_cast<size_t>(height);
    // Each scanline is split into DEFLATE stored blocks of at most 65535
    // bytes so arbitrarily wide screenshots remain encodable.
    constexpr size_t kMaxStoredBlock = 65535u;
    const size_t blocksPerRow = (rowLen + kMaxStoredBlock - 1u) /
                                kMaxStoredBlock;
    const size_t idatLen =
        2u + rows * (rowLen + 5u * blocksPerRow) + 4u;
    if (idatLen > 0x7FFFFFFFu) return false;
    WriteU32BE(f, static_cast<uint32_t>(idatLen));

    uint32_t crc = 0xFFFFFFFFu;
    uint32_t adler = 1u;
    const auto writeCrc = [&](const uint8_t* data, size_t len) {
        f.write(reinterpret_cast<const char*>(data),
                static_cast<std::streamsize>(len));
        crc = Crc32Update(crc, data, len);
    };
    const auto writeRaw = [&](const uint8_t* data, size_t len) {
        f.write(reinterpret_cast<const char*>(data),
                static_cast<std::streamsize>(len));
        crc = Crc32Update(crc, data, len);
        adler = Adler32Update(adler, data, len);
    };

    const char idatType[4] = {'I', 'D', 'A', 'T'};
    writeCrc(reinterpret_cast<const uint8_t*>(idatType), 4);

    const uint8_t zlibHeader[2] = {0x78, 0x01};  // CMF/FLG, FCHECK valid
    writeCrc(zlibHeader, sizeof(zlibHeader));

    for (int y = height - 1; y >= 0; --y) {
        const uint8_t* row =
            pixels.data() + static_cast<size_t>(y) * stride;
        size_t offset = 0;
        while (offset < rowLen) {
            const size_t chunk =
                (std::min)(rowLen - offset, kMaxStoredBlock);
            const bool finalBlock =
                (y == 0 && offset + chunk == rowLen);
            const uint16_t blockLen = static_cast<uint16_t>(chunk);
            const uint16_t blockNLen = static_cast<uint16_t>(~blockLen);
            const uint8_t blockHeader[5] = {
                static_cast<uint8_t>(finalBlock ? 0x01 : 0x00),  // BFINAL + stored
                static_cast<uint8_t>(blockLen & 0xFF),
                static_cast<uint8_t>((blockLen >> 8) & 0xFF),
                static_cast<uint8_t>(blockNLen & 0xFF),
                static_cast<uint8_t>((blockNLen >> 8) & 0xFF),
            };
            writeCrc(blockHeader, sizeof(blockHeader));
            if (offset == 0) {
                const uint8_t filterByte = 0;  // PNG filter type None
                writeRaw(&filterByte, 1);
                if (chunk > 1) writeRaw(row, chunk - 1);
            } else {
                writeRaw(row + (offset - 1), chunk);
            }
            offset += chunk;
        }
    }
    const uint8_t adlerBytes[4] = {
        static_cast<uint8_t>((adler >> 24) & 0xFF),
        static_cast<uint8_t>((adler >> 16) & 0xFF),
        static_cast<uint8_t>((adler >> 8) & 0xFF),
        static_cast<uint8_t>(adler & 0xFF),
    };
    writeCrc(adlerBytes, sizeof(adlerBytes));
    WriteU32BE(f, crc ^ 0xFFFFFFFFu);

    WritePngChunk(f, "IEND", nullptr, 0);
    return f.good();
}

bool HasPngExtension(const std::string& path) {
    const size_t sep = path.find_last_of("/\\");
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos ||
        (sep != std::string::npos && dot < sep)) {
        return false;
    }
    const std::string ext = path.substr(dot);
    return ext.size() == 4 && ext[0] == '.' &&
           (ext[1] == 'p' || ext[1] == 'P') &&
           (ext[2] == 'n' || ext[2] == 'N') &&
           (ext[3] == 'g' || ext[3] == 'G');
}

} // namespace

namespace Engine {

// ============================================================
// 静态辅助
// ============================================================

std::mutex& ScreenshotCapture::Mutex() {
    static std::mutex m;
    return m;
}

ScreenshotCapture::Frame& ScreenshotCapture::LastFrame() {
    static Frame f;
    return f;
}

// ============================================================
// 写入
// ============================================================

void ScreenshotCapture::CaptureFrame(int width, int height,
                                     const uint8_t* pixels, int channels) {
    if (width <= 0 || height <= 0 || !pixels) return;

    std::lock_guard lock(Mutex());
    auto& frame = LastFrame();

    frame.width  = width;
    frame.height = height;

    size_t srcStride = static_cast<size_t>(width) * static_cast<size_t>(channels);
    size_t dstStride = static_cast<size_t>(width) * 3;  // 统一存 RGB

    frame.pixels.resize(dstStride * static_cast<size_t>(height));

    if (channels == 3) {
        // RGB → RGB 直接拷贝
        std::memcpy(frame.pixels.data(), pixels, dstStride * static_cast<size_t>(height));
    } else if (channels == 4) {
        // RGBA → RGB 去除 A 通道
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                size_t srcIdx = static_cast<size_t>(y) * srcStride + static_cast<size_t>(x) * 4;
                size_t dstIdx = static_cast<size_t>(y) * dstStride + static_cast<size_t>(x) * 3;
                frame.pixels[dstIdx + 0] = pixels[srcIdx + 0];
                frame.pixels[dstIdx + 1] = pixels[srcIdx + 1];
                frame.pixels[dstIdx + 2] = pixels[srcIdx + 2];
            }
        }
    }
    // 其他通道数 — 忽略
}

// ============================================================
// 读取
// ============================================================

std::string ScreenshotCapture::EnsureTgaExtension(const std::string& path) {
    if (path.empty()) return path;
    const size_t sep = path.find_last_of("/\\");
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos ||
        (sep != std::string::npos && dot < sep)) {
        return path + ".tga";
    }
    const std::string ext = path.substr(dot);
    if (ext.size() == 4 && ext[0] == '.' &&
        (ext[1] == 't' || ext[1] == 'T') &&
        (ext[2] == 'g' || ext[2] == 'G') &&
        (ext[3] == 'a' || ext[3] == 'A')) {
        return path;
    }
    return path.substr(0, dot) + ".tga";
}

std::string ScreenshotCapture::ResolveScreenshotPath(const std::string& path) {
    if (path.empty()) return path;
    const size_t sep = path.find_last_of("/\\");
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos &&
        (sep == std::string::npos || dot > sep)) {
        const std::string ext = path.substr(dot);
        if (ext.size() == 4 && ext[0] == '.') {
            const bool png = (ext[1] == 'p' || ext[1] == 'P') &&
                             (ext[2] == 'n' || ext[2] == 'N') &&
                             (ext[3] == 'g' || ext[3] == 'G');
            const bool tga = (ext[1] == 't' || ext[1] == 'T') &&
                             (ext[2] == 'g' || ext[2] == 'G') &&
                             (ext[3] == 'a' || ext[3] == 'A');
            if (png || tga) return path;
        }
    }
    return EnsureTgaExtension(path);
}

bool ScreenshotCapture::SaveLastFrame(const std::string& path) {
    std::lock_guard lock(Mutex());
    const auto& frame = LastFrame();
    if (frame.pixels.empty()) return false;

    const std::string outPath = ResolveScreenshotPath(path);
    if (HasPngExtension(outPath)) {
        return WritePngFile(outPath, frame.width, frame.height, frame.pixels);
    }

    // ── 写入 TGA 文件（无需外部依赖） ──
    // 注意：TGA 默认原点为左下角（bit 5 = 0），与 glReadPixels
    // 的输出一致，因此不要翻转 Y 轴。
    std::ofstream f(outPath, std::ios::binary);
    if (!f) return false;

    int w = frame.width, h = frame.height;
    size_t stride = static_cast<size_t>(w) * 3;

    uint8_t tgaHeader[18] = {};
    tgaHeader[2]  = 2;          // 未压缩 RGB
    tgaHeader[12] = w & 0xFF;
    tgaHeader[13] = (w >> 8) & 0xFF;
    tgaHeader[14] = h & 0xFF;
    tgaHeader[15] = (h >> 8) & 0xFF;
    tgaHeader[16] = 24;         // 24bpp

    f.write(reinterpret_cast<const char*>(tgaHeader), sizeof(tgaHeader));

    // 直接写入全部像素数据（行序 0→h-1，匹配 glReadPixels 的输出顺序）
    f.write(reinterpret_cast<const char*>(frame.pixels.data()),
            static_cast<std::streamsize>(frame.pixels.size()));

    return true;
}

bool ScreenshotCapture::HasFrame() {
    std::lock_guard lock(Mutex());
    return !LastFrame().pixels.empty();
}

void ScreenshotCapture::Clear() {
    std::lock_guard lock(Mutex());
    LastFrame() = Frame{};
}

} // namespace Engine
