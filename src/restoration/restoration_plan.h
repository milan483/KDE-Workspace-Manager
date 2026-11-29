#pragma once

#include "profiles/profile.h"
#include "restoration/window_match.h"

#include <QRect>
#include <QString>
#include <QVector>

#include <optional>

namespace kwm::restoration
{

enum class PlanActionType
{
    CreateDesktop,
    LaunchApplication,
    ReuseExistingWindow,
    AssignDesktopMembership,
    ActivateDesktop,
    SetGeometry,
    VerifyGeometry,
    SetMaximizeMode,
    SetFullscreen,
    SetMinimized,
    RestoreActiveDesktop
};

struct DesktopReference
{
    QUuid logicalDesktopId;
    std::optional<QUuid> runtimeDesktopId;

    bool operator==(const DesktopReference &) const = default;
};

struct PlanAction
{
    PlanActionType type = PlanActionType::CreateDesktop;
    QUuid applicationId;
    QUuid windowId;
    QUuid runtimeWindowId;
    QUuid logicalDesktopId;
    std::optional<QUuid> runtimeDesktopId;
    QVector<DesktopReference> desktops;
    QString desktopName;
    int desktopPosition = -1;
    bool allDesktops = false;
    QRect geometry;
    profiles::WindowMaximizeMode maximizeMode = profiles::WindowMaximizeMode::None;
    bool enabled = false;
    std::optional<profiles::LaunchSpecification> launch;

    bool operator==(const PlanAction &) const = default;
};

enum class DiagnosticSeverity
{
    Info,
    Warning,
    Blocker
};

enum class PlanDiagnosticCode
{
    InvalidProfile,
    InvalidRuntimeSnapshot,
    InvalidDesktopMapping,
    MissingDesktopMapping,
    StaleDesktopMapping,
    DuplicateDesktopMapping,
    DesktopMappingCollision,
    DesktopOrderMismatch,
    DesktopGroupNotContiguous,
    DesktopCreationUnsupported,
    DesktopMembershipUnsupported,
    DesktopActivationUnsupported,
    MissingWindow,
    UnidentifiedRuntimeWindow,
    AmbiguousWindowMatch,
    PartialApplicationMatch,
    MissingLaunchSpecification,
    GeometryUnavailable,
    GeometryUnsupported,
    WindowNotMoveable,
    WindowNotResizeable,
    MaximizeUnsupported,
    FullscreenUnsupported
};

struct PlanDiagnostic
{
    DiagnosticSeverity severity = DiagnosticSeverity::Info;
    PlanDiagnosticCode code = PlanDiagnosticCode::InvalidProfile;
    QString message;
    QString path;
    QUuid applicationId;
    QUuid windowId;
    QUuid desktopId;
    QVector<QUuid> candidateRuntimeWindowIds;

    bool operator==(const PlanDiagnostic &) const = default;
};

struct RestorationPlan
{
    QUuid profileId;
    QUuid originalActiveDesktopId;
    QUuid finalRuntimeDesktopId;
    std::optional<DesktopReference> profileActiveDesktop;
    QVector<DesktopReference> desktopMappings;
    QVector<WindowMatchDecision> windowMatches;
    QVector<PlanAction> actions;
    QVector<PlanDiagnostic> diagnostics;
    bool restoresOriginalActiveDesktop = false;

    [[nodiscard]] bool hasBlockers() const;
};

[[nodiscard]] QString planActionTypeToString(PlanActionType type);
[[nodiscard]] QString diagnosticSeverityToString(DiagnosticSeverity severity);
[[nodiscard]] QString planDiagnosticCodeToString(PlanDiagnosticCode code);

} // namespace kwm::restoration
