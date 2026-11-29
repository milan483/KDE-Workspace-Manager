#include "restoration/desktop_mapper.h"

#include <QHash>
#include <QSet>

#include <algorithm>

namespace kwm::restoration
{
namespace
{

struct DesktopToken
{
    QUuid logicalId;
    bool isProfileDesktop = false;
};

PlanDiagnostic diagnostic(DiagnosticSeverity severity, PlanDiagnosticCode code,
                          const QString &message, const QUuid &desktopId = {})
{
    PlanDiagnostic result;
    result.severity = severity;
    result.code = code;
    result.message = message;
    result.desktopId = desktopId;
    return result;
}

} // namespace

const DesktopResolution *DesktopMappingResult::find(const QUuid &logicalDesktopId) const
{
    const auto it = resolutions.constFind(logicalDesktopId);
    return it == resolutions.cend() ? nullptr : &it.value();
}

DesktopMappingResult DesktopMapper::resolve(const profiles::Profile &profile,
                                            const RuntimeSnapshot &snapshot,
                                            const QVector<DesktopMapping> &mappings)
{
    DesktopMappingResult result;
    QHash<QUuid, int> runtimePositions;
    for (qsizetype index = 0; index < snapshot.desktops.size(); ++index)
    {
        runtimePositions.insert(snapshot.desktops.at(index).id, static_cast<int>(index));
    }

    QSet<QUuid> profileDesktopIds;
    for (const profiles::VirtualDesktop &desktop : profile.virtualDesktops)
    {
        profileDesktopIds.insert(desktop.id);
    }

    QHash<QUuid, QVector<DesktopMapping>> mappingsByLogicalId;
    for (const DesktopMapping &mapping : mappings)
    {
        if (mapping.profileId.isNull())
        {
            if (!mapping.logicalDesktopId.isNull() && profileDesktopIds.contains(mapping.logicalDesktopId))
            {
                mappingsByLogicalId[mapping.logicalDesktopId].push_back(mapping);
            }
            else
            {
                result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                        PlanDiagnosticCode::InvalidDesktopMapping,
                                                        QStringLiteral("Desktop mapping contains a null profile identifier and an unknown logical desktop."),
                                                        mapping.logicalDesktopId));
            }
            continue;
        }
        if (mapping.profileId != profile.id)
        {
            continue;
        }
        if (mapping.logicalDesktopId.isNull() || !profileDesktopIds.contains(mapping.logicalDesktopId))
        {
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::InvalidDesktopMapping,
                                                    QStringLiteral("Desktop mapping contains a null or unknown logical identifier."),
                                                    mapping.logicalDesktopId));
            continue;
        }
        mappingsByLogicalId[mapping.logicalDesktopId].push_back(mapping);
    }

    QHash<QUuid, QUuid> runtimeToLogical;
    QSet<QUuid> collidedRuntimeIds;
    QSet<QUuid> invalidLogicalIds;
    for (const profiles::VirtualDesktop &desktop : profile.virtualDesktops)
    {
        const QVector<DesktopMapping> entries = mappingsByLogicalId.value(desktop.id);
        if (entries.isEmpty())
        {
            continue;
        }
        if (entries.size() != 1)
        {
            invalidLogicalIds.insert(desktop.id);
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::DuplicateDesktopMapping,
                                                    QStringLiteral("A logical profile desktop has more than one runtime mapping."),
                                                    desktop.id));
            continue;
        }
        if (entries.first().profileId.isNull())
        {
            invalidLogicalIds.insert(desktop.id);
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::InvalidDesktopMapping,
                                                    QStringLiteral("The explicit desktop mapping has a null profile identifier."),
                                                    desktop.id));
            continue;
        }
        const QUuid runtimeId = entries.first().runtimeDesktopId;
        if (runtimeId.isNull())
        {
            invalidLogicalIds.insert(desktop.id);
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::InvalidDesktopMapping,
                                                    QStringLiteral("The explicit desktop mapping has a null runtime identifier."),
                                                    desktop.id));
            continue;
        }
        if (!runtimePositions.contains(runtimeId))
        {
            invalidLogicalIds.insert(desktop.id);
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::StaleDesktopMapping,
                                                    QStringLiteral("The mapped KWin desktop no longer exists."), desktop.id));
            continue;
        }
        if (collidedRuntimeIds.contains(runtimeId))
        {
            invalidLogicalIds.insert(desktop.id);
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::DesktopMappingCollision,
                                                    QStringLiteral("Multiple logical profile desktops map to the same KWin desktop."),
                                                    desktop.id));
            continue;
        }
        const auto existing = runtimeToLogical.constFind(runtimeId);
        if (existing != runtimeToLogical.cend())
        {
            invalidLogicalIds.insert(desktop.id);
            invalidLogicalIds.insert(existing.value());
            result.resolutions.remove(existing.value());
            result.resolutions.remove(desktop.id);
            runtimeToLogical.remove(runtimeId);
            collidedRuntimeIds.insert(runtimeId);
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::DesktopMappingCollision,
                                                    QStringLiteral("Multiple logical profile desktops map to the same KWin desktop."),
                                                    desktop.id));
            continue;
        }
        runtimeToLogical.insert(runtimeId, desktop.id);
        result.resolutions.insert(desktop.id, {desktop.id, runtimeId, false, -1});
    }

    int previousRuntimePosition = -1;
    QVector<int> mappedPositions;
    for (const profiles::VirtualDesktop &desktop : profile.virtualDesktops)
    {
        const DesktopResolution *resolution = result.find(desktop.id);
        if (!resolution || !resolution->runtimeDesktopId.has_value())
        {
            continue;
        }
        const int position = runtimePositions.value(*resolution->runtimeDesktopId, -1);
        mappedPositions.push_back(position);
        if (position <= previousRuntimePosition)
        {
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::DesktopOrderMismatch,
                                                    QStringLiteral("Mapped profile desktops are not in profile order; existing desktops will not be reordered."),
                                                    desktop.id));
            break;
        }
        previousRuntimePosition = position;
    }

    for (qsizetype index = 1; index < mappedPositions.size(); ++index)
    {
        if (mappedPositions.at(index) - mappedPositions.at(index - 1) > 1)
        {
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Warning,
                                                    PlanDiagnosticCode::DesktopGroupNotContiguous,
                                                    QStringLiteral("Mapped profile desktops are separated by unrelated desktops; their order will be preserved without moving unrelated desktops.")));
            break;
        }
    }

    QVector<DesktopToken> plannedOrder;
    plannedOrder.reserve(snapshot.desktops.size() + profile.virtualDesktops.size());
    for (const RuntimeDesktop &desktop : snapshot.desktops)
    {
        plannedOrder.push_back({runtimeToLogical.value(desktop.id), runtimeToLogical.contains(desktop.id)});
    }

    for (qsizetype index = 0; index < profile.virtualDesktops.size(); ++index)
    {
        const profiles::VirtualDesktop &desktop = profile.virtualDesktops.at(index);
        if (invalidLogicalIds.contains(desktop.id))
        {
            continue;
        }
        const DesktopResolution *existingResolution = result.find(desktop.id);
        if (existingResolution && existingResolution->runtimeDesktopId.has_value())
        {
            continue;
        }
        if (mappingsByLogicalId.contains(desktop.id))
        {
            continue;
        }
        if (!snapshot.desktopCreationSupported)
        {
            result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Blocker,
                                                    PlanDiagnosticCode::DesktopCreationUnsupported,
                                                    QStringLiteral("KWin runtime inspection reports that desktop creation is unsupported."),
                                                    desktop.id));
            result.resolutions.insert(desktop.id, {desktop.id, std::nullopt, false, -1});
            continue;
        }

        int insertionPosition = static_cast<int>(plannedOrder.size());
        bool foundPrevious = false;
        for (qsizetype previous = index - 1; previous >= 0; --previous)
        {
            const QUuid previousId = profile.virtualDesktops.at(previous).id;
            const auto previousResolution = result.resolutions.constFind(previousId);
            if (previousResolution == result.resolutions.cend() || !previousResolution->isAvailable())
            {
                continue;
            }
            const auto token = std::find_if(plannedOrder.cbegin(), plannedOrder.cend(), [&previousId, &previousResolution](const DesktopToken &candidate) {
                return candidate.isProfileDesktop && candidate.logicalId == previousId;
            });
            if (token != plannedOrder.cend())
            {
                insertionPosition = static_cast<int>(std::distance(plannedOrder.cbegin(), token)) + 1;
                foundPrevious = true;
                break;
            }
        }

        if (!foundPrevious)
        {
            for (qsizetype next = index + 1; next < profile.virtualDesktops.size(); ++next)
            {
                const QUuid nextId = profile.virtualDesktops.at(next).id;
                const auto nextResolution = result.resolutions.constFind(nextId);
                if (nextResolution == result.resolutions.cend() || !nextResolution->runtimeDesktopId.has_value())
                {
                    continue;
                }
                const auto token = std::find_if(plannedOrder.cbegin(), plannedOrder.cend(), [&nextId](const DesktopToken &candidate) {
                    return candidate.isProfileDesktop && candidate.logicalId == nextId;
                });
                if (token != plannedOrder.cend())
                {
                    insertionPosition = static_cast<int>(std::distance(plannedOrder.cbegin(), token));
                    break;
                }
            }
        }

        PlanAction action;
        action.type = PlanActionType::CreateDesktop;
        action.logicalDesktopId = desktop.id;
        action.desktopName = desktop.name;
        action.desktopPosition = insertionPosition;
        result.createActions.push_back(action);
        result.resolutions.insert(desktop.id, {desktop.id, std::nullopt, true, insertionPosition});
        plannedOrder.insert(insertionPosition, {desktop.id, true});
    }

    QVector<int> profilePositions;
    for (qsizetype index = 0; index < profile.virtualDesktops.size(); ++index)
    {
        const QUuid logicalId = profile.virtualDesktops.at(index).id;
        const auto token = std::find_if(plannedOrder.cbegin(), plannedOrder.cend(), [&logicalId](const DesktopToken &candidate) {
            return candidate.isProfileDesktop && candidate.logicalId == logicalId;
        });
        if (token != plannedOrder.cend())
        {
            profilePositions.push_back(static_cast<int>(std::distance(plannedOrder.cbegin(), token)));
        }
    }
    for (qsizetype index = 1; index < profilePositions.size(); ++index)
    {
        if (profilePositions.at(index) - profilePositions.at(index - 1) > 1)
        {
            const bool alreadyReported = std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
                return item.code == PlanDiagnosticCode::DesktopGroupNotContiguous;
            });
            if (!alreadyReported)
            {
                result.diagnostics.push_back(diagnostic(DiagnosticSeverity::Warning,
                                                        PlanDiagnosticCode::DesktopGroupNotContiguous,
                                                        QStringLiteral("The profile's mapped desktops cannot be made contiguous without reordering existing desktops.")));
            }
            break;
        }
    }

    return result;
}

} // namespace kwm::restoration
