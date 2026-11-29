#pragma once

#include "restoration/restoration_plan.h"
#include "restoration/runtime_snapshot.h"

#include <QHash>
#include <QVector>

#include <optional>

namespace kwm::restoration
{

struct DesktopResolution
{
    QUuid logicalDesktopId;
    std::optional<QUuid> runtimeDesktopId;
    bool willBeCreated = false;
    int createPosition = -1;

    bool isAvailable() const
    {
        return runtimeDesktopId.has_value() || willBeCreated;
    }
};

struct DesktopMappingResult
{
    QHash<QUuid, DesktopResolution> resolutions;
    QVector<PlanAction> createActions;
    QVector<PlanDiagnostic> diagnostics;

    [[nodiscard]] const DesktopResolution *find(const QUuid &logicalDesktopId) const;
};

class DesktopMapper final
{
    public:
    [[nodiscard]] static DesktopMappingResult resolve(const profiles::Profile &profile,
                                                       const RuntimeSnapshot &snapshot,
                                                       const QVector<DesktopMapping> &mappings);
};

} // namespace kwm::restoration
