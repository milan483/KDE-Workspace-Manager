#include "restoration/restoration_plan.h"

namespace kwm::restoration
{

bool RestorationPlan::hasBlockers() const
{
    for (const PlanDiagnostic &diagnostic : diagnostics)
    {
        if (diagnostic.severity == DiagnosticSeverity::Blocker)
        {
            return true;
        }
    }
    return false;
}

QString planActionTypeToString(PlanActionType type)
{
    switch (type)
    {
    case PlanActionType::CreateDesktop:
        return QStringLiteral("create_desktop");
    case PlanActionType::LaunchApplication:
        return QStringLiteral("launch_application");
    case PlanActionType::ReuseExistingWindow:
        return QStringLiteral("reuse_existing_window");
    case PlanActionType::AssignDesktopMembership:
        return QStringLiteral("assign_desktop_membership");
    case PlanActionType::ActivateDesktop:
        return QStringLiteral("activate_desktop");
    case PlanActionType::SetGeometry:
        return QStringLiteral("set_geometry");
    case PlanActionType::VerifyGeometry:
        return QStringLiteral("verify_geometry");
    case PlanActionType::SetMaximizeMode:
        return QStringLiteral("set_maximize_mode");
    case PlanActionType::SetFullscreen:
        return QStringLiteral("set_fullscreen");
    case PlanActionType::SetMinimized:
        return QStringLiteral("set_minimized");
    case PlanActionType::RestoreActiveDesktop:
        return QStringLiteral("restore_active_desktop");
    }
    return {};
}

QString diagnosticSeverityToString(DiagnosticSeverity severity)
{
    switch (severity)
    {
    case DiagnosticSeverity::Info:
        return QStringLiteral("info");
    case DiagnosticSeverity::Warning:
        return QStringLiteral("warning");
    case DiagnosticSeverity::Blocker:
        return QStringLiteral("blocker");
    }
    return {};
}

QString planDiagnosticCodeToString(PlanDiagnosticCode code)
{
    switch (code)
    {
    case PlanDiagnosticCode::InvalidProfile:
        return QStringLiteral("invalid_profile");
    case PlanDiagnosticCode::InvalidRuntimeSnapshot:
        return QStringLiteral("invalid_runtime_snapshot");
    case PlanDiagnosticCode::InvalidDesktopMapping:
        return QStringLiteral("invalid_desktop_mapping");
    case PlanDiagnosticCode::MissingDesktopMapping:
        return QStringLiteral("missing_desktop_mapping");
    case PlanDiagnosticCode::StaleDesktopMapping:
        return QStringLiteral("stale_desktop_mapping");
    case PlanDiagnosticCode::DuplicateDesktopMapping:
        return QStringLiteral("duplicate_desktop_mapping");
    case PlanDiagnosticCode::DesktopMappingCollision:
        return QStringLiteral("desktop_mapping_collision");
    case PlanDiagnosticCode::DesktopOrderMismatch:
        return QStringLiteral("desktop_order_mismatch");
    case PlanDiagnosticCode::DesktopGroupNotContiguous:
        return QStringLiteral("desktop_group_not_contiguous");
    case PlanDiagnosticCode::DesktopCreationUnsupported:
        return QStringLiteral("desktop_creation_unsupported");
    case PlanDiagnosticCode::DesktopMembershipUnsupported:
        return QStringLiteral("desktop_membership_unsupported");
    case PlanDiagnosticCode::DesktopActivationUnsupported:
        return QStringLiteral("desktop_activation_unsupported");
    case PlanDiagnosticCode::MissingWindow:
        return QStringLiteral("missing_window");
    case PlanDiagnosticCode::UnidentifiedRuntimeWindow:
        return QStringLiteral("unidentified_runtime_window");
    case PlanDiagnosticCode::AmbiguousWindowMatch:
        return QStringLiteral("ambiguous_window_match");
    case PlanDiagnosticCode::PartialApplicationMatch:
        return QStringLiteral("partial_application_match");
    case PlanDiagnosticCode::MissingLaunchSpecification:
        return QStringLiteral("missing_launch_specification");
    case PlanDiagnosticCode::GeometryUnavailable:
        return QStringLiteral("geometry_unavailable");
    case PlanDiagnosticCode::GeometryUnsupported:
        return QStringLiteral("geometry_unsupported");
    case PlanDiagnosticCode::WindowNotMoveable:
        return QStringLiteral("window_not_moveable");
    case PlanDiagnosticCode::WindowNotResizeable:
        return QStringLiteral("window_not_resizeable");
    case PlanDiagnosticCode::MaximizeUnsupported:
        return QStringLiteral("maximize_unsupported");
    case PlanDiagnosticCode::FullscreenUnsupported:
        return QStringLiteral("fullscreen_unsupported");
    }
    return {};
}

} // namespace kwm::restoration
