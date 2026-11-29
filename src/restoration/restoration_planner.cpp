#include "restoration/restoration_planner.h"

#include "profiles/profile_validator.h"
#include "restoration/desktop_mapper.h"
#include "restoration/window_matcher.h"

#include <QHash>
#include <QSet>

#include <cmath>
#include <limits>
#include <optional>

namespace kwm::restoration
{
namespace
{

PlanDiagnostic makeDiagnostic(DiagnosticSeverity severity, PlanDiagnosticCode code,
                               const QString &message, const QString &path = {},
                               const QUuid &applicationId = {}, const QUuid &windowId = {},
                               const QUuid &desktopId = {}, const QVector<QUuid> &candidates = {})
{
    PlanDiagnostic result;
    result.severity = severity;
    result.code = code;
    result.message = message;
    result.path = path;
    result.applicationId = applicationId;
    result.windowId = windowId;
    result.desktopId = desktopId;
    result.candidateRuntimeWindowIds = candidates;
    return result;
}

std::optional<QRect> normalizedGeometryToRect(const profiles::Geometry &geometry, const QRect &workArea)
{
    if (workArea.width() <= 0 || workArea.height() <= 0)
    {
        return std::nullopt;
    }

    const auto rounded = [](double value) -> std::optional<qint64> {
        if (!std::isfinite(value) || value < 0.0 || value > static_cast<double>(std::numeric_limits<qint64>::max()))
        {
            return std::nullopt;
        }
        return static_cast<qint64>(std::llround(value));
    };

    const auto left = rounded(geometry.x * workArea.width());
    const auto top = rounded(geometry.y * workArea.height());
    const auto right = rounded((geometry.x + geometry.width) * workArea.width());
    const auto bottom = rounded((geometry.y + geometry.height) * workArea.height());
    if (!left || !top || !right || !bottom || *right <= *left || *bottom <= *top ||
        *right > workArea.width() || *bottom > workArea.height())
    {
        return std::nullopt;
    }

    const qint64 x = static_cast<qint64>(workArea.x()) + *left;
    const qint64 y = static_cast<qint64>(workArea.y()) + *top;
    const qint64 width = *right - *left;
    const qint64 height = *bottom - *top;
    const qint64 intMinimum = std::numeric_limits<int>::min();
    const qint64 intMaximum = std::numeric_limits<int>::max();
    if (x < intMinimum || x > intMaximum || y < intMinimum || y > intMaximum ||
        width <= 0 || width > intMaximum || height <= 0 || height > intMaximum)
    {
        return std::nullopt;
    }
    return QRect(static_cast<int>(x), static_cast<int>(y), static_cast<int>(width), static_cast<int>(height));
}

PlanAction windowAction(PlanActionType type, const QUuid &applicationId,
                        const QUuid &windowId, const QUuid &runtimeWindowId)
{
    PlanAction action;
    action.type = type;
    action.applicationId = applicationId;
    action.windowId = windowId;
    action.runtimeWindowId = runtimeWindowId;
    return action;
}

const RuntimeWindow *findRuntimeWindow(const RuntimeSnapshot &snapshot, const QUuid &id)
{
    for (const RuntimeWindow &window : snapshot.windows)
    {
        if (window.id == id)
        {
            return &window;
        }
    }
    return nullptr;
}

QVector<DesktopReference> desiredDesktopReferences(const profiles::Profile &profile,
                                                  const profiles::Window &window,
                                                  const DesktopMappingResult &desktopResult,
                                                  bool &available)
{
    QVector<DesktopReference> references;
    available = true;
    if (window.desktopMembership.mode == profiles::DesktopMembershipMode::All)
    {
        return references;
    }

    QSet<QUuid> requested(window.desktopMembership.desktopIds.cbegin(), window.desktopMembership.desktopIds.cend());
    for (const profiles::VirtualDesktop &desktop : profile.virtualDesktops)
    {
        if (!requested.contains(desktop.id))
        {
            continue;
        }
        const DesktopResolution *resolution = desktopResult.find(desktop.id);
        if (!resolution || !resolution->isAvailable())
        {
            available = false;
            continue;
        }
        references.push_back({desktop.id, resolution->runtimeDesktopId});
    }
    if (references.size() != requested.size())
    {
        available = false;
    }
    return references;
}

bool membershipMatches(const RuntimeWindow &runtimeWindow,
                       const profiles::Window &profileWindow,
                       const QVector<DesktopReference> &desiredReferences)
{
    if (profileWindow.desktopMembership.mode == profiles::DesktopMembershipMode::All)
    {
        return runtimeWindow.allDesktops;
    }
    if (runtimeWindow.allDesktops)
    {
        return false;
    }
    QSet<QUuid> desired;
    for (const DesktopReference &reference : desiredReferences)
    {
        if (!reference.runtimeDesktopId.has_value())
        {
            return false;
        }
        desired.insert(*reference.runtimeDesktopId);
    }
    const QSet<QUuid> current(runtimeWindow.desktopIds.cbegin(), runtimeWindow.desktopIds.cend());
    return current == desired;
}

struct ActivationTarget
{
    QUuid logicalDesktopId;
    std::optional<QUuid> runtimeDesktopId;
    bool valid = false;
};

ActivationTarget targetDesktopForWindow(const profiles::Window &profileWindow,
                                        const QVector<DesktopReference> &references,
                                        const QUuid &currentRuntimeActiveDesktopId)
{
    if (profileWindow.desktopMembership.mode == profiles::DesktopMembershipMode::All)
    {
        return {{}, currentRuntimeActiveDesktopId, true};
    }
    if (references.isEmpty())
    {
        return {};
    }
    return {references.first().logicalDesktopId, references.first().runtimeDesktopId, true};
}

bool needsActivation(const ActivationTarget &target, const QUuid &currentRuntimeDesktopId,
                     const std::optional<QUuid> &currentLogicalDesktopId)
{
    if (!target.valid)
    {
        return false;
    }
    if (target.runtimeDesktopId.has_value())
    {
        return *target.runtimeDesktopId != currentRuntimeDesktopId;
    }
    return !currentLogicalDesktopId.has_value() || *currentLogicalDesktopId != target.logicalDesktopId;
}

void appendStateAction(QVector<PlanAction> &actions, PlanActionType type,
                       const QUuid &applicationId, const profiles::Window &profileWindow,
                       const RuntimeWindow &runtimeWindow, profiles::WindowMaximizeMode maximizeMode = profiles::WindowMaximizeMode::None,
                       bool enabled = false)
{
    PlanAction action = windowAction(type, applicationId, profileWindow.id, runtimeWindow.id);
    action.maximizeMode = maximizeMode;
    action.enabled = enabled;
    actions.push_back(action);
}

} // namespace

RestorationPlan RestorationPlanner::createPlan(const profiles::Profile &profile,
                                               const RuntimeSnapshot &snapshot,
                                               const QVector<DesktopMapping> &desktopMappings)
{
    RestorationPlan plan;
    plan.profileId = profile.id;
    plan.originalActiveDesktopId = snapshot.activeDesktopId;
    plan.finalRuntimeDesktopId = snapshot.activeDesktopId;

    const QVector<profiles::ProfileIssue> profileIssues = profiles::ProfileValidator::validate(profile);
    if (!profileIssues.isEmpty())
    {
        for (const profiles::ProfileIssue &issue : profileIssues)
        {
            plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                      PlanDiagnosticCode::InvalidProfile,
                                                      issue.message, issue.path));
        }
        return plan;
    }

    const QVector<profiles::ProfileIssue> snapshotIssues = RuntimeSnapshotValidator::validate(snapshot);
    if (!snapshotIssues.isEmpty())
    {
        for (const profiles::ProfileIssue &issue : snapshotIssues)
        {
            plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                      PlanDiagnosticCode::InvalidRuntimeSnapshot,
                                                      issue.message, issue.path));
        }
        return plan;
    }

    DesktopMappingResult desktopResult = DesktopMapper::resolve(profile, snapshot, desktopMappings);
    plan.diagnostics += desktopResult.diagnostics;
    plan.actions += desktopResult.createActions;
    for (const profiles::VirtualDesktop &desktop : profile.virtualDesktops)
    {
        const DesktopResolution *resolution = desktopResult.find(desktop.id);
        if (resolution && resolution->isAvailable())
        {
            plan.desktopMappings.push_back({desktop.id, resolution->runtimeDesktopId});
        }
    }

    QHash<QUuid, QUuid> logicalIdByRuntimeId;
    for (auto it = desktopResult.resolutions.cbegin(); it != desktopResult.resolutions.cend(); ++it)
    {
        if (it->runtimeDesktopId.has_value())
        {
            logicalIdByRuntimeId.insert(*it->runtimeDesktopId, it.key());
        }
    }

    if (profile.activeDesktopId.has_value())
    {
        const DesktopResolution *activeResolution = desktopResult.find(*profile.activeDesktopId);
        if (activeResolution && activeResolution->isAvailable())
        {
            plan.profileActiveDesktop = DesktopReference{*profile.activeDesktopId,
                                                         activeResolution->runtimeDesktopId};
        }
        else
        {
            plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                      PlanDiagnosticCode::MissingDesktopMapping,
                                                      QStringLiteral("The profile's active desktop has no usable runtime mapping."),
                                                      QStringLiteral("active_desktop_id"), {}, {}, *profile.activeDesktopId));
        }
    }

    QVector<QUuid> unidentifiedRuntimeWindowIds;
    for (const RuntimeWindow &runtimeWindow : snapshot.windows)
    {
        if (runtimeWindow.desktopFileName.trimmed().isEmpty() && runtimeWindow.resourceClass.trimmed().isEmpty())
        {
            unidentifiedRuntimeWindowIds.push_back(runtimeWindow.id);
        }
    }
    if (!unidentifiedRuntimeWindowIds.isEmpty())
    {
        plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Warning,
                                                  PlanDiagnosticCode::UnidentifiedRuntimeWindow,
                                                  QStringLiteral("Some managed runtime windows have neither desktop-file nor resource-class identity and cannot be matched safely."),
                                                  {}, {}, {}, {}, unidentifiedRuntimeWindowIds));
    }

    QVector<ExpectedWindow> expectedWindows;
    for (const profiles::Application &application : profile.applications)
    {
        for (const profiles::Window &window : application.windows)
        {
            expectedWindows.push_back({application.id, window});
        }
    }
    const QVector<WindowMatchDecision> matchDecisions = WindowMatcher::match(expectedWindows, snapshot.windows);
    plan.windowMatches = matchDecisions;
    QHash<QUuid, WindowMatchDecision> decisionByWindowId;
    for (const WindowMatchDecision &decision : matchDecisions)
    {
        decisionByWindowId.insert(decision.expectedWindowId, decision);
    }

    struct ApplicationMatchSummary
    {
        int total = 0;
        int matched = 0;
        int missing = 0;
        int ambiguous = 0;
        bool anyCandidates = false;
    };
    QHash<QUuid, ApplicationMatchSummary> summaries;
    for (const profiles::Application &application : profile.applications)
    {
        ApplicationMatchSummary summary;
        summary.total = application.windows.size();
        for (const profiles::Window &window : application.windows)
        {
            const WindowMatchDecision decision = decisionByWindowId.value(window.id);
            switch (decision.status)
            {
            case WindowMatchStatus::Matched:
                ++summary.matched;
                break;
            case WindowMatchStatus::Missing:
                ++summary.missing;
                break;
            case WindowMatchStatus::Ambiguous:
                ++summary.ambiguous;
                break;
            }
            summary.anyCandidates = summary.anyCandidates || !decision.candidateRuntimeWindowIds.isEmpty();
        }
        summaries.insert(application.id, summary);
    }

    for (const profiles::Application &application : profile.applications)
    {
        const ApplicationMatchSummary summary = summaries.value(application.id);
        if (summary.total == 0)
        {
            continue;
        }
        if (summary.matched == 0 && summary.ambiguous == 0 && !summary.anyCandidates)
        {
            if (!unidentifiedRuntimeWindowIds.isEmpty())
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::UnidentifiedRuntimeWindow,
                                                          QStringLiteral("Unidentified runtime windows prevent the planner from proving that this application is absent; automatic launch is skipped."),
                                                          {}, application.id, {}, {}, unidentifiedRuntimeWindowIds));
            }
            else if (application.launch.has_value())
            {
                PlanAction action;
                action.type = PlanActionType::LaunchApplication;
                action.applicationId = application.id;
                action.launch = application.launch;
                plan.actions.push_back(action);
            }
            else
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::MissingLaunchSpecification,
                                                          QStringLiteral("No existing window matches this application and no launch specification is available."),
                                                          {}, application.id));
            }
            continue;
        }

        if (summary.matched > 0 && (summary.missing > 0 || summary.ambiguous > 0))
        {
            plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Warning,
                                                      PlanDiagnosticCode::PartialApplicationMatch,
                                                      QStringLiteral("Only some expected windows for this application have unique runtime matches; the application will not be relaunched."),
                                                      {}, application.id));
        }
    }

    QUuid currentRuntimeActiveDesktopId = snapshot.activeDesktopId;
    std::optional<QUuid> currentLogicalActiveDesktopId;
    if (logicalIdByRuntimeId.contains(currentRuntimeActiveDesktopId))
    {
        currentLogicalActiveDesktopId = logicalIdByRuntimeId.value(currentRuntimeActiveDesktopId);
    }

    for (const profiles::Application &application : profile.applications)
    {
        const ApplicationMatchSummary summary = summaries.value(application.id);
        if (summary.matched == 0)
        {
            for (const profiles::Window &window : application.windows)
            {
                const WindowMatchDecision decision = decisionByWindowId.value(window.id);
                if (decision.status == WindowMatchStatus::Ambiguous)
                {
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                              PlanDiagnosticCode::AmbiguousWindowMatch,
                                                              QStringLiteral("More than one one-to-one runtime assignment is possible; this window will not be moved."),
                                                              {}, application.id, window.id, {},
                                                              decision.candidateRuntimeWindowIds));
                }
            }
            continue;
        }

        for (const profiles::Window &profileWindow : application.windows)
        {
            const WindowMatchDecision decision = decisionByWindowId.value(profileWindow.id);
            if (decision.status != WindowMatchStatus::Matched || !decision.runtimeWindowId.has_value())
            {
                if (decision.status == WindowMatchStatus::Ambiguous)
                {
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                              PlanDiagnosticCode::AmbiguousWindowMatch,
                                                              QStringLiteral("More than one one-to-one runtime assignment is possible; this window will not be moved."),
                                                              {}, application.id, profileWindow.id, {},
                                                              decision.candidateRuntimeWindowIds));
                }
                else if (decision.candidateRuntimeWindowIds.isEmpty())
                {
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Warning,
                                                              PlanDiagnosticCode::MissingWindow,
                                                              QStringLiteral("No existing runtime window matches this profile window."),
                                                              {}, application.id, profileWindow.id));
                }
                else
                {
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Warning,
                                                              PlanDiagnosticCode::MissingWindow,
                                                              QStringLiteral("No unassigned runtime window remains for this profile window."),
                                                              {}, application.id, profileWindow.id, {},
                                                              decision.candidateRuntimeWindowIds));
                }
                continue;
            }

            const RuntimeWindow *runtimeWindow = findRuntimeWindow(snapshot, *decision.runtimeWindowId);
            if (!runtimeWindow)
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::InvalidRuntimeSnapshot,
                                                          QStringLiteral("A matched runtime window disappeared from the validated snapshot."),
                                                          {}, application.id, profileWindow.id));
                continue;
            }

            PlanAction reuse = windowAction(PlanActionType::ReuseExistingWindow,
                                            application.id, profileWindow.id, runtimeWindow->id);
            plan.actions.push_back(reuse);

            bool membershipAvailable = true;
            bool membershipReady = true;
            const QVector<DesktopReference> desktopReferences =
                desiredDesktopReferences(profile, profileWindow, desktopResult, membershipAvailable);
            const bool membershipNeedsChange = membershipAvailable &&
                !membershipMatches(*runtimeWindow, profileWindow, desktopReferences);
            if (!membershipAvailable)
            {
                membershipReady = false;
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::MissingDesktopMapping,
                                                          QStringLiteral("At least one target desktop for this window has no usable runtime mapping."),
                                                          {}, application.id, profileWindow.id));
            }
            else if (membershipNeedsChange)
            {
                if (!runtimeWindow->desktopMembershipChangeable || !snapshot.desktopMembershipSupported)
                {
                    membershipReady = false;
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                              PlanDiagnosticCode::DesktopMembershipUnsupported,
                                                              QStringLiteral("KWin does not report desktop membership changes as supported for this window."),
                                                              {}, application.id, profileWindow.id));
                }
                else
                {
                    PlanAction action = windowAction(PlanActionType::AssignDesktopMembership,
                                                     application.id, profileWindow.id, runtimeWindow->id);
                    action.allDesktops = profileWindow.desktopMembership.mode == profiles::DesktopMembershipMode::All;
                    action.desktops = desktopReferences;
                    plan.actions.push_back(action);
                    membershipReady = true;
                }
            }

            bool geometryActionRequired = false;
            bool geometryActionSupported = true;
            std::optional<QRect> targetGeometry;
            if (profileWindow.geometry.has_value())
            {
                if (!runtimeWindow->workArea.has_value())
                {
                    geometryActionSupported = false;
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                              PlanDiagnosticCode::GeometryUnavailable,
                                                              QStringLiteral("KWin did not provide a usable work area for this runtime window."),
                                                              {}, application.id, profileWindow.id));
                }
                else
                {
                    targetGeometry = normalizedGeometryToRect(*profileWindow.geometry, *runtimeWindow->workArea);
                    if (!targetGeometry.has_value())
                    {
                        geometryActionSupported = false;
                        plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                                  PlanDiagnosticCode::GeometryUnavailable,
                                                                  QStringLiteral("Normalized profile geometry could not be converted to a positive work-area rectangle."),
                                                                  {}, application.id, profileWindow.id));
                    }
                    else
                    {
                        const bool currentStateIsNormal =
                            runtimeWindow->state.maximizeMode == profiles::WindowMaximizeMode::None &&
                            !runtimeWindow->state.fullscreen && !runtimeWindow->state.minimized;
                        geometryActionRequired = !currentStateIsNormal || runtimeWindow->frameGeometry != QRectF(*targetGeometry);
                        if (geometryActionRequired)
                        {
                            const bool moveRequired = !currentStateIsNormal ||
                                runtimeWindow->frameGeometry.topLeft() != QPointF(targetGeometry->topLeft());
                            const bool resizeRequired = !currentStateIsNormal ||
                                runtimeWindow->frameGeometry.size() != QSizeF(targetGeometry->size());
                            if (moveRequired && !runtimeWindow->moveable)
                            {
                                geometryActionSupported = false;
                                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                                          PlanDiagnosticCode::WindowNotMoveable,
                                                                          runtimeWindow->state.fullscreen
                                                                              ? QStringLiteral("KWin reports the fullscreen window as non-moveable; geometry is blocked pending a fresh runtime inspection after fullscreen is cleared.")
                                                                              : QStringLiteral("KWin reports the window as non-movable; the planner blocks the requested geometry change conservatively."),
                                                                          {}, application.id, profileWindow.id));
                            }
                            if (resizeRequired && !runtimeWindow->resizeable)
                            {
                                geometryActionSupported = false;
                                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                                          PlanDiagnosticCode::WindowNotResizeable,
                                                                          runtimeWindow->state.fullscreen
                                                                              ? QStringLiteral("KWin reports the fullscreen window as non-resizeable; geometry is blocked pending a fresh runtime inspection after fullscreen is cleared.")
                                                                              : QStringLiteral("KWin reports the window as non-resizable; the planner blocks the requested geometry change conservatively."),
                                                                          {}, application.id, profileWindow.id));
                            }
                            if (!currentStateIsNormal && runtimeWindow->state.maximizeMode != profiles::WindowMaximizeMode::None &&
                                !runtimeWindow->maximizable)
                            {
                                geometryActionSupported = false;
                                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                                          PlanDiagnosticCode::MaximizeUnsupported,
                                                                          QStringLiteral("The current maximize state cannot safely be cleared before geometry is applied."),
                                                                          {}, application.id, profileWindow.id));
                            }
                            if (!currentStateIsNormal && runtimeWindow->state.fullscreen && !runtimeWindow->fullScreenable)
                            {
                                geometryActionSupported = false;
                                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                                          PlanDiagnosticCode::FullscreenUnsupported,
                                                                          QStringLiteral("The current fullscreen state cannot safely be cleared before geometry is applied."),
                                                                          {}, application.id, profileWindow.id));
                            }
                        }
                    }
                }
            }
            geometryActionRequired = geometryActionRequired && geometryActionSupported;

            const bool maximizeDiffers = runtimeWindow->state.maximizeMode != profileWindow.state.maximizeMode;
            const bool fullscreenDiffers = runtimeWindow->state.fullscreen != profileWindow.state.fullscreen;
            const bool minimizedDiffers = runtimeWindow->state.minimized != profileWindow.state.minimized;
            const bool needsStateOrGeometry = geometryActionRequired || maximizeDiffers || fullscreenDiffers || minimizedDiffers;
            if (!needsStateOrGeometry)
            {
                continue;
            }
            if (!membershipReady)
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::MissingDesktopMapping,
                                                          QStringLiteral("Window state and geometry operations are skipped because target desktop membership cannot be established safely."),
                                                          {}, application.id, profileWindow.id));
                continue;
            }

            ActivationTarget activationTarget = targetDesktopForWindow(profileWindow,
                                                                       desktopReferences,
                                                                       currentRuntimeActiveDesktopId);
            if (!activationTarget.valid)
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::MissingDesktopMapping,
                                                          QStringLiteral("No safe target desktop is available for window state or geometry operations."),
                                                          {}, application.id, profileWindow.id));
                continue;
            }
            if (needsActivation(activationTarget, currentRuntimeActiveDesktopId, currentLogicalActiveDesktopId))
            {
                if (!snapshot.desktopActivationSupported)
                {
                    plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                              PlanDiagnosticCode::DesktopActivationUnsupported,
                                                              QStringLiteral("KWin does not report desktop activation as supported."),
                                                              {}, application.id, profileWindow.id,
                                                              activationTarget.logicalDesktopId));
                    continue;
                }
                PlanAction activate;
                activate.type = PlanActionType::ActivateDesktop;
                activate.logicalDesktopId = activationTarget.logicalDesktopId;
                activate.runtimeDesktopId = activationTarget.runtimeDesktopId;
                plan.actions.push_back(activate);
                currentRuntimeActiveDesktopId = activationTarget.runtimeDesktopId.value_or(QUuid{});
                currentLogicalActiveDesktopId = activationTarget.logicalDesktopId.isNull()
                    ? std::nullopt : std::optional<QUuid>(activationTarget.logicalDesktopId);
            }

            const bool resetMinimized = runtimeWindow->state.minimized &&
                (geometryActionRequired || maximizeDiffers || fullscreenDiffers);
            bool resetFullscreen = runtimeWindow->state.fullscreen &&
                (geometryActionRequired || maximizeDiffers || !profileWindow.state.fullscreen);
            const bool resetMaximize = runtimeWindow->state.maximizeMode != profiles::WindowMaximizeMode::None &&
                geometryActionRequired;

            const bool maximizeNeedsApply = geometryActionRequired
                ? profileWindow.state.maximizeMode != profiles::WindowMaximizeMode::None
                : maximizeDiffers;
            const bool fullscreenNeedsEnable = profileWindow.state.fullscreen &&
                (geometryActionRequired || fullscreenDiffers || resetFullscreen);
            const bool minimizedNeedsEnable = profileWindow.state.minimized &&
                (geometryActionRequired || minimizedDiffers || resetMinimized);

            const bool fullscreenEnableAllowed = !fullscreenNeedsEnable || runtimeWindow->fullScreenable;
            const bool fullscreenResetBlocked = resetFullscreen && profileWindow.state.fullscreen &&
                !fullscreenEnableAllowed;
            if (!fullscreenEnableAllowed)
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::FullscreenUnsupported,
                                                          QStringLiteral("The target fullscreen state is unsupported by this runtime window."),
                                                          {}, application.id, profileWindow.id));
                if (fullscreenResetBlocked)
                {
                    resetFullscreen = false;
                }
            }

            bool maximizeAllowed = !maximizeNeedsApply ||
                profileWindow.state.maximizeMode == profiles::WindowMaximizeMode::None || runtimeWindow->maximizable;
            if (!maximizeAllowed)
            {
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::MaximizeUnsupported,
                                                          QStringLiteral("The target maximize mode is unsupported by this runtime window."),
                                                          {}, application.id, profileWindow.id));
            }
            if (fullscreenResetBlocked && maximizeNeedsApply)
            {
                maximizeAllowed = false;
                plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                          PlanDiagnosticCode::FullscreenUnsupported,
                                                          QStringLiteral("Maximize changes are skipped because fullscreen cannot be safely toggled and restored."),
                                                          {}, application.id, profileWindow.id));
            }

            if (resetMinimized)
            {
                appendStateAction(plan.actions, PlanActionType::SetMinimized, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None, false);
            }
            if (resetFullscreen && (!profileWindow.state.fullscreen || fullscreenEnableAllowed))
            {
                appendStateAction(plan.actions, PlanActionType::SetFullscreen, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None, false);
            }
            if (resetMaximize)
            {
                appendStateAction(plan.actions, PlanActionType::SetMaximizeMode, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None);
            }

            if (geometryActionRequired)
            {
                PlanAction geometryAction = windowAction(PlanActionType::SetGeometry,
                                                         application.id, profileWindow.id, runtimeWindow->id);
                geometryAction.geometry = *targetGeometry;
                plan.actions.push_back(geometryAction);
                PlanAction verifyGeometry = windowAction(PlanActionType::VerifyGeometry,
                                                         application.id, profileWindow.id, runtimeWindow->id);
                verifyGeometry.geometry = *targetGeometry;
                plan.actions.push_back(verifyGeometry);
            }

            if (maximizeNeedsApply && maximizeAllowed)
            {
                appendStateAction(plan.actions, PlanActionType::SetMaximizeMode, application.id,
                                  profileWindow, *runtimeWindow, profileWindow.state.maximizeMode);
            }

            if (fullscreenNeedsEnable && fullscreenEnableAllowed)
            {
                appendStateAction(plan.actions, PlanActionType::SetFullscreen, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None, true);
            }
            else if (!profileWindow.state.fullscreen && fullscreenDiffers && !resetFullscreen)
            {
                appendStateAction(plan.actions, PlanActionType::SetFullscreen, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None, false);
            }

            if (minimizedNeedsEnable)
            {
                appendStateAction(plan.actions, PlanActionType::SetMinimized, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None, true);
            }
            else if (!profileWindow.state.minimized && minimizedDiffers && !resetMinimized)
            {
                appendStateAction(plan.actions, PlanActionType::SetMinimized, application.id,
                                  profileWindow, *runtimeWindow, profiles::WindowMaximizeMode::None, false);
            }
        }
    }

    const bool originalAlreadyActive = currentRuntimeActiveDesktopId == snapshot.activeDesktopId;
    if (!originalAlreadyActive && snapshot.desktopActivationSupported)
    {
        PlanAction restoreOriginal;
        restoreOriginal.type = PlanActionType::RestoreActiveDesktop;
        restoreOriginal.runtimeDesktopId = snapshot.activeDesktopId;
        plan.actions.push_back(restoreOriginal);
        plan.restoresOriginalActiveDesktop = true;
    }
    else if (!originalAlreadyActive)
    {
        plan.diagnostics.push_back(makeDiagnostic(DiagnosticSeverity::Blocker,
                                                  PlanDiagnosticCode::DesktopActivationUnsupported,
                                                  QStringLiteral("KWin cannot restore the originally active runtime desktop after temporary window operations.")));
        plan.restoresOriginalActiveDesktop = false;
    }
    else
    {
        plan.restoresOriginalActiveDesktop = true;
    }

    return plan;
}

} // namespace kwm::restoration
