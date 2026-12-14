#pragma once

#include "ImportDiagnostic.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Engine::AssetImport {

// Shared URI/file-IO helpers (contract section 7). Same semantics as the
// glTF parser's embedded checks; kept as a free-standing layer so OBJ/MTL
// reuse the identical rules. glTF path refactor is deferred (B3+).
enum class UriStatus : uint8_t { Ok, DataUri, Scheme, Traversal, Percent, Invalid };

UriStatus ValidateUri(const std::string& uri);

// Decodes a `data:` URI (RFC2397): base64 payload (strict RFC4648 with
// padding) when the header carries `;base64`, percent-decoded bytes
// otherwise. False on malformed input, decoded-NUL in percent form, or
// when the decoded size exceeds kMaxSourceFileBytes; *out untouched.
bool DecodeDataUri(const std::string& uri, std::vector<uint8_t>* out);

// Percent-decodes a URI path (%XX hex). False on malformed escapes or
// a decoded NUL. '+' stays literal (URIs are not form data).
bool PercentDecodeUri(const std::string& uri, std::string* out);

void ReportUriFailure(std::vector<ImportDiagnostic>& diag,
                      const std::string& uri, const std::string& location);

// Reads an external asset file relative to sourceDir (same-directory
// relative URIs only; fail-closed). Reports the same diagnostics as the
// glTF parser (kCodeUri*, kCodeExternalBufferReadFail, limits).
bool ReadAssetFile(const std::string& sourceDir, const std::string& uri,
                   std::vector<uint8_t>* bytesOut,
                   std::vector<ImportDiagnostic>* diag);

} // namespace Engine::AssetImport
