#include "profile_test_utils.h"

#include "profiles/profile_validator.h"
#include "restoration/desktop_mapper.h"
#include "restoration/restoration_planner.h"
#include "restoration/window_matcher.h"

#include <QSet>
#include <QtTest/QtTest>

#include <algorithm>
#include <limits>

using namespace kwm::profiles;
using namespace kwm::restoration;

class RestorationPlannerTest final : public QObject
{
    Q_OBJECT

    private Q_SLOTS:
    void rejectsInvalidProfiles();
    void rejectsInvalidRuntimeSnapshots();
    void rejectsNonFiniteRuntimeFrame();
    void matchesExactDesktopFileAndResourceClassIdentities();
    void usesOnlyTheIdentityKindDeclaredByTheProfile();
    void recordsExistingWindowReuseInThePlan();
    void recordsAmbiguousWindowMatchesWithoutReusingOrLaunchingCandidates();
    void usesRoleAsAnExactDiscriminator();
    void resolvesAUniqueMatchingWhenOneExpectedWindowIsMoreSpecific();
    void rejectsAmbiguousOneToOneWindowAssignments();
    void reportsMissingWindowsWithoutCandidates();
    void plansLaunchOnlyWhenNoExpectedWindowsMatch();
    void blocksAutomaticLaunchWhenUnidentifiedRuntimeWindowsExist();
    void blocksMissingLaunchSpecifications();
    void doesNotRelaunchPartiallyMatchedApplications();
    void plansMissingDesktopsInProfileOrderWithoutDeletingUnrelatedDesktops();
    void insertsMissingDesktopsRelativeToMappedProfileDesktops();
    void blocksDesktopCreationWhenUnsupported();
    void rejectsStaleDesktopMappings();
    void rejectsNullRuntimeMappingsWithoutCreatingReplacementDesktops();
    void rejectsNullProfileMappingsWithoutCreatingReplacementDesktops();
    void rejectsDuplicateDesktopMappings();
    void rejectsDesktopMappingCollisions();
    void rejectsAllMappingsInAThreeWayDesktopCollision();
    void rejectsMappedDesktopOrderMismatch();
    void warnsWhenMappedProfileDesktopsAreSeparatedByUnrelatedDesktops();
    void plansSpecificMultiDesktopMembership();
    void plansAllDesktopMembership();
    void activatesTargetDesktopBeforeGeometryAndRestoresOriginalActiveDesktop();
    void retainsProfileActiveDesktopAsMetadataWithoutSwitchingToIt();
    void skipsWindowOperationsWhenMembershipOrActivationCannotBeApplied();
    void convertsNormalizedGeometryUsingBoundaryRounding();
    void plansCorrectionOfFractionalFramePosition();
    void rejectsGeometryWithoutWorkArea();
    void respectsMoveAndResizeCapabilities();
    void blocksGeometryWhenFullscreenCapabilitiesAreUnavailable();
    void plansAllFourMaximizeModes();
    void appliesFullscreenAndMinimizedAfterMaximization();
    void clearsFullscreenAndMinimizedWhenTheTargetIsNormal();
    void blocksUnsupportedTargetFullscreenAndMaximizeModes();
    void normalizesWindowStateBeforeGeometryAndRestoresTargetState();
    void producesDeterministicPlansWithoutMutatingInputs();
};

namespace
{

const QUuid firstRuntimeDesktopId(QStringLiteral("10000000-0000-4000-8000-000000000001"));
const QUuid secondRuntimeDesktopId(QStringLiteral("10000000-0000-4000-8000-000000000002"));
const QUuid firstRuntimeWindowId(QStringLiteral("20000000-0000-4000-8000-000000000001"));
const QUuid secondRuntimeWindowId(QStringLiteral("20000000-0000-4000-8000-000000000002"));

Profile makeProfile()
{
    return kwm::profiles::test::makeValidProfile();
}

QVector<DesktopMapping> makeMappings(const Profile &profile)
{
    return {{profile.id, profile.virtualDesktops.at(0).id, firstRuntimeDesktopId},
            {profile.id, profile.virtualDesktops.at(1).id, secondRuntimeDesktopId}};
}

QRect expectedGeometry(const Geometry &geometry, const QRect &area)
{
    const int left = qRound(geometry.x * area.width());
    const int top = qRound(geometry.y * area.height());
    const int right = qRound((geometry.x + geometry.width) * area.width());
    const int bottom = qRound((geometry.y + geometry.height) * area.height());
    return {area.x() + left, area.y() + top, right - left, bottom - top};
}

RuntimeWindow makeRuntimeWindow(const QUuid &id, const Window &profileWindow,
                                const QVector<QUuid> &desktopIds, bool allDesktops,
                                const QRect &workArea)
{
    RuntimeWindow window;
    window.id = id;
    if (profileWindow.match.applicationIdentity.kind == ApplicationIdentityKind::DesktopFileName)
    {
        window.desktopFileName = profileWindow.match.applicationIdentity.value;
    }
    else
    {
        window.resourceClass = profileWindow.match.applicationIdentity.value;
    }
    window.role = profileWindow.match.role;
    window.allDesktops = allDesktops;
    window.desktopIds = desktopIds;
    window.workArea = workArea;
    window.frameGeometry = profileWindow.geometry.has_value()
        ? expectedGeometry(*profileWindow.geometry, workArea)
        : QRect(workArea.x(), workArea.y(), workArea.width(), workArea.height());
    window.state = profileWindow.state;
    window.managed = true;
    window.normalWindow = true;
    window.dialog = false;
    window.moveable = true;
    window.resizeable = true;
    window.maximizable = true;
    window.fullScreenable = true;
    window.desktopMembershipChangeable = true;
    return window;
}

RuntimeSnapshot makeSnapshot(const Profile &profile)
{
    RuntimeSnapshot snapshot;
    snapshot.protocolVersion = 1;
    snapshot.screenCount = 1;
    snapshot.activeDesktopId = firstRuntimeDesktopId;
    snapshot.desktops = {{firstRuntimeDesktopId, profile.virtualDesktops.at(0).name},
                         {secondRuntimeDesktopId, profile.virtualDesktops.at(1).name}};
    snapshot.desktopCreationSupported = true;
    snapshot.desktopActivationSupported = true;
    snapshot.desktopMembershipSupported = true;
    const QRect workArea(0, 0, 1000, 800);
    snapshot.windows.push_back(makeRuntimeWindow(firstRuntimeWindowId,
                                                  profile.applications.at(0).windows.at(0),
                                                  {firstRuntimeDesktopId, secondRuntimeDesktopId}, false,
                                                  workArea));
    snapshot.windows.push_back(makeRuntimeWindow(secondRuntimeWindowId,
                                                  profile.applications.at(0).windows.at(1),
                                                  {}, true, workArea));
    return snapshot;
}

bool hasDiagnostic(const RestorationPlan &plan, PlanDiagnosticCode code)
{
    return std::any_of(plan.diagnostics.cbegin(), plan.diagnostics.cend(), [code](const PlanDiagnostic &diagnostic) {
        return diagnostic.code == code;
    });
}

int actionIndex(const RestorationPlan &plan, PlanActionType type, const QUuid &windowId = {})
{
    for (qsizetype index = 0; index < plan.actions.size(); ++index)
    {
        const PlanAction &action = plan.actions.at(index);
        if (action.type == type && (windowId.isNull() || action.windowId == windowId))
        {
            return static_cast<int>(index);
        }
    }
    return -1;
}

const PlanAction *findAction(const RestorationPlan &plan, PlanActionType type, const QUuid &windowId = {})
{
    for (const PlanAction &action : plan.actions)
    {
        if (action.type == type && (windowId.isNull() || action.windowId == windowId))
        {
            return &action;
        }
    }
    return nullptr;
}

QVector<ExpectedWindow> expectedWindows(const Profile &profile)
{
    QVector<ExpectedWindow> result;
    for (const Application &application : profile.applications)
    {
        for (const Window &window : application.windows)
        {
            result.push_back({application.id, window});
        }
    }
    return result;
}

} // namespace

void RestorationPlannerTest::rejectsInvalidProfiles()
{
    Profile profile = makeProfile();
    profile.name.clear();
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, makeSnapshot(makeProfile()), {});
    QVERIFY(plan.hasBlockers());
    QVERIFY(plan.actions.isEmpty());
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::InvalidProfile));
}

void RestorationPlannerTest::rejectsInvalidRuntimeSnapshots()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.activeDesktopId = QUuid::createUuid();
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(plan.hasBlockers());
    QVERIFY(plan.actions.isEmpty());
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::InvalidRuntimeSnapshot));
}

void RestorationPlannerTest::rejectsNonFiniteRuntimeFrame()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].frameGeometry = QRectF(std::numeric_limits<double>::quiet_NaN(), 0, 100, 100);
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(plan.hasBlockers());
    QVERIFY(plan.actions.isEmpty());
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::InvalidRuntimeSnapshot));
}

void RestorationPlannerTest::matchesExactDesktopFileAndResourceClassIdentities()
{
    const Profile profile = makeProfile();
    const QVector<WindowMatchDecision> decisions = WindowMatcher::match(expectedWindows(profile), makeSnapshot(profile).windows);
    QCOMPARE(decisions.size(), 2);
    QCOMPARE(decisions[0].status, WindowMatchStatus::Matched);
    QVERIFY(decisions[0].runtimeWindowId == std::optional<QUuid>(firstRuntimeWindowId));
    QCOMPARE(decisions[1].status, WindowMatchStatus::Matched);
    QVERIFY(decisions[1].runtimeWindowId == std::optional<QUuid>(secondRuntimeWindowId));
}

void RestorationPlannerTest::usesOnlyTheIdentityKindDeclaredByTheProfile()
{
    const Profile profile = makeProfile();
    const Window desktopFileWindow = profile.applications[0].windows[0];
    const Window resourceClassWindow = profile.applications[0].windows[1];
    RuntimeWindow wrongDesktopFile = makeRuntimeWindow(firstRuntimeWindowId, desktopFileWindow,
                                                       {firstRuntimeDesktopId}, false, QRect(0, 0, 1000, 800));
    wrongDesktopFile.desktopFileName = QStringLiteral("org.example.Other");
    wrongDesktopFile.resourceClass = desktopFileWindow.match.applicationIdentity.value;
    RuntimeWindow wrongResourceClass = makeRuntimeWindow(secondRuntimeWindowId, resourceClassWindow,
                                                          {}, true, QRect(0, 0, 1000, 800));
    wrongResourceClass.desktopFileName = resourceClassWindow.match.applicationIdentity.value;
    wrongResourceClass.resourceClass = QStringLiteral("org.example.Other");

    const QVector<WindowMatchDecision> desktopFileDecision = WindowMatcher::match(
        {{profile.applications[0].id, desktopFileWindow}}, {wrongDesktopFile});
    QCOMPARE(desktopFileDecision.size(), 1);
    QCOMPARE(desktopFileDecision.first().status, WindowMatchStatus::Missing);

    const QVector<WindowMatchDecision> resourceClassDecision = WindowMatcher::match(
        {{profile.applications[0].id, resourceClassWindow}}, {wrongResourceClass});
    QCOMPARE(resourceClassDecision.size(), 1);
    QCOMPARE(resourceClassDecision.first().status, WindowMatchStatus::Missing);
}

void RestorationPlannerTest::recordsExistingWindowReuseInThePlan()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QCOMPARE(plan.windowMatches.size(), 2);
    QCOMPARE(plan.windowMatches[0].status, WindowMatchStatus::Matched);
    QCOMPARE(plan.windowMatches[1].status, WindowMatchStatus::Matched);
    QVERIFY(findAction(plan, PlanActionType::ReuseExistingWindow, profile.applications[0].windows[0].id));
    QVERIFY(findAction(plan, PlanActionType::ReuseExistingWindow, profile.applications[0].windows[1].id));
    QVERIFY(!findAction(plan, PlanActionType::LaunchApplication));
}

void RestorationPlannerTest::recordsAmbiguousWindowMatchesWithoutReusingOrLaunchingCandidates()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[1].match = profile.applications[0].windows[0].match;
    profile.applications[0].windows[0].match.role.reset();
    profile.applications[0].windows[1].match.role.reset();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[1].desktopFileName = profile.applications[0].windows[0].match.applicationIdentity.value;
    snapshot.windows[1].resourceClass.clear();
    snapshot.windows[0].role.reset();
    snapshot.windows[1].role.reset();

    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QCOMPARE(plan.windowMatches.size(), 2);
    QCOMPARE(plan.windowMatches[0].status, WindowMatchStatus::Ambiguous);
    QCOMPARE(plan.windowMatches[1].status, WindowMatchStatus::Ambiguous);
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::AmbiguousWindowMatch));
    QVERIFY(!findAction(plan, PlanActionType::ReuseExistingWindow));
    QVERIFY(!findAction(plan, PlanActionType::LaunchApplication));
}

void RestorationPlannerTest::usesRoleAsAnExactDiscriminator()
{
    Profile profile = makeProfile();
    Window expected = profile.applications[0].windows[0];
    expected.id = QUuid::createUuid();
    expected.match.role = QStringLiteral("main");
    RuntimeWindow mainWindow = makeRuntimeWindow(firstRuntimeWindowId, expected,
                                                 {firstRuntimeDesktopId}, false, QRect(0, 0, 1000, 800));
    RuntimeWindow dialogWindow = mainWindow;
    dialogWindow.id = secondRuntimeWindowId;
    dialogWindow.role = QStringLiteral("dialog");

    const QVector<WindowMatchDecision> decisions = WindowMatcher::match({{profile.applications[0].id, expected}},
                                                                         {dialogWindow, mainWindow});
    QCOMPARE(decisions.size(), 1);
    QCOMPARE(decisions.first().status, WindowMatchStatus::Matched);
    QVERIFY(decisions.first().runtimeWindowId == std::optional<QUuid>(firstRuntimeWindowId));
}

void RestorationPlannerTest::resolvesAUniqueMatchingWhenOneExpectedWindowIsMoreSpecific()
{
    Profile profile = makeProfile();
    Window specific = profile.applications[0].windows[0];
    Window general = specific;
    general.id = QUuid::createUuid();
    general.match.role.reset();
    RuntimeWindow mainWindow = makeRuntimeWindow(firstRuntimeWindowId, specific,
                                                 {firstRuntimeDesktopId}, false, QRect(0, 0, 1000, 800));
    RuntimeWindow dialogWindow = mainWindow;
    dialogWindow.id = secondRuntimeWindowId;
    dialogWindow.role = QStringLiteral("dialog");

    const QVector<WindowMatchDecision> decisions = WindowMatcher::match(
        {{profile.applications[0].id, specific}, {profile.applications[0].id, general}},
        {mainWindow, dialogWindow});
    QCOMPARE(decisions.size(), 2);
    QCOMPARE(decisions[0].status, WindowMatchStatus::Matched);
    QVERIFY(decisions[0].runtimeWindowId == std::optional<QUuid>(firstRuntimeWindowId));
    QCOMPARE(decisions[1].status, WindowMatchStatus::Matched);
    QVERIFY(decisions[1].runtimeWindowId == std::optional<QUuid>(secondRuntimeWindowId));
}

void RestorationPlannerTest::rejectsAmbiguousOneToOneWindowAssignments()
{
    Profile profile = makeProfile();
    Window first = profile.applications[0].windows[0];
    Window second = first;
    second.id = QUuid::createUuid();
    first.match.role.reset();
    second.match.role.reset();

    RuntimeWindow runtimeFirst = makeRuntimeWindow(firstRuntimeWindowId, first,
                                                   {firstRuntimeDesktopId}, false, QRect(0, 0, 1000, 800));
    RuntimeWindow runtimeSecond = runtimeFirst;
    runtimeSecond.id = secondRuntimeWindowId;

    const QVector<WindowMatchDecision> decisions = WindowMatcher::match(
        {{profile.applications[0].id, first}, {profile.applications[0].id, second}},
        {runtimeFirst, runtimeSecond});
    QCOMPARE(decisions.size(), 2);
    QCOMPARE(decisions[0].status, WindowMatchStatus::Ambiguous);
    QCOMPARE(decisions[1].status, WindowMatchStatus::Ambiguous);
    QVERIFY(!decisions[0].runtimeWindowId.has_value());
    QVERIFY(!decisions[1].runtimeWindowId.has_value());
}

void RestorationPlannerTest::reportsMissingWindowsWithoutCandidates()
{
    const Profile profile = makeProfile();
    const QVector<WindowMatchDecision> decisions = WindowMatcher::match(expectedWindows(profile), {});
    QCOMPARE(decisions.size(), 2);
    for (const WindowMatchDecision &decision : decisions)
    {
        QCOMPARE(decision.status, WindowMatchStatus::Missing);
        QVERIFY(decision.candidateRuntimeWindowIds.isEmpty());
    }
}

void RestorationPlannerTest::plansLaunchOnlyWhenNoExpectedWindowsMatch()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows.clear();
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QCOMPARE(plan.windowMatches.size(), 2);
    QCOMPARE(plan.windowMatches[0].status, WindowMatchStatus::Missing);
    QCOMPARE(plan.windowMatches[1].status, WindowMatchStatus::Missing);
    const PlanAction *launch = findAction(plan, PlanActionType::LaunchApplication);
    QVERIFY(launch);
    QCOMPARE(launch->applicationId, profile.applications.first().id);
    QVERIFY(launch->launch == profile.applications.first().launch);
    QCOMPARE(static_cast<int>(std::count_if(plan.actions.cbegin(), plan.actions.cend(), [](const PlanAction &action) {
        return action.type == PlanActionType::LaunchApplication;
    })), 1);
}

void RestorationPlannerTest::blocksAutomaticLaunchWhenUnidentifiedRuntimeWindowsExist()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows.clear();
    RuntimeWindow unidentified;
    unidentified.id = QUuid::createUuid();
    unidentified.managed = true;
    unidentified.normalWindow = true;
    unidentified.allDesktops = false;
    unidentified.desktopIds = {firstRuntimeDesktopId};
    unidentified.frameGeometry = QRect(0, 0, 300, 200);
    unidentified.workArea = QRect(0, 0, 1000, 800);
    snapshot.windows.push_back(unidentified);

    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::UnidentifiedRuntimeWindow));
    QVERIFY(plan.hasBlockers());
    QVERIFY(!findAction(plan, PlanActionType::LaunchApplication));
    QCOMPARE(plan.windowMatches.size(), 2);
    QCOMPARE(plan.windowMatches[0].status, WindowMatchStatus::Missing);
    QCOMPARE(plan.windowMatches[1].status, WindowMatchStatus::Missing);
}

void RestorationPlannerTest::blocksMissingLaunchSpecifications()
{
    Profile profile = makeProfile();
    profile.applications[0].launch.reset();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows.clear();
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(plan.hasBlockers());
    QVERIFY(!findAction(plan, PlanActionType::LaunchApplication));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::MissingLaunchSpecification));
}

void RestorationPlannerTest::doesNotRelaunchPartiallyMatchedApplications()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows.removeLast();
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(!findAction(plan, PlanActionType::LaunchApplication));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::PartialApplicationMatch));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::MissingWindow));
}

void RestorationPlannerTest::plansMissingDesktopsInProfileOrderWithoutDeletingUnrelatedDesktops()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, {});
    QCOMPARE(result.createActions.size(), 2);
    QCOMPARE(result.createActions[0].logicalDesktopId, profile.virtualDesktops[0].id);
    QCOMPARE(result.createActions[0].desktopName, profile.virtualDesktops[0].name);
    QCOMPARE(result.createActions[0].desktopPosition, 2);
    QCOMPARE(result.createActions[1].logicalDesktopId, profile.virtualDesktops[1].id);
    QCOMPARE(result.createActions[1].desktopPosition, 3);
    for (const PlanAction &action : result.createActions)
    {
        QCOMPARE(action.type, PlanActionType::CreateDesktop);
    }
    QCOMPARE(snapshot.desktops.size(), 2);
    QCOMPARE(snapshot.desktops[0].id, firstRuntimeDesktopId);
    QCOMPARE(snapshot.desktops[1].id, secondRuntimeDesktopId);
}

void RestorationPlannerTest::insertsMissingDesktopsRelativeToMappedProfileDesktops()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    const QUuid unrelatedBefore(QStringLiteral("30000000-0000-4000-8000-000000000001"));
    const QUuid unrelatedAfter(QStringLiteral("30000000-0000-4000-8000-000000000002"));
    snapshot.desktops = {{unrelatedBefore, QStringLiteral("Personal")},
                         {secondRuntimeDesktopId, QStringLiteral("Profile Desktop 2")},
                         {unrelatedAfter, QStringLiteral("Scratch")}};
    const QVector<DesktopMapping> mappings{{profile.id, profile.virtualDesktops[1].id, secondRuntimeDesktopId}};
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QCOMPARE(result.createActions.size(), 1);
    QCOMPARE(result.createActions.first().logicalDesktopId, profile.virtualDesktops[0].id);
    QCOMPARE(result.createActions.first().desktopPosition, 1);
    QCOMPARE(snapshot.desktops[0].id, unrelatedBefore);
    QCOMPARE(snapshot.desktops[1].id, secondRuntimeDesktopId);
    QCOMPARE(snapshot.desktops[2].id, unrelatedAfter);
}

void RestorationPlannerTest::blocksDesktopCreationWhenUnsupported()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.desktopCreationSupported = false;
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, {});
    QVERIFY(result.createActions.isEmpty());
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::DesktopCreationUnsupported &&
            item.severity == DiagnosticSeverity::Blocker;
    }));
}

void RestorationPlannerTest::rejectsStaleDesktopMappings()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    QVector<DesktopMapping> mappings = makeMappings(profile);
    mappings[0].runtimeDesktopId = QUuid::createUuid();
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::StaleDesktopMapping;
    }));
    QVERIFY(!result.find(profile.virtualDesktops[0].id));
    QVERIFY(result.createActions.size() <= 1);
}

void RestorationPlannerTest::rejectsNullRuntimeMappingsWithoutCreatingReplacementDesktops()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    QVector<DesktopMapping> mappings = makeMappings(profile);
    mappings[0].runtimeDesktopId = {};
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::InvalidDesktopMapping;
    }));
    QVERIFY(!result.find(profile.virtualDesktops[0].id));
    QCOMPARE(result.createActions.size(), 0);
}

void RestorationPlannerTest::rejectsNullProfileMappingsWithoutCreatingReplacementDesktops()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    QVector<DesktopMapping> mappings = makeMappings(profile);
    mappings[0].profileId = {};
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::InvalidDesktopMapping;
    }));
    QVERIFY(!result.find(profile.virtualDesktops[0].id));
    QCOMPARE(result.createActions.size(), 0);
}

void RestorationPlannerTest::rejectsDuplicateDesktopMappings()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    QVector<DesktopMapping> mappings = makeMappings(profile);
    mappings.push_back(mappings.first());
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::DuplicateDesktopMapping;
    }));
    QVERIFY(!result.find(profile.virtualDesktops[0].id));
}

void RestorationPlannerTest::rejectsDesktopMappingCollisions()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    QVector<DesktopMapping> mappings = makeMappings(profile);
    mappings[1].runtimeDesktopId = mappings[0].runtimeDesktopId;
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::DesktopMappingCollision;
    }));
    QVERIFY(!result.find(profile.virtualDesktops[0].id));
    QVERIFY(!result.find(profile.virtualDesktops[1].id));
}

void RestorationPlannerTest::rejectsAllMappingsInAThreeWayDesktopCollision()
{
    Profile profile = makeProfile();
    profile.virtualDesktops.push_back({QUuid::createUuid(), QStringLiteral("Review")});
    RuntimeSnapshot snapshot = makeSnapshot(makeProfile());
    const QVector<DesktopMapping> mappings{
        {profile.id, profile.virtualDesktops[0].id, firstRuntimeDesktopId},
        {profile.id, profile.virtualDesktops[1].id, firstRuntimeDesktopId},
        {profile.id, profile.virtualDesktops[2].id, firstRuntimeDesktopId}};
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    for (const VirtualDesktop &desktop : profile.virtualDesktops)
    {
        QVERIFY(!result.find(desktop.id));
    }
    QVERIFY(std::count_if(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::DesktopMappingCollision;
    }) >= 2);
}

void RestorationPlannerTest::rejectsMappedDesktopOrderMismatch()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    QVector<DesktopMapping> mappings = makeMappings(profile);
    std::swap(mappings[0].runtimeDesktopId, mappings[1].runtimeDesktopId);
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, mappings);
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::DesktopOrderMismatch;
    }));
}

void RestorationPlannerTest::warnsWhenMappedProfileDesktopsAreSeparatedByUnrelatedDesktops()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    const QUuid unrelated(QStringLiteral("30000000-0000-4000-8000-000000000003"));
    snapshot.desktops = {{firstRuntimeDesktopId, QStringLiteral("Profile Desktop 1")},
                         {unrelated, QStringLiteral("Personal")},
                         {secondRuntimeDesktopId, QStringLiteral("Profile Desktop 2")}};
    const DesktopMappingResult result = DesktopMapper::resolve(profile, snapshot, makeMappings(profile));
    QVERIFY(std::any_of(result.diagnostics.cbegin(), result.diagnostics.cend(), [](const PlanDiagnostic &item) {
        return item.code == PlanDiagnosticCode::DesktopGroupNotContiguous &&
            item.severity == DiagnosticSeverity::Warning;
    }));
    QVERIFY(result.createActions.isEmpty());
    QCOMPARE(snapshot.desktops[0].id, firstRuntimeDesktopId);
    QCOMPARE(snapshot.desktops[1].id, unrelated);
    QCOMPARE(snapshot.desktops[2].id, secondRuntimeDesktopId);
}

void RestorationPlannerTest::plansSpecificMultiDesktopMembership()
{
    Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].desktopIds = {firstRuntimeDesktopId};
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const PlanAction *assignment = findAction(plan, PlanActionType::AssignDesktopMembership,
                                              profile.applications[0].windows[0].id);
    QVERIFY(assignment);
    QVERIFY(!assignment->allDesktops);
    QCOMPARE(assignment->desktops.size(), 2);
    QVERIFY(assignment->desktops[0].runtimeDesktopId == std::optional<QUuid>(firstRuntimeDesktopId));
    QVERIFY(assignment->desktops[1].runtimeDesktopId == std::optional<QUuid>(secondRuntimeDesktopId));
}

void RestorationPlannerTest::plansAllDesktopMembership()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[1].allDesktops = false;
    snapshot.windows[1].desktopIds = {firstRuntimeDesktopId};
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const PlanAction *assignment = findAction(plan, PlanActionType::AssignDesktopMembership,
                                              profile.applications[0].windows[1].id);
    QVERIFY(assignment);
    QVERIFY(assignment->allDesktops);
    QVERIFY(assignment->desktops.isEmpty());
}

void RestorationPlannerTest::activatesTargetDesktopBeforeGeometryAndRestoresOriginalActiveDesktop()
{
    Profile profile = makeProfile();
    profile.activeDesktopId = profile.virtualDesktops[1].id;
    profile.applications[0].windows[0].desktopMembership.desktopIds = {profile.virtualDesktops[1].id};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].desktopIds = {firstRuntimeDesktopId};
    snapshot.windows[0].frameGeometry = QRect(100, 100, 300, 200);

    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const int activateIndex = actionIndex(plan, PlanActionType::ActivateDesktop);
    const int geometryIndex = actionIndex(plan, PlanActionType::SetGeometry,
                                          profile.applications[0].windows[0].id);
    const int verifyIndex = actionIndex(plan, PlanActionType::VerifyGeometry,
                                        profile.applications[0].windows[0].id);
    const int restoreIndex = actionIndex(plan, PlanActionType::RestoreActiveDesktop);
    QVERIFY(activateIndex >= 0);
    QVERIFY(geometryIndex > activateIndex);
    QVERIFY(verifyIndex > geometryIndex);
    QVERIFY(restoreIndex > verifyIndex);
    QVERIFY(plan.actions.at(activateIndex).runtimeDesktopId ==
            std::optional<QUuid>(secondRuntimeDesktopId));
    QVERIFY(plan.actions.at(restoreIndex).runtimeDesktopId ==
            std::optional<QUuid>(firstRuntimeDesktopId));
    QVERIFY(plan.restoresOriginalActiveDesktop);
    QCOMPARE(plan.finalRuntimeDesktopId, snapshot.activeDesktopId);
    QVERIFY(plan.profileActiveDesktop.has_value());
    QCOMPARE(plan.profileActiveDesktop->logicalDesktopId, profile.virtualDesktops[1].id);
    QVERIFY(plan.profileActiveDesktop->runtimeDesktopId == std::optional<QUuid>(secondRuntimeDesktopId));
}

void RestorationPlannerTest::retainsProfileActiveDesktopAsMetadataWithoutSwitchingToIt()
{
    Profile profile = makeProfile();
    profile.activeDesktopId = profile.virtualDesktops[1].id;
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(!findAction(plan, PlanActionType::RestoreActiveDesktop));
    QVERIFY(plan.profileActiveDesktop.has_value());
    QCOMPARE(plan.profileActiveDesktop->logicalDesktopId, profile.virtualDesktops[1].id);
    QVERIFY(plan.profileActiveDesktop->runtimeDesktopId == std::optional<QUuid>(secondRuntimeDesktopId));
    QCOMPARE(plan.finalRuntimeDesktopId, snapshot.activeDesktopId);
    QVERIFY(plan.restoresOriginalActiveDesktop);
}

void RestorationPlannerTest::skipsWindowOperationsWhenMembershipOrActivationCannotBeApplied()
{
    Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].desktopIds = {firstRuntimeDesktopId};
    snapshot.desktopMembershipSupported = false;
    snapshot.windows[0].frameGeometry = QRect(100, 100, 300, 200);
    RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::DesktopMembershipUnsupported));
    QVERIFY(!findAction(plan, PlanActionType::SetGeometry, profile.applications[0].windows[0].id));

    profile.applications[0].windows[0].desktopMembership.desktopIds = {profile.virtualDesktops[1].id};
    snapshot = makeSnapshot(profile);
    snapshot.windows[0].desktopIds = {firstRuntimeDesktopId};
    snapshot.windows[0].frameGeometry = QRect(100, 100, 300, 200);
    snapshot.desktopActivationSupported = false;
    plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::DesktopActivationUnsupported));
    QVERIFY(!findAction(plan, PlanActionType::SetGeometry, profile.applications[0].windows[0].id));
}

void RestorationPlannerTest::convertsNormalizedGeometryUsingBoundaryRounding()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].geometry = Geometry{0.1, 0.2, 0.3, 0.4};
    profile.applications[0].windows[0].state = {false, WindowMaximizeMode::None, false};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {false, WindowMaximizeMode::None, false};
    snapshot.windows[0].workArea = QRect(10, 20, 101, 51);
    snapshot.windows[0].frameGeometry = QRect(10, 20, 10, 10);

    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const PlanAction *geometry = findAction(plan, PlanActionType::SetGeometry,
                                            profile.applications[0].windows[0].id);
    QVERIFY(geometry);
    QCOMPARE(geometry->geometry, QRect(20, 30, 30, 21));
    const PlanAction *verify = findAction(plan, PlanActionType::VerifyGeometry,
                                          profile.applications[0].windows[0].id);
    QVERIFY(verify);
    QCOMPARE(verify->geometry, geometry->geometry);
}

void RestorationPlannerTest::plansCorrectionOfFractionalFramePosition()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {false, WindowMaximizeMode::None, false};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    const QRect target = expectedGeometry(*profile.applications[0].windows[0].geometry,
                                          *snapshot.windows[0].workArea);
    snapshot.windows[0].frameGeometry = QRectF(target).translated(0.25, 0.0);
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const PlanAction *geometry = findAction(plan, PlanActionType::SetGeometry,
                                            profile.applications[0].windows[0].id);
    QVERIFY(geometry);
    QCOMPARE(geometry->geometry, target);
}

void RestorationPlannerTest::rejectsGeometryWithoutWorkArea()
{
    const Profile profile = makeProfile();
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].workArea.reset();
    snapshot.windows[0].frameGeometry = QRect(100, 100, 300, 200);
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::GeometryUnavailable));
    QVERIFY(!findAction(plan, PlanActionType::SetGeometry,
                        profile.applications[0].windows[0].id));
}

void RestorationPlannerTest::respectsMoveAndResizeCapabilities()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {false, WindowMaximizeMode::None, false};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {false, WindowMaximizeMode::None, false};
    snapshot.windows[0].frameGeometry = QRect(100, 100, 300, 200);
    snapshot.windows[0].moveable = false;
    RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::WindowNotMoveable));
    const auto moveDiagnostic = std::find_if(
        plan.diagnostics.cbegin(), plan.diagnostics.cend(), [](const PlanDiagnostic &diagnostic) {
            return diagnostic.code == PlanDiagnosticCode::WindowNotMoveable;
        });
    QVERIFY(moveDiagnostic != plan.diagnostics.cend());
    QCOMPARE(moveDiagnostic->message,
             QStringLiteral("KWin reports the window as non-movable; the planner blocks the requested geometry change conservatively."));
    QVERIFY(!findAction(plan, PlanActionType::SetGeometry,
                        profile.applications[0].windows[0].id));

    snapshot.windows[0].moveable = true;
    snapshot.windows[0].frameGeometry = QRect(50, 40, 100, 100);
    snapshot.windows[0].resizeable = false;
    plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::WindowNotResizeable));
    const auto resizeDiagnostic = std::find_if(
        plan.diagnostics.cbegin(), plan.diagnostics.cend(), [](const PlanDiagnostic &diagnostic) {
            return diagnostic.code == PlanDiagnosticCode::WindowNotResizeable;
        });
    QVERIFY(resizeDiagnostic != plan.diagnostics.cend());
    QCOMPARE(resizeDiagnostic->message,
             QStringLiteral("KWin reports the window as non-resizable; the planner blocks the requested geometry change conservatively."));
    QVERIFY(!findAction(plan, PlanActionType::SetGeometry,
                        profile.applications[0].windows[0].id));
}

void RestorationPlannerTest::blocksGeometryWhenFullscreenCapabilitiesAreUnavailable()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {false, WindowMaximizeMode::None, false};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {false, WindowMaximizeMode::None, true};
    snapshot.windows[0].moveable = false;
    snapshot.windows[0].resizeable = false;
    snapshot.windows[0].maximizable = false;
    snapshot.windows[0].fullScreenable = true;

    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::WindowNotMoveable));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::WindowNotResizeable));
    const bool moveabilityExplainsFullscreen = std::any_of(
        plan.diagnostics.cbegin(), plan.diagnostics.cend(), [](const PlanDiagnostic &diagnostic) {
            return diagnostic.code == PlanDiagnosticCode::WindowNotMoveable &&
                diagnostic.message.contains(QStringLiteral("fullscreen"));
        });
    const bool resizeabilityExplainsFullscreen = std::any_of(
        plan.diagnostics.cbegin(), plan.diagnostics.cend(), [](const PlanDiagnostic &diagnostic) {
            return diagnostic.code == PlanDiagnosticCode::WindowNotResizeable &&
                diagnostic.message.contains(QStringLiteral("fullscreen"));
        });
    QVERIFY(moveabilityExplainsFullscreen);
    QVERIFY(resizeabilityExplainsFullscreen);
    QVERIFY(!findAction(plan, PlanActionType::SetGeometry,
                        profile.applications[0].windows[0].id));

    const PlanAction *exitFullscreen = findAction(plan, PlanActionType::SetFullscreen,
                                                  profile.applications[0].windows[0].id);
    QVERIFY(exitFullscreen);
    QVERIFY(!exitFullscreen->enabled);
}

void RestorationPlannerTest::plansAllFourMaximizeModes()
{
    const QVector<WindowMaximizeMode> modes{WindowMaximizeMode::None, WindowMaximizeMode::Vertical,
                                           WindowMaximizeMode::Horizontal, WindowMaximizeMode::Full};
    for (const WindowMaximizeMode mode : modes)
    {
        Profile profile = makeProfile();
        profile.applications[0].windows[0].state = {false, mode, false};
        RuntimeSnapshot snapshot = makeSnapshot(profile);
        snapshot.windows[0].state = {false, WindowMaximizeMode::None, false};
        const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
        const PlanAction *maximize = findAction(plan, PlanActionType::SetMaximizeMode,
                                                profile.applications[0].windows[0].id);
        if (mode == WindowMaximizeMode::None)
        {
            QVERIFY(!maximize);
        }
        else
        {
            QVERIFY(maximize);
            QCOMPARE(maximize->maximizeMode, mode);
        }
    }
}

void RestorationPlannerTest::appliesFullscreenAndMinimizedAfterMaximization()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {true, WindowMaximizeMode::Full, true};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {false, WindowMaximizeMode::None, false};
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const int maximize = actionIndex(plan, PlanActionType::SetMaximizeMode,
                                     profile.applications[0].windows[0].id);
    const int fullscreen = actionIndex(plan, PlanActionType::SetFullscreen,
                                       profile.applications[0].windows[0].id);
    const int minimized = actionIndex(plan, PlanActionType::SetMinimized,
                                      profile.applications[0].windows[0].id);
    QVERIFY(maximize >= 0);
    QVERIFY(fullscreen > maximize);
    QVERIFY(minimized > fullscreen);
}

void RestorationPlannerTest::clearsFullscreenAndMinimizedWhenTheTargetIsNormal()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {false, WindowMaximizeMode::None, false};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {true, WindowMaximizeMode::Full, true};
    snapshot.windows[0].frameGeometry = QRect(100, 100, 300, 200);
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));

    const int unminimize = actionIndex(plan, PlanActionType::SetMinimized,
                                       profile.applications[0].windows[0].id);
    const int exitFullscreen = actionIndex(plan, PlanActionType::SetFullscreen,
                                            profile.applications[0].windows[0].id);
    const int unmaximize = actionIndex(plan, PlanActionType::SetMaximizeMode,
                                       profile.applications[0].windows[0].id);
    QVERIFY(unminimize >= 0);
    QVERIFY(exitFullscreen > unminimize);
    QVERIFY(unmaximize > exitFullscreen);
    QVERIFY(!plan.actions.at(unminimize).enabled);
    QVERIFY(!plan.actions.at(exitFullscreen).enabled);
    QCOMPARE(plan.actions.at(unmaximize).maximizeMode, WindowMaximizeMode::None);
}

void RestorationPlannerTest::blocksUnsupportedTargetFullscreenAndMaximizeModes()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {true, WindowMaximizeMode::Full, true};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {false, WindowMaximizeMode::None, false};
    snapshot.windows[0].maximizable = false;
    snapshot.windows[0].fullScreenable = false;
    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::MaximizeUnsupported));
    QVERIFY(hasDiagnostic(plan, PlanDiagnosticCode::FullscreenUnsupported));
    QVERIFY(!findAction(plan, PlanActionType::SetMaximizeMode,
                        profile.applications[0].windows[0].id));
    QVERIFY(!findAction(plan, PlanActionType::SetFullscreen,
                        profile.applications[0].windows[0].id));
}

void RestorationPlannerTest::normalizesWindowStateBeforeGeometryAndRestoresTargetState()
{
    Profile profile = makeProfile();
    profile.applications[0].windows[0].state = {true, WindowMaximizeMode::Full, true};
    RuntimeSnapshot snapshot = makeSnapshot(profile);
    snapshot.windows[0].state = {true, WindowMaximizeMode::Vertical, true};
    snapshot.windows[0].frameGeometry = QRect(0, 0, 1000, 800);

    const RestorationPlan plan = RestorationPlanner::createPlan(profile, snapshot, makeMappings(profile));
    const int unminimize = actionIndex(plan, PlanActionType::SetMinimized,
                                       profile.applications[0].windows[0].id);
    const int exitFullscreen = actionIndex(plan, PlanActionType::SetFullscreen,
                                            profile.applications[0].windows[0].id);
    const int restoreMaximize = actionIndex(plan, PlanActionType::SetMaximizeMode,
                                            profile.applications[0].windows[0].id);
    const int geometry = actionIndex(plan, PlanActionType::SetGeometry,
                                     profile.applications[0].windows[0].id);
    const int verify = actionIndex(plan, PlanActionType::VerifyGeometry,
                                   profile.applications[0].windows[0].id);
    QVERIFY(unminimize >= 0);
    QVERIFY(exitFullscreen > unminimize);
    QVERIFY(restoreMaximize > exitFullscreen);
    QVERIFY(geometry > restoreMaximize);
    QVERIFY(verify > geometry);
    QCOMPARE(plan.actions.at(restoreMaximize).maximizeMode, WindowMaximizeMode::None);

    int targetMaximize = -1;
    int targetFullscreen = -1;
    int targetMinimized = -1;
    for (qsizetype index = verify + 1; index < plan.actions.size(); ++index)
    {
        const PlanAction &action = plan.actions.at(index);
        if (action.windowId != profile.applications[0].windows[0].id)
        {
            continue;
        }
        if (action.type == PlanActionType::SetMaximizeMode && action.maximizeMode == WindowMaximizeMode::Full)
        {
            targetMaximize = static_cast<int>(index);
        }
        if (action.type == PlanActionType::SetFullscreen && action.enabled)
        {
            targetFullscreen = static_cast<int>(index);
        }
        if (action.type == PlanActionType::SetMinimized && action.enabled)
        {
            targetMinimized = static_cast<int>(index);
        }
    }
    QVERIFY(targetMaximize > geometry);
    QVERIFY(targetFullscreen > targetMaximize);
    QVERIFY(targetMinimized > targetFullscreen);
}

void RestorationPlannerTest::producesDeterministicPlansWithoutMutatingInputs()
{
    const Profile profile = makeProfile();
    const RuntimeSnapshot snapshot = makeSnapshot(profile);
    const QVector<DesktopMapping> mappings = makeMappings(profile);
    const Profile profileBefore = profile;
    const RuntimeSnapshot snapshotBefore = snapshot;
    const QVector<DesktopMapping> mappingsBefore = mappings;

    const RestorationPlan first = RestorationPlanner::createPlan(profile, snapshot, mappings);
    const RestorationPlan second = RestorationPlanner::createPlan(profile, snapshot, mappings);
    QVERIFY(first.desktopMappings == second.desktopMappings);
    QVERIFY(first.windowMatches == second.windowMatches);
    QVERIFY(first.actions == second.actions);
    QVERIFY(first.diagnostics == second.diagnostics);
    QCOMPARE(first.originalActiveDesktopId, second.originalActiveDesktopId);
    QVERIFY(first.profileActiveDesktop == second.profileActiveDesktop);
    QCOMPARE(first.finalRuntimeDesktopId, second.finalRuntimeDesktopId);
    QVERIFY(profile == profileBefore);
    QVERIFY(snapshot == snapshotBefore);
    QVERIFY(mappings == mappingsBefore);
}

QTEST_APPLESS_MAIN(RestorationPlannerTest)

#include "test_restoration_planner.moc"
