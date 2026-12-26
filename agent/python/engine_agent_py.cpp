// EngineAgent Python native extension SDK (AI-5 / 9.460).
//
// pybind11 binding over the stable in-process C ABI (engine_agent/capi.h) plus
// zero-copy frame observation views implementing NumPy Buffer Protocol and
// DLPack capsule export over caller-owned numpy buffers.

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <Python.h>

#include "engine_agent/AgentFrameObservation.h"
#include "engine_agent/capi.h"
#include "dlpack/dlpack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace py = pybind11;

namespace {

constexpr uint32_t kMaxBatchItems = 100000u;
constexpr uint32_t kMaxPieInputEvents = 4096u;

class EngineAgentError : public std::runtime_error {
public:
    EngineAgentError(int code, std::string message, uint64_t auditSequence = 0)
        : std::runtime_error(std::move(message)),
          m_Code(code),
          m_AuditSequence(auditSequence) {}

    int code() const noexcept { return m_Code; }
    uint64_t auditSequence() const noexcept { return m_AuditSequence; }

private:
    int m_Code;
    uint64_t m_AuditSequence;
};

PyObject* g_EngineAgentErrorType = nullptr;

std::string DefaultMessage(int code) {
    switch (code) {
        case ENGINE_AGENT_OK: return "ok";
        case ENGINE_AGENT_ERR_INVALID_ARGUMENT: return "invalid argument";
        case ENGINE_AGENT_ERR_INVALID_STRUCT_SIZE: return "invalid struct size";
        case ENGINE_AGENT_ERR_INVALID_HANDLE: return "invalid handle";
        case ENGINE_AGENT_ERR_NOT_FOUND: return "not found";
        case ENGINE_AGENT_ERR_PERMISSION_DENIED: return "permission denied";
        case ENGINE_AGENT_ERR_BUDGET_EXCEEDED: return "budget exceeded";
        case ENGINE_AGENT_ERR_PREEMPTED: return "preempted by human input";
        case ENGINE_AGENT_ERR_PATH_REJECTED: return "path rejected";
        case ENGINE_AGENT_ERR_NOT_SUPPORTED: return "not supported";
        case ENGINE_AGENT_ERR_RUNTIME_EXCEPTION: return "runtime exception";
        case ENGINE_AGENT_ERR_REPLAY_MISMATCH: return "replay mismatch";
        case ENGINE_AGENT_ERR_INVALID_STATE: return "invalid state";
        default: return "unknown error";
    }
}

std::string FixedString(const char* data, size_t capacity) {
    size_t length = 0;
    while (length < capacity && data[length] != '\0') ++length;
    return std::string(data, length);
}

EngineAgentError MakeSessionError(EngineAgentSessionHandle handle, int status,
                                  const char* fallback) {
    std::string message = fallback ? fallback : DefaultMessage(status);
    uint64_t auditSequence = 0;
    if (handle != nullptr) {
        EngineAgentErrorInfo info{};
        if (EngineAgent_GetLastError(handle, &info) == ENGINE_AGENT_OK &&
            info.status == status) {
            std::string nativeMessage =
                FixedString(info.message, sizeof(info.message));
            if (!nativeMessage.empty()) message = std::move(nativeMessage);
            auditSequence = info.audit_sequence;
        }
    }
    return EngineAgentError(status, std::move(message), auditSequence);
}

EngineAgentError LastSessionError(EngineAgentSessionHandle handle,
                                  const char* fallback) {
    if (handle != nullptr) {
        EngineAgentErrorInfo info{};
        if (EngineAgent_GetLastError(handle, &info) == ENGINE_AGENT_OK &&
            info.status != ENGINE_AGENT_OK) {
            std::string message =
                FixedString(info.message, sizeof(info.message));
            if (message.empty()) message = DefaultMessage(info.status);
            return EngineAgentError(info.status, std::move(message),
                                    info.audit_sequence);
        }
    }
    return EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                            fallback ? fallback : "operation failed");
}

void CheckStatus(EngineAgentSessionHandle handle, int status,
                 const char* fallback) {
    if (status != ENGINE_AGENT_OK)
        throw MakeSessionError(handle, status, fallback);
}

std::string RequireNoNul(std::string value, const char* label) {
    if (value.find('\0') != std::string::npos) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " contains embedded NUL");
    }
    return value;
}

void WriteFixedBytes(char* destination, size_t capacity,
                     const std::string& text, const char* label) {
    RequireNoNul(text, label);
    if (text.size() >= capacity) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(label) + " exceeds fixed capacity " +
                std::to_string(capacity - 1) + " bytes");
    }
    std::memset(destination, 0, capacity);
    if (!text.empty()) std::memcpy(destination, text.data(), text.size());
}

double ParseNumberRaw(py::handle object, const char* label,
                      bool allowNonFinite) {
    if (PyBool_Check(object.ptr()) || !PyNumber_Check(object.ptr())) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " must be a number");
    }
    double value = PyFloat_AsDouble(object.ptr());
    if (value == -1.0 && PyErr_Occurred()) {
        PyErr_Clear();
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " is not numeric");
    }
    if (!allowNonFinite && !std::isfinite(value)) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " must be finite");
    }
    return value;
}

double AsNumber(py::handle object, const char* label) {
    return ParseNumberRaw(object, label, false);
}

std::array<float, 3> ParseVec3Impl(py::handle object, const char* label,
                                   bool allowNonFinite) {
    if (PyUnicode_Check(object.ptr()) || PyBytes_Check(object.ptr()) ||
        !PySequence_Check(object.ptr())) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(label) + " must be a 3-element float sequence");
    }
    Py_ssize_t length = PySequence_Size(object.ptr());
    if (length != 3) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(label) + " must have exactly 3 elements");
    }
    std::array<float, 3> out{};
    for (Py_ssize_t i = 0; i < 3; ++i) {
        py::object item =
            py::reinterpret_steal<py::object>(PySequence_GetItem(object.ptr(),
                                                                 i));
        if (!item) throw py::error_already_set();
        out[static_cast<size_t>(i)] =
            static_cast<float>(ParseNumberRaw(item, label, allowNonFinite));
    }
    return out;
}

std::array<float, 3> ParseVec3(py::handle object, const char* label) {
    return ParseVec3Impl(object, label, false);
}

std::array<float, 3> TransformVecOr(py::dict dict, const char* key,
                                    const std::array<float, 3>& fallback) {
    py::str pyKey(key);
    if (!dict.contains(pyKey)) return fallback;
    py::object value = dict[pyKey];
    if (value.is_none()) return fallback;
    return ParseVec3(value, key);
}

// ── Stateless spatial / health oracle Python bindings (AI-6.1) ──────────

uint64_t ParseU64(py::handle object, const char* label) {
    if (PyBool_Check(object.ptr()) || !PyLong_Check(object.ptr())) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " must be an integer");
    }
    unsigned long long value = PyLong_AsUnsignedLongLong(object.ptr());
    if (value == static_cast<unsigned long long>(-1) && PyErr_Occurred()) {
        PyErr_Clear();
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " is out of range");
    }
    return static_cast<uint64_t>(value);
}

uint32_t ParseU32(py::handle object, const char* label) {
    const uint64_t value = ParseU64(object, label);
    if (value > 0xFFFFFFFFull) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " exceeds 32-bit range");
    }
    return static_cast<uint32_t>(value);
}

int32_t ParseI32(py::handle object, const char* label) {
    if (PyBool_Check(object.ptr()) || !PyLong_Check(object.ptr())) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " must be an integer");
    }
    long long value = PyLong_AsLongLong(object.ptr());
    if (value == -1 && PyErr_Occurred()) {
        PyErr_Clear();
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " is out of range");
    }
    if (value < INT32_MIN || value > INT32_MAX) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " exceeds 32-bit range");
    }
    return static_cast<int32_t>(value);
}

std::string ParseString(py::handle object, const char* label) {
    if (!py::isinstance<py::str>(object)) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(label) + " must be a string");
    }
    return py::cast<std::string>(object);
}

uint32_t DictU32(py::dict dict, const char* key, uint32_t fallback) {
    py::str pyKey(key);
    if (!dict.contains(pyKey) || dict[pyKey].is_none()) return fallback;
    return ParseU32(dict[pyKey], key);
}

void ParseAabbObject(py::handle object, std::array<float, 3>& minOut,
                     std::array<float, 3>& maxOut, const char* label) {
    if (py::isinstance<py::dict>(object)) {
        py::dict dict = py::reinterpret_borrow<py::dict>(object);
        if (!dict.contains("min") || !dict.contains("max")) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                std::string(label) + " requires min and max");
        }
        minOut = ParseVec3(dict["min"], "min");
        maxOut = ParseVec3(dict["max"], "max");
        return;
    }
    if (!PyUnicode_Check(object.ptr()) && !PyBytes_Check(object.ptr()) &&
        PySequence_Check(object.ptr()) &&
        PySequence_Size(object.ptr()) == 2) {
        py::sequence sequence =
            py::reinterpret_borrow<py::sequence>(object);
        minOut = ParseVec3(sequence[0], label);
        maxOut = ParseVec3(sequence[1], label);
        return;
    }
    throw EngineAgentError(
        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
        std::string(label) + " must be {'min','max'} or (min, max)");
}

std::vector<EngineAgentSpatialEntity> ParseSpatialEntities(
    py::object object, uint32_t maxCount) {
    std::vector<EngineAgentSpatialEntity> result;
    for (py::handle item : py::reinterpret_borrow<py::iterable>(object)) {
        if (result.size() >= maxCount) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "spatial entity count exceeds limit");
        }
        EngineAgentSpatialEntity entity{};
        std::array<float, 3> minValue{};
        std::array<float, 3> maxValue{};
        if (py::isinstance<py::dict>(item)) {
            py::dict dict = py::reinterpret_borrow<py::dict>(item);
            if (!dict.contains("id")) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "spatial entity requires id");
            }
            entity.id = ParseU64(dict["id"], "id");
            if (dict.contains("bounds")) {
                ParseAabbObject(dict["bounds"], minValue, maxValue, "bounds");
            } else if (dict.contains("min") && dict.contains("max")) {
                minValue = ParseVec3(dict["min"], "min");
                maxValue = ParseVec3(dict["max"], "max");
            } else {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "spatial entity requires bounds or min/max");
            }
        } else if (!PyUnicode_Check(item.ptr()) &&
                   !PyBytes_Check(item.ptr()) &&
                   PySequence_Check(item.ptr())) {
            py::sequence sequence = py::reinterpret_borrow<py::sequence>(item);
            if (sequence.size() != 3) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "spatial entity tuple must be (id, min, max)");
            }
            entity.id = ParseU64(sequence[0], "id");
            minValue = ParseVec3(sequence[1], "min");
            maxValue = ParseVec3(sequence[2], "max");
        } else {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial entity must be a dict or (id, min, max) tuple");
        }
        entity.bounds.min.x = minValue[0];
        entity.bounds.min.y = minValue[1];
        entity.bounds.min.z = minValue[2];
        entity.bounds.max.x = maxValue[0];
        entity.bounds.max.y = maxValue[1];
        entity.bounds.max.z = maxValue[2];
        result.push_back(entity);
    }
    return result;
}

void ThrowOracleStatus(int32_t status, const char* label) {
    if (status != ENGINE_AGENT_OK) {
        throw EngineAgentError(
            status, std::string(label) + " failed: " + DefaultMessage(status));
    }
}

py::object Vec3ToTuple(const EngineAgentVec3& value) {
    return py::make_tuple(value.x, value.y, value.z);
}

py::list SpatialRaycast(py::object originObject, py::object directionObject,
                        py::object entitiesObject, float maxDistance) {
    const auto originValues = ParseVec3(originObject, "origin");
    const auto directionValues = ParseVec3(directionObject, "direction");
    const auto entities = ParseSpatialEntities(
        entitiesObject, ENGINE_AGENT_SPATIAL_MAX_ENTITIES);
    EngineAgentVec3 origin{originValues[0], originValues[1], originValues[2]};
    EngineAgentVec3 direction{directionValues[0], directionValues[1],
                              directionValues[2]};
    uint32_t count = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialRaycast(
            &origin, &direction,
            entities.empty() ? nullptr : entities.data(),
            static_cast<uint32_t>(entities.size()), maxDistance, nullptr, 0,
            &count),
        "spatial_raycast");
    std::vector<EngineAgentRaycastHit> hits(count);
    if (count > 0) {
        uint32_t written = 0;
        ThrowOracleStatus(
            EngineAgent_SpatialRaycast(
                &origin, &direction, entities.data(),
                static_cast<uint32_t>(entities.size()), maxDistance,
                hits.data(), count, &written),
            "spatial_raycast");
        if (written != count) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "spatial_raycast count changed");
        }
        hits.resize(written);
    }
    py::list result;
    for (const EngineAgentRaycastHit& hit : hits) {
        py::dict entry;
        entry["id"] = hit.id;
        entry["distance"] = hit.distance;
        entry["point"] = Vec3ToTuple(hit.point);
        entry["normal"] = Vec3ToTuple(hit.normal);
        result.append(std::move(entry));
    }
    return result;
}

py::list SpatialFindOverlaps(py::object entitiesObject) {
    const auto entities = ParseSpatialEntities(
        entitiesObject, ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES);
    uint32_t count = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialFindAabbOverlaps(
            entities.empty() ? nullptr : entities.data(),
            static_cast<uint32_t>(entities.size()), nullptr, 0, &count),
        "spatial_find_overlaps");
    std::vector<EngineAgentAabbPair> pairs(count);
    if (count > 0) {
        uint32_t written = 0;
        ThrowOracleStatus(
            EngineAgent_SpatialFindAabbOverlaps(
                entities.data(), static_cast<uint32_t>(entities.size()),
                pairs.data(), count, &written),
            "spatial_find_overlaps");
        if (written != count) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "spatial_find_overlaps count changed");
        }
        pairs.resize(written);
    }
    py::list result;
    for (const EngineAgentAabbPair& pair : pairs) {
        py::dict entry;
        entry["a"] = pair.a;
        entry["b"] = pair.b;
        result.append(std::move(entry));
    }
    return result;
}

py::list SpatialFindPenetrations(py::object entitiesObject) {
    const auto entities = ParseSpatialEntities(
        entitiesObject, ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES);
    uint32_t count = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialFindAabbPenetrations(
            entities.empty() ? nullptr : entities.data(),
            static_cast<uint32_t>(entities.size()), nullptr, 0, &count),
        "spatial_find_penetrations");
    std::vector<EngineAgentAabbPenetration> items(count);
    if (count > 0) {
        uint32_t written = 0;
        ThrowOracleStatus(
            EngineAgent_SpatialFindAabbPenetrations(
                entities.data(), static_cast<uint32_t>(entities.size()),
                items.data(), count, &written),
            "spatial_find_penetrations");
        if (written != count) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial_find_penetrations count changed");
        }
        items.resize(written);
    }
    py::list result;
    for (const EngineAgentAabbPenetration& item : items) {
        py::dict entry;
        entry["a"] = item.a;
        entry["b"] = item.b;
        entry["normal"] = Vec3ToTuple(item.normal);
        entry["depth"] = item.depth;
        result.append(std::move(entry));
    }
    return result;
}

py::list SpatialFindFloatingEntities(py::object entitiesObject,
                                     float groundY, float tolerance) {
    const auto entities = ParseSpatialEntities(
        entitiesObject, ENGINE_AGENT_SPATIAL_MAX_ENTITIES);
    uint32_t count = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialFindFloatingEntities(
            entities.empty() ? nullptr : entities.data(),
            static_cast<uint32_t>(entities.size()), groundY, tolerance,
            nullptr, 0, &count),
        "spatial_find_floating");
    std::vector<uint64_t> ids(count);
    if (count > 0) {
        uint32_t written = 0;
        ThrowOracleStatus(
            EngineAgent_SpatialFindFloatingEntities(
                entities.data(), static_cast<uint32_t>(entities.size()),
                groundY, tolerance, ids.data(), count, &written),
            "spatial_find_floating");
        if (written != count) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "spatial_find_floating count changed");
        }
        ids.resize(written);
    }
    py::list result;
    for (uint64_t id : ids) result.append(id);
    return result;
}

bool SpatialIsSupported(py::object boxObject, uint64_t selfId,
                        py::object othersObject, float groundY,
                        float tolerance) {
    std::array<float, 3> minValue{};
    std::array<float, 3> maxValue{};
    ParseAabbObject(boxObject, minValue, maxValue, "box");
    const auto others = ParseSpatialEntities(
        othersObject, ENGINE_AGENT_SPATIAL_MAX_ENTITIES);
    EngineAgentAabb box{};
    box.min = EngineAgentVec3{minValue[0], minValue[1], minValue[2]};
    box.max = EngineAgentVec3{maxValue[0], maxValue[1], maxValue[2]};
    int32_t supported = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialIsSupported(
            &box, selfId, others.empty() ? nullptr : others.data(),
            static_cast<uint32_t>(others.size()), groundY, tolerance,
            &supported),
        "spatial_is_supported");
    return supported != 0;
}

uint8_t SpatialClassifyRelation(py::object subjectObject,
                                py::object referenceObject,
                                py::object viewForwardObject) {
    std::array<float, 3> subjectMin{}, subjectMax{};
    std::array<float, 3> referenceMin{}, referenceMax{};
    ParseAabbObject(subjectObject, subjectMin, subjectMax, "subject");
    ParseAabbObject(referenceObject, referenceMin, referenceMax,
                    "reference");
    const auto forward = ParseVec3(viewForwardObject, "view_forward");
    EngineAgentAabb subject{};
    subject.min = EngineAgentVec3{subjectMin[0], subjectMin[1], subjectMin[2]};
    subject.max = EngineAgentVec3{subjectMax[0], subjectMax[1], subjectMax[2]};
    EngineAgentAabb reference{};
    reference.min =
        EngineAgentVec3{referenceMin[0], referenceMin[1], referenceMin[2]};
    reference.max =
        EngineAgentVec3{referenceMax[0], referenceMax[1], referenceMax[2]};
    EngineAgentVec3 nativeForward{forward[0], forward[1], forward[2]};
    uint8_t relation = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialClassifyRelation(&subject, &reference,
                                            &nativeForward, &relation),
        "spatial_classify_relation");
    return relation;
}

py::list SpatialFindAabbsInFrustum(py::object entitiesObject,
                                   py::object matrixObject) {
    const auto entities = ParseSpatialEntities(
        entitiesObject, ENGINE_AGENT_SPATIAL_MAX_ENTITIES);
    if (PyUnicode_Check(matrixObject.ptr()) ||
        PyBytes_Check(matrixObject.ptr()) ||
        !PySequence_Check(matrixObject.ptr()) ||
        PySequence_Size(matrixObject.ptr()) != 16) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            "matrix must be a 16-element float sequence");
    }
    float matrix[16]{};
    for (Py_ssize_t i = 0; i < 16; ++i) {
        py::object item = py::reinterpret_steal<py::object>(
            PySequence_GetItem(matrixObject.ptr(), i));
        if (!item) throw py::error_already_set();
        matrix[i] = static_cast<float>(
            ParseNumberRaw(item, "matrix", true));
    }
    uint32_t count = 0;
    ThrowOracleStatus(
        EngineAgent_SpatialFindAabbsInFrustum(
            entities.empty() ? nullptr : entities.data(),
            static_cast<uint32_t>(entities.size()), matrix, nullptr, 0,
            &count),
        "spatial_find_in_frustum");
    std::vector<uint64_t> ids(count);
    if (count > 0) {
        uint32_t written = 0;
        ThrowOracleStatus(
            EngineAgent_SpatialFindAabbsInFrustum(
                entities.data(), static_cast<uint32_t>(entities.size()),
                matrix, ids.data(), count, &written),
            "spatial_find_in_frustum");
        if (written != count) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "spatial_find_in_frustum count changed");
        }
        ids.resize(written);
    }
    py::list result;
    for (uint64_t id : ids) result.append(id);
    return result;
}

py::dict SpatialQueryOcclusion(py::object observerObject,
                               py::object targetObject,
                               py::object occludersObject) {
    const auto observerValues = ParseVec3(observerObject, "observer");
    std::array<float, 3> targetMin{};
    std::array<float, 3> targetMax{};
    ParseAabbObject(targetObject, targetMin, targetMax, "target");
    const auto occluders = ParseSpatialEntities(
        occludersObject, ENGINE_AGENT_SPATIAL_MAX_ENTITIES);
    EngineAgentVec3 observer{observerValues[0], observerValues[1],
                             observerValues[2]};
    EngineAgentAabb target{};
    target.min = EngineAgentVec3{targetMin[0], targetMin[1], targetMin[2]};
    target.max = EngineAgentVec3{targetMax[0], targetMax[1], targetMax[2]};
    EngineAgentSpatialOcclusion native{};
    native.struct_size = static_cast<uint32_t>(sizeof(native));
    ThrowOracleStatus(
        EngineAgent_SpatialQueryOcclusion(
            &observer, &target,
            occluders.empty() ? nullptr : occluders.data(),
            static_cast<uint32_t>(occluders.size()), &native),
        "spatial_query_occlusion");
    py::dict result;
    result["occluded"] = native.occluded != 0;
    result["occluder_id"] = native.occluder_id;
    result["distance"] = native.distance;
    return result;
}

py::list HealthCollectIssues(py::object entitiesObject,
                             py::object shaderErrorsObject, float scaleMin,
                             float scaleMax, float maxUvStretch) {
    std::vector<EngineAgentHealthEntity> entities;
    for (py::handle item : py::reinterpret_borrow<py::iterable>(
             entitiesObject)) {
        if (entities.size() >= ENGINE_AGENT_HEALTH_MAX_ENTITIES) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "health entity count exceeds limit");
        }
        if (!py::isinstance<py::dict>(item)) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "health entity must be a dict");
        }
        py::dict dict = py::reinterpret_borrow<py::dict>(item);
        EngineAgentHealthEntity entity{};
        if (dict.contains("entity_id")) {
            entity.entity_id = ParseU64(dict["entity_id"], "entity_id");
        } else if (dict.contains("id")) {
            entity.entity_id = ParseU64(dict["id"], "id");
        } else {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "health entity requires entity_id");
        }
        std::string name;
        if (dict.contains("name") && !dict["name"].is_none())
            name = ParseString(dict["name"], "name");
        WriteFixedBytes(entity.name, sizeof(entity.name), name, "name");
        std::array<float, 3> scale{1.0f, 1.0f, 1.0f};
        if (dict.contains("scale") && !dict["scale"].is_none())
            scale = ParseVec3Impl(dict["scale"], "scale", true);
        entity.scale[0] = scale[0];
        entity.scale[1] = scale[1];
        entity.scale[2] = scale[2];
        entity.missing_asset_refs =
            DictU32(dict, "missing_asset_refs", 0);
        entity.broken_asset_refs = DictU32(dict, "broken_asset_refs", 0);
        entity.zero_weight_vertices =
            DictU32(dict, "zero_weight_vertices", 0);
        entity.non_normalized_weight_vertices =
            DictU32(dict, "non_normalized_weight_vertices", 0);
        entity.uv_overlap_count = DictU32(dict, "uv_overlap_count", 0);
        entity.uv_max_stretch = 1.0f;
        if (dict.contains("uv_max_stretch") &&
            !dict["uv_max_stretch"].is_none()) {
            entity.uv_max_stretch = static_cast<float>(ParseNumberRaw(
                dict["uv_max_stretch"], "uv_max_stretch", false));
        }
        entity.flipped_normals = DictU32(dict, "flipped_normals", 0);
        entity.non_manifold_edges = DictU32(dict, "non_manifold_edges", 0);
        entities.push_back(entity);
    }
    std::vector<EngineAgentHealthShaderError> errors;
    if (!shaderErrorsObject.is_none()) {
        for (py::handle item : py::reinterpret_borrow<py::iterable>(
                 shaderErrorsObject)) {
            if (errors.size() >= ENGINE_AGENT_HEALTH_MAX_SHADER_ERRORS) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "health shader error count exceeds limit");
            }
            EngineAgentHealthShaderError error{};
            std::string message;
            if (py::isinstance<py::dict>(item)) {
                py::dict dict = py::reinterpret_borrow<py::dict>(item);
                if (!dict.contains("node_id") || !dict.contains("message")) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "shader error dict requires node_id and message");
                }
                error.node_id = ParseI32(dict["node_id"], "node_id");
                message = ParseString(dict["message"], "message");
            } else if (!PyUnicode_Check(item.ptr()) &&
                       !PyBytes_Check(item.ptr()) &&
                       PySequence_Check(item.ptr())) {
                py::sequence sequence =
                    py::reinterpret_borrow<py::sequence>(item);
                if (sequence.size() != 2) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "shader error tuple must be (node_id, message)");
                }
                error.node_id = ParseI32(sequence[0], "node_id");
                message = ParseString(sequence[1], "message");
            } else {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "shader error must be a dict or (node_id, message)");
            }
            if (message.empty()) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "shader error message must be non-empty");
            }
            WriteFixedBytes(error.message, sizeof(error.message), message,
                            "message");
            errors.push_back(error);
        }
    }
    uint32_t count = 0;
    ThrowOracleStatus(
        EngineAgent_HealthCollectIssues(
            entities.empty() ? nullptr : entities.data(),
            static_cast<uint32_t>(entities.size()),
            errors.empty() ? nullptr : errors.data(),
            static_cast<uint32_t>(errors.size()), scaleMin, scaleMax,
            maxUvStretch, nullptr, 0, &count),
        "health_collect_issues");
    std::vector<EngineAgentHealthIssueDesc> issues(count);
    if (count > 0) {
        uint32_t written = 0;
        ThrowOracleStatus(
            EngineAgent_HealthCollectIssues(
                entities.data(), static_cast<uint32_t>(entities.size()),
                errors.empty() ? nullptr : errors.data(),
                static_cast<uint32_t>(errors.size()), scaleMin, scaleMax,
                maxUvStretch, issues.data(), count, &written),
            "health_collect_issues");
        if (written != count) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "health_collect_issues count changed");
        }
        issues.resize(written);
    }
    py::list result;
    for (const EngineAgentHealthIssueDesc& issue : issues) {
        py::dict entry;
        entry["entity_id"] = issue.entity_id;
        entry["severity"] = static_cast<int>(issue.severity);
        entry["code"] = static_cast<int>(issue.code);
        entry["subject"] =
            FixedString(issue.subject, sizeof(issue.subject));
        entry["detail"] = FixedString(issue.detail, sizeof(issue.detail));
        entry["suggested_action_id"] = FixedString(
            issue.suggested_action_id, sizeof(issue.suggested_action_id));
        result.append(std::move(entry));
    }
    return result;
}

class EntityHandle {
public:
    EntityHandle() = default;
    explicit EntityHandle(uint64_t value) : m_Value(value) {}

    uint64_t value() const noexcept { return m_Value; }
    bool is_valid() const noexcept { return m_Value != 0; }

    bool operator==(const EntityHandle& other) const noexcept {
        return m_Value == other.m_Value;
    }

private:
    uint64_t m_Value = 0;
};

uint64_t ExtractEntityHandle(py::handle object) {
    if (py::isinstance<EntityHandle>(object))
        return py::cast<EntityHandle>(object).value();
    if (PyLong_Check(object.ptr()) || PyIndex_Check(object.ptr())) {
        try {
            return py::cast<uint64_t>(object);
        } catch (const py::cast_error&) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "entity handle integer is out of range");
        }
    }
    throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                           "expected EntityHandle or integer handle");
}

class Session;

class BranchScope {
public:
    explicit BranchScope(std::shared_ptr<Session> session)
        : m_Session(std::move(session)) {}

    BranchScope(const BranchScope&) = delete;
    BranchScope& operator=(const BranchScope&) = delete;
    BranchScope(BranchScope&& other) noexcept
        : m_Session(std::move(other.m_Session)),
          m_Active(other.m_Active) {
        other.m_Active = false;
    }
    BranchScope& operator=(BranchScope&&) = delete;

    ~BranchScope();

    bool is_active() const noexcept { return m_Active; }
    void commit();
    void rollback();

private:
    std::shared_ptr<Session> m_Session;
    bool m_Active = true;
};

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(uint32_t permissionMask, uint32_t maxEntitiesPerTransaction,
            uint32_t maxStepMilliseconds, const std::string& actorTag) {
        if (actorTag.empty() || actorTag.size() >= ENGINE_AGENT_ACTOR_TAG_CAP) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "actor tag must be non-empty and shorter than 64 bytes");
        }
        RequireNoNul(actorTag, "actor tag");
        if ((permissionMask & ~ENGINE_AGENT_PERMISSION_ALL) != 0u) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "permission mask contains unknown bits");
        }
        if (maxEntitiesPerTransaction == 0 ||
            maxEntitiesPerTransaction > 1000000u) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "max_entities_per_transaction must be in [1, 1000000]");
        }
        if (maxStepMilliseconds == 0 || maxStepMilliseconds > 60000u) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "max_step_milliseconds must be in [1, 60000]");
        }
        EngineAgentCreateDesc desc{};
        desc.struct_size = static_cast<uint32_t>(sizeof(desc));
        desc.permission_mask = permissionMask;
        desc.max_entities_per_transaction = maxEntitiesPerTransaction;
        desc.max_step_milliseconds = maxStepMilliseconds;
        std::memcpy(desc.actor_tag, actorTag.data(), actorTag.size());
        m_Handle = EngineAgent_Create(&desc);
        if (m_Handle == nullptr) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "session creation rejected (permissions, limits, or actor tag)");
        }
    }

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    ~Session() { Close(); }

    void Close() noexcept {
        if (m_Handle != nullptr) {
            EngineAgent_Destroy(m_Handle);
            m_Handle = nullptr;
        }
    }

    bool closed() const noexcept { return m_Handle == nullptr; }

    EngineAgentSessionHandle RequireHandle() const {
        if (m_Handle == nullptr)
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_HANDLE,
                                   "session is closed");
        return m_Handle;
    }

    std::string actor_tag() const {
        const auto handle = RequireHandle();
        return ReadString(
            128,
            [&](char* out, int cap) {
                return EngineAgent_GetActorTag(handle, out, cap);
            },
            "actor tag query failed");
    }

    uint32_t permission_mask() const {
        const auto handle = RequireHandle();
        uint32_t mask = 0;
        CheckStatus(handle,
                    EngineAgent_GetPermissionMask(handle, &mask),
                    "permission mask query failed");
        return mask;
    }

    bool has_permission(uint32_t requiredMask) const {
        const auto handle = RequireHandle();
        const int status =
            EngineAgent_CheckPermission(handle, requiredMask);
        if (status == ENGINE_AGENT_OK) return true;
        if (status == ENGINE_AGENT_ERR_PERMISSION_DENIED) return false;
        throw MakeSessionError(handle, status, "permission check failed");
    }

    bool is_preempted() const {
        const auto handle = RequireHandle();
        const int status = EngineAgent_IsPreempted(handle);
        if (status < 0)
            throw MakeSessionError(handle, status, "preemption query failed");
        return status != 0;
    }

    int entity_count() const {
        const auto handle = RequireHandle();
        const int count = EngineAgent_GetEntityCount(handle);
        if (count < 0)
            throw MakeSessionError(handle, count, "entity count failed");
        return count;
    }

    int audit_count() const {
        const auto handle = RequireHandle();
        const int count = EngineAgent_GetAuditCount(handle);
        if (count < 0)
            throw MakeSessionError(handle, count, "audit count failed");
        return count;
    }

    py::dict get_audit_entry(int index) const {
        const auto handle = RequireHandle();
        EngineAgentAuditEntry entry{};
        CheckStatus(handle, EngineAgent_GetAuditEntry(handle, index, &entry),
                    "audit entry query failed");
        py::dict result;
        result["sequence"] = entry.sequence;
        result["status"] = entry.status;
        result["permission_mask"] = entry.permission_mask;
        result["actor_tag"] = FixedString(entry.actor_tag, sizeof(entry.actor_tag));
        result["action"] = FixedString(entry.action, sizeof(entry.action));
        return result;
    }

    int schema_count() const {
        const auto handle = RequireHandle();
        const int count = EngineAgent_GetSchemaCount(handle);
        if (count < 0)
            throw MakeSessionError(handle, count, "schema count failed");
        return count;
    }

    py::dict get_schema(int index) const {
        const auto handle = RequireHandle();
        EngineAgentSchemaInfo info{};
        CheckStatus(handle, EngineAgent_GetSchemaInfo(handle, index, &info),
                    "schema query failed");
        py::dict result;
        result["name"] = FixedString(info.name, sizeof(info.name));
        result["field_count"] = info.field_count;
        return result;
    }

    py::dict get_schema_field(int schemaIndex, int fieldIndex) const {
        const auto handle = RequireHandle();
        EngineAgentFieldInfo info{};
        CheckStatus(handle,
                    EngineAgent_GetSchemaFieldInfo(handle, schemaIndex,
                                                   fieldIndex, &info),
                    "schema field query failed");
        py::dict result;
        result["name"] = FixedString(info.name, sizeof(info.name));
        result["type"] = info.type;
        result["has_range"] = info.has_range != 0;
        result["required"] = info.required != 0;
        result["min_value"] = info.min_value;
        result["max_value"] = info.max_value;
        return result;
    }

    int action_count() const {
        const auto handle = RequireHandle();
        const int count = EngineAgent_GetActionCount(handle);
        if (count < 0)
            throw MakeSessionError(handle, count, "action count failed");
        return count;
    }

    py::dict get_action(int index) const {
        const auto handle = RequireHandle();
        EngineAgentActionInfo info{};
        CheckStatus(handle, EngineAgent_GetActionInfo(handle, index, &info),
                    "action query failed");
        py::dict result;
        result["name"] = FixedString(info.name, sizeof(info.name));
        result["permission_mask"] = info.permission_mask;
        result["side_effects"] = info.side_effects;
        result["precondition"] =
            FixedString(info.precondition, sizeof(info.precondition));
        result["description"] =
            FixedString(info.description, sizeof(info.description));
        return result;
    }

    EntityHandle create_entity(const std::string& name) const {
        const auto handle = RequireHandle();
        const std::string owned = RequireNoNul(name, "name");
        const EngineAgentEntityHandle raw =
            EngineAgent_CreateEntity(handle, owned.c_str());
        if (raw.value == 0) throw LastSessionError(handle, "entity creation failed");
        return EntityHandle(raw.value);
    }

    void destroy_entity(py::handle entity) const {
        const auto handle = RequireHandle();
        CheckStatus(handle,
                    EngineAgent_DestroyEntity(
                        handle, EngineAgentEntityHandle{ExtractEntityHandle(entity)}),
                    "destroy entity failed");
    }

    bool is_entity_handle_valid(py::handle entity) const {
        const auto handle = RequireHandle();
        const int status = EngineAgent_IsEntityHandleValid(
            handle, EngineAgentEntityHandle{ExtractEntityHandle(entity)});
        if (status < 0)
            throw MakeSessionError(handle, status,
                                   "entity handle validation failed");
        return status != 0;
    }

    void set_project_root(const std::string& root) const {
        const auto handle = RequireHandle();
        const std::string owned = RequireNoNul(root, "project root");
        CheckStatus(handle,
                    EngineAgent_SetProjectRoot(handle, owned.c_str()),
                    "set project root failed");
    }

    std::string validate_path(const std::string& path) const {
        const auto handle = RequireHandle();
        const std::string owned = RequireNoNul(path, "path");
        return ReadString(
            512,
            [&](char* out, int cap) {
                return EngineAgent_ValidatePath(handle, owned.c_str(), out,
                                                cap);
            },
            "path validation failed");
    }

    void begin_transaction() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_BeginTransaction(handle),
                    "begin transaction failed");
    }

    void commit_transaction() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_CommitTransaction(handle),
                    "commit transaction failed");
    }

    void cancel_transaction() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_CancelTransaction(handle),
                    "cancel transaction failed");
    }

    void record_entity_modifications(uint32_t count) const {
        const auto handle = RequireHandle();
        CheckStatus(handle,
                    EngineAgent_RecordEntityModifications(handle, count),
                    "record modifications failed");
    }

    void record_step_time(uint32_t milliseconds) const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_RecordStepTime(handle, milliseconds),
                    "record step time failed");
    }

    py::dict budget_info() const {
        const auto handle = RequireHandle();
        EngineAgentBudgetInfo info{};
        CheckStatus(handle, EngineAgent_GetBudgetInfo(handle, &info),
                    "budget query failed");
        py::dict result;
        result["transaction_active"] = info.transaction_active != 0;
        result["modified_entities"] = info.modified_entities;
        result["max_entities_per_transaction"] =
            info.max_entities_per_transaction;
        result["last_step_milliseconds"] = info.last_step_milliseconds;
        result["max_step_milliseconds"] = info.max_step_milliseconds;
        result["step_violations"] = info.step_violations;
        return result;
    }

    void notify_human_input() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_NotifyHumanInput(handle),
                    "notify human input failed");
    }

    void clear_preemption() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_ClearPreemption(handle),
                    "clear preemption failed");
    }

    void configure_stepper(uint64_t seed, float fixedDt) const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_ConfigureStepper(handle, seed, fixedDt),
                    "configure stepper failed");
    }

    void step_frames(uint32_t frames) const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_StepFrames(handle, frames),
                    "step frames failed");
    }

    py::dict stepper_info() const {
        const auto handle = RequireHandle();
        EngineAgentStepInfo info{};
        CheckStatus(handle, EngineAgent_GetStepperInfo(handle, &info),
                    "stepper info query failed");
        py::dict result;
        result["configured"] = info.configured != 0;
        result["max_frames_per_call"] = info.max_frames_per_call;
        result["seed"] = info.seed;
        result["frame_index"] = info.frame_index;
        result["state_hash"] = info.state_hash;
        result["elapsed_seconds"] = info.elapsed_seconds;
        result["fixed_dt"] = info.fixed_dt;
        return result;
    }

    py::dict branch_info() const {
        const auto handle = RequireHandle();
        EngineAgentBranchInfo info{};
        CheckStatus(handle, EngineAgent_GetBranchInfo(handle, &info),
                    "branch info query failed");
        py::dict result;
        result["depth"] = info.depth;
        result["max_depth"] = info.max_depth;
        result["modifications"] = info.modifications;
        return result;
    }

    void clear_diff_summary() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_ClearDiffSummary(handle),
                    "clear diff summary failed");
    }

    py::dict diff_info() const {
        const auto handle = RequireHandle();
        EngineAgentDiffInfo info{};
        CheckStatus(handle, EngineAgent_GetDiffInfo(handle, &info),
                    "diff info query failed");
        py::dict result;
        result["entity_count"] = info.entity_count;
        result["property_count"] = info.property_count;
        result["log_count"] = info.log_count;
        result["pass_count"] = info.pass_count;
        result["cpu_total_ms"] = info.cpu_total_ms;
        result["gpu_total_ms"] = info.gpu_total_ms;
        return result;
    }

    void record_pass_timing(const std::string& passName, bool isGpu,
                            double milliseconds) const {
        const auto handle = RequireHandle();
        const std::string owned = RequireNoNul(passName, "pass name");
        CheckStatus(handle,
                    EngineAgent_RecordPassTiming(handle, owned.c_str(),
                                                 isGpu ? 1 : 0, milliseconds),
                    "record pass timing failed");
    }

    int trace_count() const {
        const auto handle = RequireHandle();
        const int count = EngineAgent_GetTraceCount(handle);
        if (count < 0)
            throw MakeSessionError(handle, count, "trace count failed");
        return count;
    }

    std::string export_trace_jsonl() const {
        const auto handle = RequireHandle();
        return ReadString(
            4096,
            [&](char* out, int cap) {
                return EngineAgent_ExportTraceJsonl(handle, out, cap);
            },
            "trace export failed");
    }

    py::list batch_create_entities(py::object itemsObject) const {
        const auto handle = RequireHandle();
        std::vector<EngineAgentBatchCreateDesc> native;
        for (py::handle item : py::reinterpret_borrow<py::iterable>(itemsObject)) {
            EngineAgentBatchCreateDesc desc{};
            desc.transform.scale[0] = 1.0f;
            desc.transform.scale[1] = 1.0f;
            desc.transform.scale[2] = 1.0f;
            std::string name;
            std::array<float, 3> position{0, 0, 0};
            std::array<float, 3> rotation{0, 0, 0};
            std::array<float, 3> scale{1, 1, 1};
            if (py::isinstance<py::dict>(item)) {
                py::dict dict = py::reinterpret_borrow<py::dict>(item);
                if (!dict.contains("name"))
                    throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                           "batch create item requires 'name'");
                name = py::cast<std::string>(dict["name"]);
                position = TransformVecOr(dict, "position", position);
                rotation = TransformVecOr(dict, "rotation", rotation);
                scale = TransformVecOr(dict, "scale", scale);
            } else if (PySequence_Check(item.ptr()) &&
                       !PyUnicode_Check(item.ptr())) {
                py::sequence seq = py::reinterpret_borrow<py::sequence>(item);
                if (seq.size() != 2 && seq.size() != 4) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "batch create tuple must be (name, position) or "
                        "(name, position, rotation, scale)");
                }
                name = py::cast<std::string>(seq[0]);
                position = ParseVec3(seq[1], "position");
                if (seq.size() == 4) {
                    rotation = ParseVec3(seq[2], "rotation");
                    scale = ParseVec3(seq[3], "scale");
                }
            } else {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch create item must be a dict or tuple");
            }
            if (native.size() >= kMaxBatchItems) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch count must be in [1, 100000]");
            }
            WriteFixedBytes(desc.name, sizeof(desc.name), name, "name");
            for (int i = 0; i < 3; ++i) {
                desc.transform.position[i] = position[static_cast<size_t>(i)];
                desc.transform.rotation[i] = rotation[static_cast<size_t>(i)];
                desc.transform.scale[i] = scale[static_cast<size_t>(i)];
            }
            native.push_back(desc);
        }
        if (native.empty()) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "batch count must be in [1, 100000]");
        }
        std::vector<EngineAgentEntityHandle> output(native.size());
        CheckStatus(handle,
                    EngineAgent_BatchCreateEntities(
                        handle, native.data(),
                        static_cast<uint32_t>(native.size()), output.data()),
                    "batch create entities failed");
        py::list result;
        for (const auto& raw : output) result.append(EntityHandle(raw.value));
        return result;
    }

    void batch_set_transforms(py::object itemsObject) const {
        const auto handle = RequireHandle();
        std::vector<EngineAgentBatchTransformItem> native;
        for (py::handle item : py::reinterpret_borrow<py::iterable>(itemsObject)) {
            uint64_t entity = 0;
            std::array<float, 3> position{0, 0, 0};
            std::array<float, 3> rotation{0, 0, 0};
            std::array<float, 3> scale{1, 1, 1};
            if (py::isinstance<py::dict>(item)) {
                py::dict dict = py::reinterpret_borrow<py::dict>(item);
                if (!dict.contains("handle"))
                    throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                           "batch transform item requires 'handle'");
                entity = ExtractEntityHandle(dict["handle"]);
                position = TransformVecOr(dict, "position", position);
                rotation = TransformVecOr(dict, "rotation", rotation);
                scale = TransformVecOr(dict, "scale", scale);
            } else if (PySequence_Check(item.ptr()) &&
                       !PyUnicode_Check(item.ptr())) {
                py::sequence seq = py::reinterpret_borrow<py::sequence>(item);
                if (seq.size() != 2 && seq.size() != 4) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "batch transform tuple must be (handle, position) or "
                        "(handle, position, rotation, scale)");
                }
                entity = ExtractEntityHandle(seq[0]);
                position = ParseVec3(seq[1], "position");
                if (seq.size() == 4) {
                    rotation = ParseVec3(seq[2], "rotation");
                    scale = ParseVec3(seq[3], "scale");
                }
            } else {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch transform item must be a dict or tuple");
            }
            if (native.size() >= kMaxBatchItems) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch count must be in [1, 100000]");
            }
            EngineAgentBatchTransformItem desc{};
            desc.handle = entity;
            for (int i = 0; i < 3; ++i) {
                desc.transform.position[i] = position[static_cast<size_t>(i)];
                desc.transform.rotation[i] = rotation[static_cast<size_t>(i)];
                desc.transform.scale[i] = scale[static_cast<size_t>(i)];
            }
            native.push_back(desc);
        }
        if (native.empty()) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "batch count must be in [1, 100000]");
        }
        CheckStatus(handle,
                    EngineAgent_BatchSetTransforms(
                        handle, native.data(),
                        static_cast<uint32_t>(native.size())),
                    "batch set transforms failed");
    }

    void batch_set_properties(py::object itemsObject) const {
        const auto handle = RequireHandle();
        std::vector<EngineAgentBatchPropertyItem> native;
        for (py::handle item : py::reinterpret_borrow<py::iterable>(itemsObject)) {
            uint64_t entity = 0;
            std::string key;
            std::string value;
            if (py::isinstance<py::dict>(item)) {
                py::dict dict = py::reinterpret_borrow<py::dict>(item);
                if (!dict.contains("handle") || !dict.contains("key") ||
                    !dict.contains("value")) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "batch property dict requires handle/key/value");
                }
                entity = ExtractEntityHandle(dict["handle"]);
                key = py::cast<std::string>(dict["key"]);
                value = py::cast<std::string>(dict["value"]);
            } else if (PySequence_Check(item.ptr()) &&
                       !PyUnicode_Check(item.ptr())) {
                py::sequence seq = py::reinterpret_borrow<py::sequence>(item);
                if (seq.size() != 3) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "batch property tuple must be (handle, key, value)");
                }
                entity = ExtractEntityHandle(seq[0]);
                key = py::cast<std::string>(seq[1]);
                value = py::cast<std::string>(seq[2]);
            } else {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch property item must be a dict or tuple");
            }
            if (native.size() >= kMaxBatchItems) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch count must be in [1, 100000]");
            }
            EngineAgentBatchPropertyItem desc{};
            desc.handle = entity;
            WriteFixedBytes(desc.key, sizeof(desc.key), key, "key");
            WriteFixedBytes(desc.value, sizeof(desc.value), value, "value");
            native.push_back(desc);
        }
        if (native.empty()) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "batch count must be in [1, 100000]");
        }
        CheckStatus(handle,
                    EngineAgent_BatchSetProperties(
                        handle, native.data(),
                        static_cast<uint32_t>(native.size())),
                    "batch set properties failed");
    }

    void batch_align_entities(py::object handlesObject, int axis,
                              float targetValue) const {
        const auto handle = RequireHandle();
        std::vector<uint64_t> values = CollectRawHandles(handlesObject);
        CheckStatus(handle,
                    EngineAgent_BatchAlignEntities(
                        handle, values.data(),
                        static_cast<uint32_t>(values.size()), axis,
                        targetValue),
                    "batch align failed");
    }

    void batch_scatter_entities(py::object handlesObject, py::object originObj,
                                py::object spacingObj, int columns) const {
        const auto handle = RequireHandle();
        std::vector<uint64_t> values = CollectRawHandles(handlesObject);
        const auto origin = ParseVec3(originObj, "origin");
        const auto spacing = ParseVec3(spacingObj, "spacing");
        float originValues[3] = {origin[0], origin[1], origin[2]};
        float spacingValues[3] = {spacing[0], spacing[1], spacing[2]};
        CheckStatus(handle,
                    EngineAgent_BatchScatterEntities(
                        handle, values.data(),
                        static_cast<uint32_t>(values.size()), originValues,
                        spacingValues, columns),
                    "batch scatter failed");
    }

    py::dict get_entity_transform(py::handle entity) const {
        const auto handle = RequireHandle();
        EngineAgentTransform transform{};
        CheckStatus(handle,
                    EngineAgent_GetEntityTransform(
                        handle,
                        EngineAgentEntityHandle{ExtractEntityHandle(entity)},
                        &transform),
                    "entity transform query failed");
        py::dict result;
        result["position"] = py::make_tuple(transform.position[0],
                                            transform.position[1],
                                            transform.position[2]);
        result["rotation"] = py::make_tuple(transform.rotation[0],
                                            transform.rotation[1],
                                            transform.rotation[2]);
        result["scale"] =
            py::make_tuple(transform.scale[0], transform.scale[1],
                           transform.scale[2]);
        return result;
    }

    std::string get_entity_property(py::handle entity,
                                    const std::string& key) const {
        const auto handle = RequireHandle();
        const std::string owned = RequireNoNul(key, "property key");
        if (owned.empty()) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "property key is required");
        }
        const EngineAgentEntityHandle raw{ExtractEntityHandle(entity)};
        return ReadString(
            256,
            [&](char* out, int cap) {
                return EngineAgent_GetEntityProperty(handle, raw,
                                                     owned.c_str(), out, cap);
            },
            "entity property query failed");
    }

    void pie_play() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_PiePlay(handle), "PIE play failed");
    }

    void pie_pause() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_PiePause(handle), "PIE pause failed");
    }

    void pie_step() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_PieStep(handle), "PIE step failed");
    }

    void pie_stop() const {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_PieStop(handle), "PIE stop failed");
    }

    void pie_inject_input(py::object eventsObject) const {
        const auto handle = RequireHandle();
        std::vector<EngineAgentInputEventDesc> native;
        for (py::handle item : py::reinterpret_borrow<py::iterable>(eventsObject)) {
            EngineAgentInputEventDesc event{};
            if (py::isinstance<py::dict>(item)) {
                py::dict dict = py::reinterpret_borrow<py::dict>(item);
                if (!dict.contains("code") || !dict.contains("value") ||
                    !dict.contains("device") || !dict.contains("action")) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "input event dict requires code/value/device/action");
                }
                event.code = py::cast<int32_t>(dict["code"]);
                event.value = py::cast<float>(dict["value"]);
                event.device = py::cast<uint8_t>(dict["device"]);
                event.action = py::cast<uint8_t>(dict["action"]);
            } else if (PySequence_Check(item.ptr()) &&
                       !PyUnicode_Check(item.ptr())) {
                py::sequence seq = py::reinterpret_borrow<py::sequence>(item);
                if (seq.size() != 4) {
                    throw EngineAgentError(
                        ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                        "input event tuple must be (code, value, device, action)");
                }
                event.code = py::cast<int32_t>(seq[0]);
                event.value = py::cast<float>(seq[1]);
                event.device = py::cast<uint8_t>(seq[2]);
                event.action = py::cast<uint8_t>(seq[3]);
            } else {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "input event must be a dict or tuple");
            }
            if (native.size() >= kMaxPieInputEvents) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_BUDGET_EXCEEDED,
                    "input batch exceeds PIE queue capacity (4096)");
            }
            native.push_back(event);
        }
        if (native.empty()) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "input batch is empty");
        }
        CheckStatus(handle,
                    EngineAgent_PieInjectInput(handle, native.data(),
                                               static_cast<uint32_t>(
                                                   native.size())),
                    "PIE inject input failed");
    }

    py::dict pie_info() const {
        const auto handle = RequireHandle();
        EngineAgentPieInfo info{};
        CheckStatus(handle, EngineAgent_GetPieInfo(handle, &info),
                    "PIE info query failed");
        py::dict result;
        result["state"] = info.state;
        result["step_requested"] = info.step_requested != 0;
        result["frame_index"] = info.frame_index;
        result["play_count"] = info.play_count;
        result["stop_count"] = info.stop_count;
        result["input_pending"] = info.input_pending;
        result["input_consumed"] = info.input_consumed;
        return result;
    }

    BranchScope begin_branch() {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_ForkBranch(handle),
                    "fork branch failed");
        return BranchScope(shared_from_this());
    }

    void CommitBranchInternal() {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_CommitBranch(handle),
                    "commit branch failed");
    }

    void RollbackBranchInternal() {
        const auto handle = RequireHandle();
        CheckStatus(handle, EngineAgent_RollbackBranch(handle),
                    "rollback branch failed");
    }

private:
    std::vector<uint64_t> CollectRawHandles(py::object handlesObject) const {
        std::vector<uint64_t> values;
        for (py::handle item : py::reinterpret_borrow<py::iterable>(handlesObject)) {
            if (values.size() >= kMaxBatchItems) {
                throw EngineAgentError(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "batch count must be in [1, 100000]");
            }
            values.push_back(ExtractEntityHandle(item));
        }
        if (values.empty()) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "batch count must be in [1, 100000]");
        }
        return values;
    }

    template <typename Fn>
    std::string ReadString(int initialCapacity, Fn&& call,
                           const char* fallback) const {
        int capacity = initialCapacity > 0 ? initialCapacity : 256;
        for (int attempt = 0; attempt < 16; ++attempt) {
            std::vector<char> buffer(static_cast<size_t>(capacity), '\0');
            const int status = call(buffer.data(), capacity);
            if (status == ENGINE_AGENT_OK) return std::string(buffer.data());
            if (status != ENGINE_AGENT_ERR_INVALID_ARGUMENT) {
                throw MakeSessionError(m_Handle, status, fallback);
            }
            if (capacity >= 64 * 1024 * 1024) break;
            capacity *= 2;
        }
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               "output buffer too small for string result");
    }

    EngineAgentSessionHandle m_Handle = nullptr;
};

BranchScope::~BranchScope() {
    if (!m_Active || m_Session == nullptr) return;
    m_Active = false;
    try {
        if (!m_Session->closed()) m_Session->RollbackBranchInternal();
    } catch (...) {
        // Destructor must not throw; native side already cleaned up destroyed
        // sessions.
    }
}

void BranchScope::commit() {
    if (!m_Active || m_Session == nullptr) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_STATE,
                               "branch scope is not active");
    }
    m_Session->CommitBranchInternal();
    m_Active = false;
}

void BranchScope::rollback() {
    if (!m_Active || m_Session == nullptr) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_STATE,
                               "branch scope is not active");
    }
    m_Session->RollbackBranchInternal();
    m_Active = false;
}

// ── Zero-copy frame observation (Buffer Protocol + DLPack) ──────────────

struct FrameSourceState {
    engine_agent::AgentFrameSource source;
    std::array<py::object, engine_agent::kAgentFrameChannelCount> owners;
};

engine_agent::AgentFrameSurface ParseChannelSurface(
    py::object object, engine_agent::AgentFrameChannel channel,
    uint32_t& width, uint32_t& height, bool& dimsSet) {
    using engine_agent::AgentFrameChannel;
    const char* name = "channel";
    uint32_t ndim = 2;
    uint32_t lastDim = 0;
    bool color = false;
    bool objectId = false;
    switch (channel) {
        case AgentFrameChannel::ColorRgba8:
            name = "color"; ndim = 3; lastDim = 4; color = true; break;
        case AgentFrameChannel::LinearDepth:
            name = "depth"; ndim = 2; break;
        case AgentFrameChannel::ObjectId:
            name = "object_id"; ndim = 2; objectId = true; break;
        case AgentFrameChannel::WorldNormal:
            name = "normal"; ndim = 3; lastDim = 3; break;
        case AgentFrameChannel::Velocity:
            name = "velocity"; ndim = 3; lastDim = 2; break;
    }
    if (!py::isinstance<py::buffer>(object)) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(name) + " must implement the Python buffer protocol");
    }
    py::buffer buffer = py::reinterpret_borrow<py::buffer>(object);
    py::buffer_info info = buffer.request();
    if (info.ndim != static_cast<py::ssize_t>(ndim)) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(name) + " has wrong number of dimensions");
    }
    const std::string format = info.format;
    if (color) {
        if (info.itemsize != 1 ||
            !(format == "B" || format == "b")) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "color must be uint8 RGBA8 bytes");
        }
    } else if (objectId) {
        if (info.itemsize != 4 || !(format == "I" || format == "L")) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "object_id must be uint32");
        }
    } else {
        if (info.itemsize != 4 || format != "f") {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   std::string(name) + " must be float32");
        }
    }
    if (ndim == 3 && info.shape[2] != static_cast<py::ssize_t>(lastDim)) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(name) + " last dimension must be " +
                std::to_string(lastDim));
    }
    const py::ssize_t h = info.shape[0];
    const py::ssize_t w = info.shape[1];
    if (h <= 0 || w <= 0 ||
        h > static_cast<py::ssize_t>(
                engine_agent::kAgentFrameMaxDimension) ||
        w > static_cast<py::ssize_t>(
                engine_agent::kAgentFrameMaxDimension)) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(name) + " dimensions out of range");
    }
    const uint32_t elementBytes =
        engine_agent::AgentFrameChannelElementBytes(channel);
    const uint32_t componentBytes = color ? 1u : 4u;
    for (py::ssize_t d = 0; d < info.ndim; ++d) {
        if (info.strides[d] < 0) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                std::string(name) + " negative strides are not supported");
        }
    }
    if (info.strides[1] != static_cast<py::ssize_t>(elementBytes)) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(name) +
                " must be contiguous along the width dimension");
    }
    if (ndim == 3 &&
        info.strides[2] != static_cast<py::ssize_t>(componentBytes)) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(name) +
                                   " component dimension must be contiguous");
    }
    const size_t minPitch = static_cast<size_t>(w) * elementBytes;
    size_t rowPitch = minPitch;
    if (h > 1) {
        if (info.strides[0] < static_cast<py::ssize_t>(minPitch)) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                std::string(name) + " row stride is smaller than row bytes");
        }
        rowPitch = static_cast<size_t>(info.strides[0]);
    }
    if (rowPitch % componentBytes != 0u) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(name) + " row stride is not DLPack divisible");
    }
    if (!dimsSet) {
        width = static_cast<uint32_t>(w);
        height = static_cast<uint32_t>(h);
        dimsSet = true;
    } else if (width != static_cast<uint32_t>(w) ||
               height != static_cast<uint32_t>(h)) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            std::string(name) + " dimensions differ from other channels");
    }
    if (info.ptr == nullptr) {
        throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                               std::string(name) + " buffer pointer is null");
    }
    engine_agent::AgentFrameSurface surface;
    surface.data = static_cast<const uint8_t*>(info.ptr);
    surface.width = static_cast<uint32_t>(w);
    surface.height = static_cast<uint32_t>(h);
    surface.rowPitchBytes = rowPitch == minPitch ? 0 : rowPitch;
    return surface;
}

class FrameSource {
public:
    FrameSource(uint64_t frameId, py::object color, py::object depth,
                py::object objectId, py::object normal, py::object velocity) {
        if (frameId == 0) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "frame_id must be non-zero");
        }
        auto state = std::make_shared<FrameSourceState>();
        for (auto& owner : state->owners) owner = py::none();
        state->source.frameId = frameId;
        uint32_t width = 0;
        uint32_t height = 0;
        bool dimsSet = false;
        const std::array<py::object, engine_agent::kAgentFrameChannelCount>
            objects{color, depth, objectId, normal, velocity};
        const std::array<engine_agent::AgentFrameChannel,
                         engine_agent::kAgentFrameChannelCount>
            channels{
                engine_agent::AgentFrameChannel::ColorRgba8,
                engine_agent::AgentFrameChannel::LinearDepth,
                engine_agent::AgentFrameChannel::ObjectId,
                engine_agent::AgentFrameChannel::WorldNormal,
                engine_agent::AgentFrameChannel::Velocity};
        engine_agent::AgentFrameSurface* surfaces[
            engine_agent::kAgentFrameChannelCount] = {
            &state->source.color, &state->source.depth,
            &state->source.objectId, &state->source.normal,
            &state->source.velocity};
        bool any = false;
        for (uint32_t i = 0; i < engine_agent::kAgentFrameChannelCount; ++i) {
            if (objects[i].is_none()) continue;
            *surfaces[i] = ParseChannelSurface(objects[i], channels[i], width,
                                               height, dimsSet);
            state->owners[i] = objects[i];
            any = true;
        }
        if (!any || !dimsSet) {
            throw EngineAgentError(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "frame source requires at least one channel");
        }
        state->source.width = width;
        state->source.height = height;
        m_State = std::move(state);
    }

    uint64_t frame_id() const { return m_State->source.frameId; }
    uint32_t width() const { return m_State->source.width; }
    uint32_t height() const { return m_State->source.height; }
    const std::shared_ptr<FrameSourceState>& state() const { return m_State; }

private:
    std::shared_ptr<FrameSourceState> m_State;
};

class FrameChannelView;

class FrameObservation {
public:
    FrameObservation(std::shared_ptr<FrameSourceState> state,
                     engine_agent::AgentFrameObservation observation)
        : m_State(std::move(state)), m_Observation(observation) {}

    uint64_t frame_id() const { return m_Observation.frameId; }
    uint32_t full_width() const { return m_Observation.fullWidth; }
    uint32_t full_height() const { return m_Observation.fullHeight; }
    uint32_t roi_x() const { return m_Observation.roiX; }
    uint32_t roi_y() const { return m_Observation.roiY; }
    uint32_t roi_width() const { return m_Observation.roiWidth; }
    uint32_t roi_height() const { return m_Observation.roiHeight; }
    uint32_t downsample() const { return m_Observation.downsample; }
    bool complete() const { return m_Observation.complete; }

    std::optional<FrameChannelView> color() const;
    std::optional<FrameChannelView> depth() const;
    std::optional<FrameChannelView> object_id() const;
    std::optional<FrameChannelView> normal() const;
    std::optional<FrameChannelView> velocity() const;

    std::optional<FrameChannelView> channel_view(
        engine_agent::AgentFrameChannel channel) const;

private:
    std::shared_ptr<FrameSourceState> m_State;
    engine_agent::AgentFrameObservation m_Observation;
};

class FrameChannelView {
public:
    FrameChannelView(std::shared_ptr<FrameSourceState> state,
                     engine_agent::AgentFrameChannelView view)
        : m_State(std::move(state)), m_View(view) {}

    std::string name() const {
        switch (m_View.channel) {
            case engine_agent::AgentFrameChannel::ColorRgba8: return "color";
            case engine_agent::AgentFrameChannel::LinearDepth: return "depth";
            case engine_agent::AgentFrameChannel::ObjectId: return "object_id";
            case engine_agent::AgentFrameChannel::WorldNormal: return "normal";
            case engine_agent::AgentFrameChannel::Velocity: return "velocity";
        }
        return "unknown";
    }

    uint32_t width() const { return m_View.width; }
    uint32_t height() const { return m_View.height; }
    uint32_t ndim() const {
        return m_View.channel == engine_agent::AgentFrameChannel::ColorRgba8 ||
                       m_View.channel ==
                           engine_agent::AgentFrameChannel::WorldNormal ||
                       m_View.channel == engine_agent::AgentFrameChannel::Velocity
                   ? 3u
                   : 2u;
    }
    py::ssize_t componentItemsize() const {
        return m_View.channel == engine_agent::AgentFrameChannel::ColorRgba8
                   ? 1
                   : 4;
    }
    const char* format() const {
        switch (m_View.channel) {
            case engine_agent::AgentFrameChannel::ColorRgba8: return "B";
            case engine_agent::AgentFrameChannel::LinearDepth: return "f";
            case engine_agent::AgentFrameChannel::ObjectId: return "I";
            case engine_agent::AgentFrameChannel::WorldNormal: return "f";
            case engine_agent::AgentFrameChannel::Velocity: return "f";
        }
        return "B";
    }
    std::string dtype() const {
        switch (m_View.channel) {
            case engine_agent::AgentFrameChannel::ColorRgba8: return "uint8";
            case engine_agent::AgentFrameChannel::LinearDepth: return "float32";
            case engine_agent::AgentFrameChannel::ObjectId: return "uint32";
            case engine_agent::AgentFrameChannel::WorldNormal: return "float32";
            case engine_agent::AgentFrameChannel::Velocity: return "float32";
        }
        return "uint8";
    }
    uint32_t element_bytes() const { return m_View.elementBytes; }
    py::ssize_t itemsize() const { return componentItemsize(); }
    std::vector<py::ssize_t> shape() const {
        if (ndim() == 3) {
            const uint32_t last = m_View.channel ==
                                          engine_agent::AgentFrameChannel::ColorRgba8
                                      ? 4u
                                      : (m_View.channel ==
                                                 engine_agent::AgentFrameChannel::WorldNormal
                                             ? 3u
                                             : 2u);
            return {m_View.height, m_View.width, last};
        }
        return {m_View.height, m_View.width};
    }
    std::vector<py::ssize_t> strides_elements() const {
        const py::ssize_t component = componentItemsize();
        const py::ssize_t row =
            static_cast<py::ssize_t>(m_View.rowStrideBytes) / component;
        const py::ssize_t pixel =
            static_cast<py::ssize_t>(m_View.pixelStrideBytes) / component;
        if (ndim() == 3) return {row, pixel, 1};
        return {row, pixel};
    }
    std::vector<py::ssize_t> strides_bytes() const {
        const py::ssize_t component = componentItemsize();
        const py::ssize_t row = static_cast<py::ssize_t>(m_View.rowStrideBytes);
        const py::ssize_t pixel =
            static_cast<py::ssize_t>(m_View.pixelStrideBytes);
        if (ndim() == 3) return {row, pixel, component};
        return {row, pixel};
    }
    uint64_t nbytes() const {
        uint64_t count = 1;
        for (py::ssize_t dimension : shape())
            count *= static_cast<uint64_t>(dimension);
        return count * static_cast<uint64_t>(componentItemsize());
    }
    uintptr_t data_ptr() const {
        return reinterpret_cast<uintptr_t>(m_View.data);
    }
    py::buffer_info buffer_info() const {
        return py::buffer_info(
            const_cast<uint8_t*>(m_View.data), componentItemsize(), format(),
            static_cast<py::ssize_t>(shape().size()), shape(), strides_bytes(),
            true);
    }
    py::object dlpack_device() const {
        return py::make_tuple(static_cast<int>(kDLCPU), 0);
    }
    py::object dlpack(py::object stream, py::object dl_device,
                      py::object copy, py::object max_version) const;

private:
    std::shared_ptr<FrameSourceState> m_State;
    engine_agent::AgentFrameChannelView m_View;
};

std::optional<FrameChannelView> FrameObservation::channel_view(
    engine_agent::AgentFrameChannel channel) const {
    const engine_agent::AgentFrameChannelView* view = nullptr;
    if (!engine_agent::FindAgentFrameChannel(m_Observation, channel, &view) ||
        view == nullptr) {
        return std::nullopt;
    }
    return FrameChannelView(m_State, *view);
}

std::optional<FrameChannelView> FrameObservation::color() const {
    return channel_view(engine_agent::AgentFrameChannel::ColorRgba8);
}
std::optional<FrameChannelView> FrameObservation::depth() const {
    return channel_view(engine_agent::AgentFrameChannel::LinearDepth);
}
std::optional<FrameChannelView> FrameObservation::object_id() const {
    return channel_view(engine_agent::AgentFrameChannel::ObjectId);
}
std::optional<FrameChannelView> FrameObservation::normal() const {
    return channel_view(engine_agent::AgentFrameChannel::WorldNormal);
}
std::optional<FrameChannelView> FrameObservation::velocity() const {
    return channel_view(engine_agent::AgentFrameChannel::Velocity);
}

struct DLPackHolder {
    DLManagedTensor managed{};
    std::shared_ptr<FrameSourceState>* state = nullptr;
    int64_t shape[3] = {0, 0, 0};
    int64_t strides[3] = {0, 0, 0};
};

void DLPackDeleter(DLManagedTensor* managed) {
    if (managed == nullptr) return;
    auto* holder = static_cast<DLPackHolder*>(managed->manager_ctx);
    if (holder != nullptr) {
        if (holder->state != nullptr) {
            if (Py_IsInitialized()) {
                py::gil_scoped_acquire gil;
                delete holder->state;
            }
            holder->state = nullptr;
        }
        delete holder;
    }
}

void DLPackCapsuleDestructor(PyObject* capsule) {
    const char* name = PyCapsule_GetName(capsule);
    if (name == nullptr) return;
    if (std::strcmp(name, "dltensor") == 0) {
        auto* managed = static_cast<DLManagedTensor*>(
            PyCapsule_GetPointer(capsule, "dltensor"));
        if (managed != nullptr && managed->deleter != nullptr)
            managed->deleter(managed);
    } else if (std::strcmp(name, "dltensor_versioned") == 0) {
        auto* managed = static_cast<DLManagedTensorVersioned*>(
            PyCapsule_GetPointer(capsule, "dltensor_versioned"));
        if (managed != nullptr && managed->deleter != nullptr)
            managed->deleter(managed);
    }
}

struct DLPackVersionedHolder {
    DLManagedTensorVersioned managed{};
    std::shared_ptr<FrameSourceState>* state = nullptr;
    int64_t shape[3] = {0, 0, 0};
    int64_t strides[3] = {0, 0, 0};
};

void DLPackVersionedDeleter(DLManagedTensorVersioned* managed) {
    if (managed == nullptr) return;
    auto* holder =
        static_cast<DLPackVersionedHolder*>(managed->manager_ctx);
    if (holder != nullptr) {
        if (holder->state != nullptr) {
            if (Py_IsInitialized()) {
                py::gil_scoped_acquire gil;
                delete holder->state;
            }
            holder->state = nullptr;
        }
        delete holder;
    }
}

py::object FrameChannelView::dlpack(py::object stream,
                                    py::object dl_device, py::object copy,
                                    py::object max_version) const {
    (void)stream;
    bool wantVersioned = false;
    if (PyTuple_Check(max_version.ptr()) &&
        PyTuple_Size(max_version.ptr()) >= 1) {
        PyObject* major = PyTuple_GetItem(max_version.ptr(), 0);
        if (PyLong_Check(major) && PyLong_AsLong(major) >= 1)
            wantVersioned = true;
    } else if (PyLong_Check(max_version.ptr()) &&
               PyLong_AsLong(max_version.ptr()) >= 1) {
        wantVersioned = true;
    }
    if (!dl_device.is_none()) {
        bool supported = false;
        if (PyTuple_Check(dl_device.ptr()) &&
            PyTuple_Size(dl_device.ptr()) == 2) {
            py::object typeObj = py::reinterpret_borrow<py::object>(
                PyTuple_GetItem(dl_device.ptr(), 0));
            py::object deviceObj = py::reinterpret_borrow<py::object>(
                PyTuple_GetItem(dl_device.ptr(), 1));
            if (PyLong_Check(typeObj.ptr()) && PyLong_Check(deviceObj.ptr())) {
                supported = PyLong_AsLong(typeObj.ptr()) == kDLCPU &&
                            PyLong_AsLong(deviceObj.ptr()) == 0;
            }
        }
        if (!supported) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_NOT_SUPPORTED,
                "only CPU DLPack device (1, 0) is supported");
        }
    }
    if (!copy.is_none() && copy.cast<bool>()) {
        throw EngineAgentError(
            ENGINE_AGENT_ERR_NOT_SUPPORTED,
            "copy=True is not supported by zero-copy DLPack export");
    }
    const auto shape = this->shape();
    const auto strides = strides_elements();
    auto fillTensor = [&](DLTensor& tensor, int64_t* shapeOut,
                          int64_t* stridesOut) {
        std::memset(&tensor, 0, sizeof(tensor));
        for (size_t i = 0; i < shape.size(); ++i) shapeOut[i] = shape[i];
        for (size_t i = 0; i < strides.size(); ++i) stridesOut[i] = strides[i];
        tensor.data = const_cast<uint8_t*>(m_View.data);
        tensor.device.device_type = kDLCPU;
        tensor.device.device_id = 0;
        tensor.ndim = static_cast<int32_t>(shape.size());
        tensor.dtype.lanes = 1;
        switch (m_View.channel) {
            case engine_agent::AgentFrameChannel::ColorRgba8:
                tensor.dtype.code = kDLUInt;
                tensor.dtype.bits = 8;
                break;
            case engine_agent::AgentFrameChannel::LinearDepth:
            case engine_agent::AgentFrameChannel::WorldNormal:
            case engine_agent::AgentFrameChannel::Velocity:
                tensor.dtype.code = kDLFloat;
                tensor.dtype.bits = 32;
                break;
            case engine_agent::AgentFrameChannel::ObjectId:
                tensor.dtype.code = kDLUInt;
                tensor.dtype.bits = 32;
                break;
        }
        tensor.shape = shapeOut;
        tensor.strides = stridesOut;
        tensor.byte_offset = 0;
    };
    if (wantVersioned) {
        auto* holder = new DLPackVersionedHolder();
        holder->state = new std::shared_ptr<FrameSourceState>(m_State);
        DLManagedTensorVersioned& managed = holder->managed;
        managed.version.major = 1;
        managed.version.minor = 0;
        managed.manager_ctx = holder;
        managed.deleter = &DLPackVersionedDeleter;
        managed.flags = DLPACK_FLAG_BITMASK_READ_ONLY;
        fillTensor(managed.dl_tensor, holder->shape, holder->strides);
        PyObject* capsule = PyCapsule_New(
            &managed, "dltensor_versioned", &DLPackCapsuleDestructor);
        if (capsule == nullptr) {
            DLPackVersionedDeleter(&managed);
            throw py::error_already_set();
        }
        return py::reinterpret_steal<py::object>(capsule);
    }
    auto* holder = new DLPackHolder();
    holder->state = new std::shared_ptr<FrameSourceState>(m_State);
    DLManagedTensor& managed = holder->managed;
    managed.manager_ctx = holder;
    managed.deleter = &DLPackDeleter;
    fillTensor(managed.dl_tensor, holder->shape, holder->strides);
    PyObject* capsule =
        PyCapsule_New(&managed, "dltensor", &DLPackCapsuleDestructor);
    if (capsule == nullptr) {
        DLPackDeleter(&managed);
        throw py::error_already_set();
    }
    return py::reinterpret_steal<py::object>(capsule);
}

class FrameObserver {
public:
    FrameObservation observe(const FrameSource& source, uint32_t channels,
                             uint32_t roiX, uint32_t roiY, uint32_t roiWidth,
                             uint32_t roiHeight, uint32_t downsample) {
        engine_agent::AgentFrameObservation observation{};
        if (!source.state() ||
            !m_Observer.Observe(source.state()->source, channels, roiX, roiY,
                                roiWidth, roiHeight, downsample,
                                observation)) {
            throw EngineAgentError(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "frame observation rejected (stale frame id or invalid "
                "channels/ROI/downsample)");
        }
        return FrameObservation(source.state(), observation);
    }

    uint64_t observed_count() const { return m_Observer.ObservedCount(); }
    void reset() { m_Observer.Reset(); }

private:
    engine_agent::AgentFrameObserver m_Observer;
};

}  // namespace

PYBIND11_MODULE(_engine_agent_py, m) {
    m.doc() = "EngineAgent in-process native SDK (C ABI v1.x)";

    g_EngineAgentErrorType = PyErr_NewException(
        "engine_agent.EngineAgentError", PyExc_RuntimeError, nullptr);
    if (g_EngineAgentErrorType == nullptr) throw py::error_already_set();
    Py_INCREF(g_EngineAgentErrorType);
    m.add_object("EngineAgentError",
                 py::reinterpret_borrow<py::object>(g_EngineAgentErrorType));
    py::register_exception_translator([](std::exception_ptr pointer) {
        try {
            if (pointer) std::rethrow_exception(pointer);
        } catch (const EngineAgentError& error) {
            if (g_EngineAgentErrorType == nullptr) return;
            PyObject* args = Py_BuildValue("(s)", error.what());
            if (args == nullptr) return;
            PyObject* instance =
                PyObject_CallObject(g_EngineAgentErrorType, args);
            Py_DECREF(args);
            if (instance == nullptr) return;
            PyObject* code = PyLong_FromLong(error.code());
            if (code != nullptr) {
                PyObject_SetAttrString(instance, "code", code);
                Py_DECREF(code);
            }
            PyObject* audit = PyLong_FromUnsignedLongLong(
                error.auditSequence());
            if (audit != nullptr) {
                PyObject_SetAttrString(instance, "audit_sequence", audit);
                Py_DECREF(audit);
            }
            PyErr_SetObject(g_EngineAgentErrorType, instance);
            Py_DECREF(instance);
        }
    });

    auto addInt = [&](const char* name, long long value) {
        if (PyModule_AddIntConstant(m.ptr(), name, value) != 0)
            throw py::error_already_set();
    };
    addInt("ABI_VERSION", ENGINE_AGENT_ABI_VERSION);
    addInt("MAX_BATCH_ITEMS", static_cast<long long>(kMaxBatchItems));
    addInt("MAX_PIE_INPUT_EVENTS", static_cast<long long>(kMaxPieInputEvents));
    addInt("PERMISSION_READ_ONLY", ENGINE_AGENT_PERMISSION_READ_ONLY);
    addInt("PERMISSION_SCENE_AUTHORING",
           ENGINE_AGENT_PERMISSION_SCENE_AUTHORING);
    addInt("PERMISSION_ASSET_PIPELINE",
           ENGINE_AGENT_PERMISSION_ASSET_PIPELINE);
    addInt("PERMISSION_SHADER_COMPILE",
           ENGINE_AGENT_PERMISSION_SHADER_COMPILE);
    addInt("PERMISSION_RUNTIME_PLAY", ENGINE_AGENT_PERMISSION_RUNTIME_PLAY);
    addInt("PERMISSION_FILE_IO", ENGINE_AGENT_PERMISSION_FILE_IO);
    addInt("PERMISSION_ALL", ENGINE_AGENT_PERMISSION_ALL);
    addInt("ERR_INVALID_ARGUMENT", ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    addInt("ERR_INVALID_HANDLE", ENGINE_AGENT_ERR_INVALID_HANDLE);
    addInt("ERR_NOT_FOUND", ENGINE_AGENT_ERR_NOT_FOUND);
    addInt("ERR_PERMISSION_DENIED", ENGINE_AGENT_ERR_PERMISSION_DENIED);
    addInt("ERR_BUDGET_EXCEEDED", ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    addInt("ERR_PREEMPTED", ENGINE_AGENT_ERR_PREEMPTED);
    addInt("ERR_PATH_REJECTED", ENGINE_AGENT_ERR_PATH_REJECTED);
    addInt("ERR_NOT_SUPPORTED", ENGINE_AGENT_ERR_NOT_SUPPORTED);
    addInt("ERR_REPLAY_MISMATCH", ENGINE_AGENT_ERR_REPLAY_MISMATCH);
    addInt("ERR_INVALID_STATE", ENGINE_AGENT_ERR_INVALID_STATE);
    addInt("CHANNEL_COLOR",
           static_cast<long long>(static_cast<uint32_t>(
               engine_agent::AgentFrameChannel::ColorRgba8)));
    addInt("CHANNEL_DEPTH",
           static_cast<long long>(static_cast<uint32_t>(
               engine_agent::AgentFrameChannel::LinearDepth)));
    addInt("CHANNEL_OBJECT_ID",
           static_cast<long long>(static_cast<uint32_t>(
               engine_agent::AgentFrameChannel::ObjectId)));
    addInt("CHANNEL_NORMAL",
           static_cast<long long>(static_cast<uint32_t>(
               engine_agent::AgentFrameChannel::WorldNormal)));
    addInt("CHANNEL_VELOCITY",
           static_cast<long long>(static_cast<uint32_t>(
               engine_agent::AgentFrameChannel::Velocity)));
    addInt("CHANNEL_ALL",
           static_cast<long long>(engine_agent::kAgentFrameChannelAll));
    addInt("SPATIAL_MAX_ENTITIES",
           ENGINE_AGENT_SPATIAL_MAX_ENTITIES);
    addInt("SPATIAL_MAX_PAIR_ENTITIES",
           ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES);
    addInt("HEALTH_MAX_ENTITIES", ENGINE_AGENT_HEALTH_MAX_ENTITIES);
    addInt("HEALTH_MAX_SHADER_ERRORS",
           ENGINE_AGENT_HEALTH_MAX_SHADER_ERRORS);
    addInt("RELATIVE_DISJOINT", ENGINE_AGENT_RELATIVE_DISJOINT);
    addInt("RELATIVE_INSIDE", ENGINE_AGENT_RELATIVE_INSIDE);
    addInt("RELATIVE_OVERLAPPING", ENGINE_AGENT_RELATIVE_OVERLAPPING);
    addInt("RELATIVE_ABOVE", ENGINE_AGENT_RELATIVE_ABOVE);
    addInt("RELATIVE_BELOW", ENGINE_AGENT_RELATIVE_BELOW);
    addInt("RELATIVE_LEFT", ENGINE_AGENT_RELATIVE_LEFT);
    addInt("RELATIVE_RIGHT", ENGINE_AGENT_RELATIVE_RIGHT);
    addInt("RELATIVE_IN_FRONT", ENGINE_AGENT_RELATIVE_IN_FRONT);
    addInt("RELATIVE_BEHIND", ENGINE_AGENT_RELATIVE_BEHIND);
    addInt("HEALTH_SEVERITY_INFO",
           ENGINE_AGENT_HEALTH_SEVERITY_INFO);
    addInt("HEALTH_SEVERITY_WARNING",
           ENGINE_AGENT_HEALTH_SEVERITY_WARNING);
    addInt("HEALTH_SEVERITY_ERROR", ENGINE_AGENT_HEALTH_SEVERITY_ERROR);
    addInt("HEALTH_ISSUE_MISSING_ASSET_GUID",
           ENGINE_AGENT_HEALTH_ISSUE_MISSING_ASSET_GUID);
    addInt("HEALTH_ISSUE_BROKEN_ASSET_REFERENCE",
           ENGINE_AGENT_HEALTH_ISSUE_BROKEN_ASSET_REFERENCE);
    addInt("HEALTH_ISSUE_ZERO_WEIGHT_VERTEX",
           ENGINE_AGENT_HEALTH_ISSUE_ZERO_WEIGHT_VERTEX);
    addInt("HEALTH_ISSUE_NON_NORMALIZED_WEIGHT",
           ENGINE_AGENT_HEALTH_ISSUE_NON_NORMALIZED_WEIGHT);
    addInt("HEALTH_ISSUE_UV_OVERLAP",
           ENGINE_AGENT_HEALTH_ISSUE_UV_OVERLAP);
    addInt("HEALTH_ISSUE_UV_STRETCH",
           ENGINE_AGENT_HEALTH_ISSUE_UV_STRETCH);
    addInt("HEALTH_ISSUE_FLIPPED_NORMAL",
           ENGINE_AGENT_HEALTH_ISSUE_FLIPPED_NORMAL);
    addInt("HEALTH_ISSUE_NON_MANIFOLD_EDGE",
           ENGINE_AGENT_HEALTH_ISSUE_NON_MANIFOLD_EDGE);
    addInt("HEALTH_ISSUE_SHADER_COMPILE_ERROR",
           ENGINE_AGENT_HEALTH_ISSUE_SHADER_COMPILE_ERROR);
    addInt("HEALTH_ISSUE_LARGE_SCALE",
           ENGINE_AGENT_HEALTH_ISSUE_LARGE_SCALE);
    addInt("HEALTH_ISSUE_INVALID_SCALE",
           ENGINE_AGENT_HEALTH_ISSUE_INVALID_SCALE);

    m.def("abi_version", []() { return EngineAgent_GetAbiVersion(); });
    m.def("replay_stepper_trace_jsonl",
          [](const std::string& jsonl) -> uint64_t {
              const std::string owned =
                  RequireNoNul(jsonl, "trace JSONL");
              uint64_t hash = 0;
              const int status =
                  EngineAgent_ReplayStepperTraceJsonl(owned.c_str(), &hash);
              if (status != ENGINE_AGENT_OK) {
                  throw EngineAgentError(status, DefaultMessage(status));
              }
              return hash;
          });
    m.def("spatial_raycast", &SpatialRaycast, py::arg("origin"),
          py::arg("direction"), py::arg("entities"),
          py::arg("max_distance"));
    m.def("spatial_find_overlaps", &SpatialFindOverlaps,
          py::arg("entities"));
    m.def("spatial_find_penetrations", &SpatialFindPenetrations,
          py::arg("entities"));
    m.def("spatial_find_floating", &SpatialFindFloatingEntities,
          py::arg("entities"), py::arg("ground_y") = 0.0f,
          py::arg("tolerance") = 0.01f);
    m.def("spatial_is_supported", &SpatialIsSupported, py::arg("box"),
          py::arg("self_id"), py::arg("others"), py::arg("ground_y") = 0.0f,
          py::arg("tolerance") = 0.01f);
    m.def("spatial_classify_relation", &SpatialClassifyRelation,
          py::arg("subject"), py::arg("reference"),
          py::arg("view_forward"));
    m.def("spatial_find_aabbs_in_frustum", &SpatialFindAabbsInFrustum,
          py::arg("entities"), py::arg("matrix"));
    m.def("spatial_query_occlusion", &SpatialQueryOcclusion,
          py::arg("observer"), py::arg("target"), py::arg("occluders"));
    m.def("health_collect_issues", &HealthCollectIssues,
          py::arg("entities"), py::arg("shader_errors") = py::none(),
          py::arg("scale_min") = 0.001f, py::arg("scale_max") = 100.0f,
          py::arg("max_uv_stretch") = 3.0f);

    py::class_<EntityHandle>(m, "EntityHandle")
        .def(py::init<>())
        .def(py::init<uint64_t>())
        .def_property_readonly("value", &EntityHandle::value)
        .def_property_readonly("is_valid", &EntityHandle::is_valid)
        .def("__bool__", &EntityHandle::is_valid)
        .def("__int__", &EntityHandle::value)
        .def("__index__", &EntityHandle::value)
        .def("__eq__",
             [](const EntityHandle& self, py::object other) {
                 if (py::isinstance<EntityHandle>(other)) {
                     return self == py::cast<EntityHandle>(other);
                 }
                 if (PyLong_Check(other.ptr())) {
                     return self.value() ==
                            py::cast<uint64_t>(other);
                 }
                 return false;
             })
        .def("__hash__",
             [](const EntityHandle& self) {
                 return std::hash<uint64_t>{}(self.value());
             })
        .def("__repr__", [](const EntityHandle& self) {
            return "EntityHandle(" + std::to_string(self.value()) + ")";
        });

    py::class_<BranchScope>(m, "BranchScope")
        .def_property_readonly("is_active", &BranchScope::is_active)
        .def("commit", &BranchScope::commit)
        .def("rollback", &BranchScope::rollback)
        .def("__enter__",
             [](BranchScope& self) -> BranchScope& { return self; },
             py::return_value_policy::reference_internal)
        .def("__exit__",
             [](BranchScope& scope, py::object, py::object, py::object) {
                 if (!scope.is_active()) return false;
                 try {
                     scope.rollback();
                 } catch (...) {
                 }
                 return false;
             });

    py::class_<Session, std::shared_ptr<Session>>(m, "Session")
        .def(py::init<uint32_t, uint32_t, uint32_t, const std::string&>(),
             py::arg("permissions") = ENGINE_AGENT_PERMISSION_READ_ONLY |
                                      ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
             py::arg("max_entities_per_transaction") = 1024u,
             py::arg("max_step_milliseconds") = 16u,
             py::arg("actor_tag") = "agent:default")
        .def_property_readonly("closed", &Session::closed)
        .def("close", &Session::Close)
        .def_property_readonly("actor_tag", &Session::actor_tag)
        .def_property_readonly("permission_mask", &Session::permission_mask)
        .def_property_readonly("is_preempted", &Session::is_preempted)
        .def_property_readonly("entity_count", &Session::entity_count)
        .def_property_readonly("audit_count", &Session::audit_count)
        .def_property_readonly("schema_count", &Session::schema_count)
        .def_property_readonly("action_count", &Session::action_count)
        .def_property_readonly("trace_count", &Session::trace_count)
        .def("has_permission", &Session::has_permission)
        .def("get_audit_entry", &Session::get_audit_entry)
        .def("get_schema", &Session::get_schema)
        .def("get_schema_field", &Session::get_schema_field)
        .def("get_action", &Session::get_action)
        .def("create_entity", &Session::create_entity)
        .def("destroy_entity", &Session::destroy_entity)
        .def("is_entity_handle_valid", &Session::is_entity_handle_valid)
        .def("set_project_root", &Session::set_project_root)
        .def("validate_path", &Session::validate_path)
        .def("begin_transaction", &Session::begin_transaction)
        .def("commit_transaction", &Session::commit_transaction)
        .def("cancel_transaction", &Session::cancel_transaction)
        .def("record_entity_modifications",
             &Session::record_entity_modifications)
        .def("record_step_time", &Session::record_step_time)
        .def_property_readonly("budget_info", &Session::budget_info)
        .def("notify_human_input", &Session::notify_human_input)
        .def("clear_preemption", &Session::clear_preemption)
        .def("configure_stepper", &Session::configure_stepper)
        .def("step_frames", &Session::step_frames)
        .def_property_readonly("stepper_info", &Session::stepper_info)
        .def_property_readonly("branch_info", &Session::branch_info)
        .def("clear_diff_summary", &Session::clear_diff_summary)
        .def_property_readonly("diff_info", &Session::diff_info)
        .def("record_pass_timing", &Session::record_pass_timing)
        .def("export_trace_jsonl", &Session::export_trace_jsonl)
        .def("batch_create_entities", &Session::batch_create_entities)
        .def("batch_set_transforms", &Session::batch_set_transforms)
        .def("batch_set_properties", &Session::batch_set_properties)
        .def("batch_align_entities", &Session::batch_align_entities)
        .def("batch_scatter_entities", &Session::batch_scatter_entities)
        .def("get_entity_transform", &Session::get_entity_transform)
        .def("get_entity_property", &Session::get_entity_property)
        .def("pie_play", &Session::pie_play)
        .def("pie_pause", &Session::pie_pause)
        .def("pie_step", &Session::pie_step)
        .def("pie_stop", &Session::pie_stop)
        .def("pie_inject_input", &Session::pie_inject_input)
        .def_property_readonly("pie_info", &Session::pie_info)
        .def("begin_branch", &Session::begin_branch)
        .def("__enter__",
             [](Session& self) -> Session& { return self; },
             py::return_value_policy::reference_internal)
        .def("__exit__",
             [](Session& session, py::object, py::object, py::object) {
                 session.Close();
                 return false;
             });

    py::class_<FrameSource>(m, "FrameSource")
        .def(py::init<uint64_t, py::object, py::object, py::object,
                      py::object, py::object>(),
             py::arg("frame_id"), py::arg("color") = py::none(),
             py::arg("depth") = py::none(), py::arg("object_id") = py::none(),
             py::arg("normal") = py::none(), py::arg("velocity") = py::none())
        .def_property_readonly("frame_id", &FrameSource::frame_id)
        .def_property_readonly("width", &FrameSource::width)
        .def_property_readonly("height", &FrameSource::height);

    py::class_<FrameChannelView>(m, "FrameChannelView", py::buffer_protocol())
        .def_property_readonly("name", &FrameChannelView::name)
        .def_property_readonly("width", &FrameChannelView::width)
        .def_property_readonly("height", &FrameChannelView::height)
        .def_property_readonly(
            "shape",
            [](const FrameChannelView& view) {
                auto shape = view.shape();
                py::tuple result(shape.size());
                for (size_t i = 0; i < shape.size(); ++i)
                    result[i] = shape[i];
                return result;
            })
        .def_property_readonly(
            "strides",
            [](const FrameChannelView& view) {
                auto strides = view.strides_bytes();
                py::tuple result(strides.size());
                for (size_t i = 0; i < strides.size(); ++i)
                    result[i] = strides[i];
                return result;
            })
        .def_property_readonly("dtype", &FrameChannelView::dtype)
        .def_property_readonly("itemsize", &FrameChannelView::itemsize)
        .def_property_readonly("element_bytes", &FrameChannelView::element_bytes)
        .def_property_readonly("nbytes", &FrameChannelView::nbytes)
        .def_property_readonly("data_ptr", &FrameChannelView::data_ptr)
        .def_buffer([](FrameChannelView& view) {
            return view.buffer_info();
        })
        .def("__dlpack_device__", &FrameChannelView::dlpack_device)
        .def("__dlpack__", &FrameChannelView::dlpack,
             py::arg("stream") = py::none(),
             py::arg("dl_device") = py::none(),
             py::arg("copy") = py::none(),
             py::arg("max_version") = py::none());

    py::class_<FrameObservation>(m, "FrameObservation")
        .def_property_readonly("frame_id", &FrameObservation::frame_id)
        .def_property_readonly("full_width", &FrameObservation::full_width)
        .def_property_readonly("full_height", &FrameObservation::full_height)
        .def_property_readonly("roi_x", &FrameObservation::roi_x)
        .def_property_readonly("roi_y", &FrameObservation::roi_y)
        .def_property_readonly("roi_width", &FrameObservation::roi_width)
        .def_property_readonly("roi_height", &FrameObservation::roi_height)
        .def_property_readonly("downsample", &FrameObservation::downsample)
        .def_property_readonly("complete", &FrameObservation::complete)
        .def_property_readonly("color", &FrameObservation::color)
        .def_property_readonly("depth", &FrameObservation::depth)
        .def_property_readonly("object_id", &FrameObservation::object_id)
        .def_property_readonly("normal", &FrameObservation::normal)
        .def_property_readonly("velocity", &FrameObservation::velocity);

    py::class_<FrameObserver>(m, "FrameObserver")
        .def(py::init<>())
        .def("observe", &FrameObserver::observe,
             py::arg("source"),
             py::arg("channels") = engine_agent::kAgentFrameChannelAll,
             py::arg("roi_x") = 0u, py::arg("roi_y") = 0u,
             py::arg("roi_width") = 0u, py::arg("roi_height") = 0u,
             py::arg("downsample") = 1u)
        .def_property_readonly("observed_count",
                               &FrameObserver::observed_count)
        .def("reset", &FrameObserver::reset);
}
