#pragma once

#include <QVector>
#include <QUuid>

#include <optional>

namespace kwm::restoration
{

enum class WindowMatchStatus
{
    Matched,
    Missing,
    Ambiguous
};

struct WindowMatchDecision
{
    QUuid applicationId;
    QUuid expectedWindowId;
    WindowMatchStatus status = WindowMatchStatus::Missing;
    std::optional<QUuid> runtimeWindowId;
    QVector<QUuid> candidateRuntimeWindowIds;

    bool operator==(const WindowMatchDecision &) const = default;
};

} // namespace kwm::restoration
