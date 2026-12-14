#include "AssetFileReader.h"

#include "ImportLimits.h"

#include <fstream>

namespace Engine::AssetImport {

UriStatus ValidateUri(const std::string& uri) {
    if (uri.empty()) return UriStatus::Invalid;
    if (uri.rfind("data:", 0) == 0) return UriStatus::DataUri;
    if (uri.front() == '/' || uri.front() == '\\') return UriStatus::Traversal;
    for (const char c : uri) {
        if (c == '%') return UriStatus::Percent;
        if (c == '\\') return UriStatus::Traversal;
        if (c == ':') return UriStatus::Scheme;
        if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|' || c == 0) return UriStatus::Invalid;
    }
    size_t start = 0;
    while (true) {
        const size_t sep = uri.find('/', start);
        const size_t end = (sep == std::string::npos) ? uri.size() : sep;
        if (end - start == 2 && uri.compare(start, 2, "..") == 0)
            return UriStatus::Traversal;
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return UriStatus::Ok;
}

bool PercentDecodeUri(const std::string& uri, std::string* out) {
    if (!out) return false;
    const auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string decoded;
    decoded.reserve(uri.size());
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] == '%') {
            if (i + 2 >= uri.size()) return false;
            const int hi = hexVal(uri[i + 1]);
            const int lo = hexVal(uri[i + 2]);
            if (hi < 0 || lo < 0) return false;
            const char byte = static_cast<char>((hi << 4) | lo);
            if (byte == '\0') return false;
            decoded.push_back(byte);
            i += 2;
        } else {
            decoded.push_back(uri[i]);
        }
    }
    *out = std::move(decoded);
    return true;
}

bool DecodeDataUri(const std::string& uri, std::vector<uint8_t>* out) {
    if (!out || uri.rfind("data:", 0) != 0) return false;
    const size_t comma = uri.find(',', 5);
    if (comma == std::string::npos) return false;
    bool base64 = false;
    size_t start = 5;
    while (start <= comma) {
        const size_t semi = uri.find(';', start);
        const size_t end =
            (semi == std::string::npos || semi > comma) ? comma : semi;
        if (uri.compare(start, end - start, "base64") == 0)
            base64 = true;
        if (end >= comma) break;
        start = end + 1;
    }
    const std::string payload = uri.substr(comma + 1);
    std::vector<uint8_t> decoded;
    if (base64) {
        if (payload.size() % 4 != 0) return false;
        const auto val = [](char c) -> int {
            if (c >= 'A' && c <= 'Z') return c - 'A';
            if (c >= 'a' && c <= 'z') return c - 'a' + 26;
            if (c >= '0' && c <= '9') return c - '0' + 52;
            if (c == '+') return 62;
            if (c == '/') return 63;
            return -1;
        };
        for (size_t i = 0; i < payload.size(); i += 4) {
            const bool last = (i + 4 == payload.size());
            int pad = 0;
            if (payload[i + 3] == '=') ++pad;
            if (payload[i + 2] == '=') ++pad;
            if (pad > 0 && !last) return false;
            if (pad == 1 && payload[i + 3] != '=') return false;
            const int a = val(payload[i]);
            const int b = val(payload[i + 1]);
            const int c = pad >= 2 ? 0 : val(payload[i + 2]);
            const int d = pad >= 1 ? 0 : val(payload[i + 3]);
            if (a < 0 || b < 0 || c < 0 || d < 0) return false;
            const uint32_t triple =
                (static_cast<uint32_t>(a) << 18) |
                (static_cast<uint32_t>(b) << 12) |
                (static_cast<uint32_t>(c) << 6) |
                static_cast<uint32_t>(d);
            decoded.push_back(static_cast<uint8_t>((triple >> 16) & 0xFF));
            if (pad < 2)
                decoded.push_back(static_cast<uint8_t>((triple >> 8) & 0xFF));
            if (pad < 1)
                decoded.push_back(static_cast<uint8_t>(triple & 0xFF));
            if (decoded.size() > kMaxSourceFileBytes) return false;
        }
    } else {
        std::string text;
        if (!PercentDecodeUri(payload, &text)) return false;
        if (text.size() > kMaxSourceFileBytes) return false;
        decoded.assign(text.begin(), text.end());
    }
    *out = std::move(decoded);
    return true;
}

void ReportUriFailure(std::vector<ImportDiagnostic>& diag,
                      const std::string& uri, const std::string& location) {
    auto push = [&](ImportSeverity sev, const char* code,
                    const std::string& message) {
        ImportDiagnostic d;
        d.severity = sev;
        d.code = code;
        d.location = location;
        d.message = message;
        diag.push_back(std::move(d));
    };
    switch (ValidateUri(uri)) {
        case UriStatus::Ok:
            break;
        case UriStatus::DataUri:
            push(ImportSeverity::Error, kCodeDataUriUnsupported,
                 "data: URIs unsupported in v1: " + uri);
            break;
        case UriStatus::Scheme:
            push(ImportSeverity::Error, kCodeUriSchemeUnsupported,
                 "absolute or scheme URIs are rejected: " + uri);
            break;
        case UriStatus::Traversal:
            push(ImportSeverity::Error, kCodeUriTraversal,
                 "path traversal / backslash URIs are rejected: " + uri);
            break;
        case UriStatus::Percent:
            push(ImportSeverity::Error, kCodeUriPercentUnsupported,
                 "percent-encoded URIs unsupported in v1: " + uri);
            break;
        case UriStatus::Invalid:
        default:
            push(ImportSeverity::Error, kCodeUriInvalid,
                 "empty or invalid characters in URI: " + uri);
            break;
    }
}

bool ReadAssetFile(const std::string& sourceDir, const std::string& uri,
                   std::vector<uint8_t>* bytesOut,
                   std::vector<ImportDiagnostic>* diag) {
    const std::string loc = "uri=" + uri;
    if (uri.rfind("data:", 0) == 0) {
        if (DecodeDataUri(uri, bytesOut)) return true;
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeDataUriUnsupported;
        d.location = loc;
        d.message = "malformed data URI: " + uri;
        diag->push_back(std::move(d));
        return false;
    }
    // Percent-encoded relative URIs decode first; the decoded form
    // must still pass the same traversal/scheme rules (so %2e%2e%2f
    // stays rejected). Malformed escapes fall through to the
    // percent diagnostic below.
    std::string effectiveUri = uri;
    if (uri.find('%') != std::string::npos) {
        std::string decoded;
        if (PercentDecodeUri(uri, &decoded))
            effectiveUri = decoded;
    }
    ReportUriFailure(*diag, effectiveUri, loc);
    for (const auto& d : *diag) {
        if (d.severity == ImportSeverity::Error) return false;
    }
    std::string dir = sourceDir;
    while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
    const std::string path =
        dir.empty() ? effectiveUri : (dir + "/" + effectiveUri);
    std::ifstream in(path, std::ios::binary);
    if (!in.good()) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeExternalBufferReadFail;
        d.location = loc;
        d.message = "cannot open external file: " + path;
        diag->push_back(std::move(d));
        return false;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeExternalBufferReadFail;
        d.location = loc;
        d.message = "cannot determine file size: " + path;
        diag->push_back(std::move(d));
        return false;
    }
    if (static_cast<size_t>(size) > kMaxSourceFileBytes) {
        ImportDiagnostic d;
        d.severity = ImportSeverity::Error;
        d.code = kCodeLimitSourceSize;
        d.location = loc;
        d.message = "external file exceeds kMaxSourceFileBytes";
        diag->push_back(std::move(d));
        return false;
    }
    in.seekg(0, std::ios::beg);
    bytesOut->resize(static_cast<size_t>(size));
    if (size > 0) {
        in.read(reinterpret_cast<char*>(bytesOut->data()), size);
        if (in.gcount() != size) {
            ImportDiagnostic d;
            d.severity = ImportSeverity::Error;
            d.code = kCodeExternalBufferReadFail;
            d.location = loc;
            d.message = "short read: " + path;
            diag->push_back(std::move(d));
            return false;
        }
    }
    return true;
}

} // namespace Engine::AssetImport
