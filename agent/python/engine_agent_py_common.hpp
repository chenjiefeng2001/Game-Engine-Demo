#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace engine_agent_py {

class EngineAgentError : public std::runtime_error {
public:
    EngineAgentError(int code, std::string message,
                     uint64_t auditSequence = 0)
        : std::runtime_error(std::move(message)),
          m_Code(code),
          m_AuditSequence(auditSequence) {}

    int code() const noexcept { return m_Code; }
    uint64_t auditSequence() const noexcept { return m_AuditSequence; }

private:
    int m_Code;
    uint64_t m_AuditSequence;
};

}  // namespace engine_agent_py
