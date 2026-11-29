#include "kwin/kwin_runtime_snapshot_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest/QtTest>

using namespace kwm::kwin;
using namespace kwm::profiles;
using namespace kwm::restoration;

class KWinRuntimeSnapshotParserTest final : public QObject
{
    Q_OBJECT

    private Q_SLOTS:
    void parsesRuntimeSnapshot();
    void acceptsKWinBracedRuntimeIdentifiers();
    void rejectsMalformedJson();
    void rejectsMismatchedRequestIdentifier();
    void rejectsUnexpectedOperation();
    void rejectsUnsupportedMonitorCount();
    void rejectsUnsupportedProtocolVersion();
    void rejectsMalformedRuntimeDesktopIdentifier();
    void rejectsDuplicateRuntimeDesktopIdentifiers();
    void rejectsUnknownWindowDesktopMembership();
    void rejectsDesktopIdsOnAllDesktopMembership();
    void rejectsDuplicateRuntimeWindowIdentifiers();
    void preservesFractionalFrameGeometry();
    void rejectsInvalidFrameGeometry();
    void rejectsOverflowingWorkArea();
    void rejectsUnsupportedMaximizeMode();
    void rejectsMissingCapabilityInformation();
    void rejectsRemoteInspectionErrors();
};

namespace
{

const QString requestId = QStringLiteral("10000000-0000-4000-8000-000000000001");
const QString firstDesktopId = QStringLiteral("20000000-0000-4000-8000-000000000001");
const QString secondDesktopId = QStringLiteral("20000000-0000-4000-8000-000000000002");
const QString firstWindowId = QStringLiteral("30000000-0000-4000-8000-000000000001");
const QString secondWindowId = QStringLiteral("30000000-0000-4000-8000-000000000002");

QJsonObject capabilities()
{
    return {{QStringLiteral("desktop_creation"), true},
            {QStringLiteral("desktop_activation"), true},
            {QStringLiteral("desktop_membership"), true}};
}

QJsonObject windowCapabilities(bool desktopMembership = true)
{
    return {{QStringLiteral("moveable"), true},
            {QStringLiteral("resizeable"), true},
            {QStringLiteral("maximizable"), true},
            {QStringLiteral("full_screenable"), true},
            {QStringLiteral("desktop_membership_changeable"), desktopMembership}};
}

QJsonObject makeWindow(const QString &id, const QString &desktopFileName,
                       const QJsonArray &desktopIds, bool allDesktops = false)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("desktop_file_name"), desktopFileName},
            {QStringLiteral("resource_class"), QStringLiteral("org.example.Editor")},
            {QStringLiteral("role"), QStringLiteral("main")},
            {QStringLiteral("managed"), true},
            {QStringLiteral("normal_window"), true},
            {QStringLiteral("dialog"), false},
            {QStringLiteral("all_desktops"), allDesktops},
            {QStringLiteral("desktop_ids"), desktopIds},
            {QStringLiteral("frame_geometry"),
             QJsonObject{{QStringLiteral("x"), 100}, {QStringLiteral("y"), 80},
                         {QStringLiteral("width"), 900}, {QStringLiteral("height"), 650}}},
            {QStringLiteral("work_area"),
             QJsonObject{{QStringLiteral("x"), 0}, {QStringLiteral("y"), 32},
                         {QStringLiteral("width"), 1920}, {QStringLiteral("height"), 1048}}},
            {QStringLiteral("state"),
             QJsonObject{{QStringLiteral("minimized"), false},
                         {QStringLiteral("maximize_mode"), QStringLiteral("vertical")},
                         {QStringLiteral("fullscreen"), false}}},
            {QStringLiteral("capabilities"), windowCapabilities()}};
}

QJsonObject validResponse()
{
    const QJsonArray desktops{
        QJsonObject{{QStringLiteral("id"), firstDesktopId}, {QStringLiteral("name"), QStringLiteral("Development")}},
        QJsonObject{{QStringLiteral("id"), secondDesktopId}, {QStringLiteral("name"), QStringLiteral("Communication")}}};
    const QJsonObject editor = makeWindow(firstWindowId, QStringLiteral("org.kde.kate"),
                                          QJsonArray{firstDesktopId, secondDesktopId});
    const QJsonObject sticky = makeWindow(secondWindowId, QStringLiteral("org.kde.konsole"), {}, true);
    const QJsonObject snapshot{
        {QStringLiteral("screen_count"), 1},
        {QStringLiteral("active_desktop_id"), firstDesktopId},
        {QStringLiteral("virtual_desktops"), desktops},
        {QStringLiteral("windows"), QJsonArray{editor, sticky}},
        {QStringLiteral("excluded_window_count"), 3},
        {QStringLiteral("capabilities"), capabilities()}};
    return {{QStringLiteral("protocol_version"), KWinRuntimeSnapshotParser::ProtocolVersion},
            {QStringLiteral("request_id"), requestId},
            {QStringLiteral("operation"), QStringLiteral("inspect")},
            {QStringLiteral("snapshot"), snapshot}};
}

ProfileResult<RuntimeSnapshot> parse(const QJsonObject &response)
{
    return KWinRuntimeSnapshotParser::parse(QJsonDocument(response).toJson(QJsonDocument::Compact), requestId);
}

} // namespace

void KWinRuntimeSnapshotParserTest::parsesRuntimeSnapshot()
{
    const auto result = parse(validResponse());
    QVERIFY(std::holds_alternative<RuntimeSnapshot>(result));
    const RuntimeSnapshot snapshot = std::get<RuntimeSnapshot>(result);
    QCOMPARE(snapshot.protocolVersion, 1);
    QCOMPARE(snapshot.screenCount, 1);
    QCOMPARE(snapshot.activeDesktopId.toString(QUuid::WithoutBraces), firstDesktopId);
    QCOMPARE(snapshot.desktops.size(), 2);
    QCOMPARE(snapshot.desktops[0].name, QStringLiteral("Development"));
    QCOMPARE(snapshot.windows.size(), 2);
    QCOMPARE(snapshot.windows[0].desktopFileName, QStringLiteral("org.kde.kate"));
    QCOMPARE(snapshot.windows[0].resourceClass, QStringLiteral("org.example.Editor"));
    QVERIFY(snapshot.windows[0].role == std::optional<QString>(QStringLiteral("main")));
    QCOMPARE(snapshot.windows[0].desktopIds,
             QVector<QUuid>({QUuid(firstDesktopId), QUuid(secondDesktopId)}));
    QCOMPARE(snapshot.windows[0].frameGeometry, QRectF(100, 80, 900, 650));
    QVERIFY(snapshot.windows[0].workArea == std::optional<QRect>(QRect(0, 32, 1920, 1048)));
    QCOMPARE(snapshot.windows[0].state.maximizeMode, WindowMaximizeMode::Vertical);
    QVERIFY(snapshot.windows[1].allDesktops);
    QVERIFY(snapshot.windows[1].desktopIds.isEmpty());
    QVERIFY(snapshot.desktopCreationSupported);
    QVERIFY(snapshot.desktopActivationSupported);
    QVERIFY(snapshot.desktopMembershipSupported);
    QCOMPARE(snapshot.excludedWindowCount, 3);
}

void KWinRuntimeSnapshotParserTest::acceptsKWinBracedRuntimeIdentifiers()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    snapshot.insert(QStringLiteral("active_desktop_id"), QStringLiteral("{%1}").arg(firstDesktopId));
    QJsonArray desktops = snapshot.value(QStringLiteral("virtual_desktops")).toArray();
    QJsonObject firstDesktop = desktops[0].toObject();
    firstDesktop.insert(QStringLiteral("id"), QStringLiteral("{%1}").arg(firstDesktopId));
    desktops[0] = firstDesktop;
    snapshot.insert(QStringLiteral("virtual_desktops"), desktops);
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject editor = windows[0].toObject();
    editor.insert(QStringLiteral("id"), QStringLiteral("{%1}").arg(firstWindowId));
    editor.insert(QStringLiteral("desktop_ids"), QJsonArray{QStringLiteral("{%1}").arg(firstDesktopId), secondDesktopId});
    windows[0] = editor;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);

    const auto result = parse(response);
    QVERIFY(std::holds_alternative<RuntimeSnapshot>(result));
    const RuntimeSnapshot parsed = std::get<RuntimeSnapshot>(result);
    QCOMPARE(parsed.windows[0].id, QUuid(firstWindowId));
    QCOMPARE(parsed.desktops[0].id, QUuid(firstDesktopId));
    QCOMPARE(parsed.windows[0].desktopIds[0], QUuid(firstDesktopId));
}

void KWinRuntimeSnapshotParserTest::rejectsMalformedJson()
{
    const auto result = KWinRuntimeSnapshotParser::parse(QByteArrayLiteral("{bad"), requestId);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).code, ProfileErrorCode::InvalidJson);
}

void KWinRuntimeSnapshotParserTest::rejectsMismatchedRequestIdentifier()
{
    QJsonObject response = validResponse();
    response.insert(QStringLiteral("request_id"), QStringLiteral("different"));
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("request_id"));
}

void KWinRuntimeSnapshotParserTest::rejectsUnexpectedOperation()
{
    QJsonObject response = validResponse();
    response.insert(QStringLiteral("operation"), QStringLiteral("capture"));
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("operation"));
}

void KWinRuntimeSnapshotParserTest::rejectsUnsupportedMonitorCount()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    snapshot.insert(QStringLiteral("screen_count"), 2);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.screen_count"));
}

void KWinRuntimeSnapshotParserTest::rejectsUnsupportedProtocolVersion()
{
    QJsonObject response = validResponse();
    response.insert(QStringLiteral("protocol_version"), 2);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("protocol_version"));
}

void KWinRuntimeSnapshotParserTest::rejectsMalformedRuntimeDesktopIdentifier()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray desktops = snapshot.value(QStringLiteral("virtual_desktops")).toArray();
    QJsonObject first = desktops[0].toObject();
    first.insert(QStringLiteral("id"), QStringLiteral("not-a-uuid"));
    desktops[0] = first;
    snapshot.insert(QStringLiteral("virtual_desktops"), desktops);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.virtual_desktops[0].id"));
}

void KWinRuntimeSnapshotParserTest::rejectsDuplicateRuntimeDesktopIdentifiers()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray desktops = snapshot.value(QStringLiteral("virtual_desktops")).toArray();
    QJsonObject second = desktops[1].toObject();
    second.insert(QStringLiteral("id"), firstDesktopId);
    desktops[1] = second;
    snapshot.insert(QStringLiteral("virtual_desktops"), desktops);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.virtual_desktops[1].id"));
}

void KWinRuntimeSnapshotParserTest::rejectsUnknownWindowDesktopMembership()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject editor = windows[0].toObject();
    editor.insert(QStringLiteral("desktop_ids"), QJsonArray{QStringLiteral("40000000-0000-4000-8000-000000000001")});
    windows[0] = editor;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.windows[0].desktop_ids[0]"));
}

void KWinRuntimeSnapshotParserTest::rejectsDesktopIdsOnAllDesktopMembership()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject sticky = windows[1].toObject();
    sticky.insert(QStringLiteral("desktop_ids"), QJsonArray{firstDesktopId});
    windows[1] = sticky;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.windows[1].desktop_ids"));
}

void KWinRuntimeSnapshotParserTest::rejectsDuplicateRuntimeWindowIdentifiers()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject second = windows[1].toObject();
    second.insert(QStringLiteral("id"), firstWindowId);
    windows[1] = second;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.windows[1].id"));
}

void KWinRuntimeSnapshotParserTest::preservesFractionalFrameGeometry()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject editor = windows[0].toObject();
    QJsonObject frame = editor.value(QStringLiteral("frame_geometry")).toObject();
    frame.insert(QStringLiteral("x"), -10.25);
    frame.insert(QStringLiteral("y"), 80.5);
    frame.insert(QStringLiteral("width"), 900.75);
    editor.insert(QStringLiteral("frame_geometry"), frame);
    windows[0] = editor;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<RuntimeSnapshot>(result));
    QCOMPARE(QRectF(std::get<RuntimeSnapshot>(result).windows[0].frameGeometry),
             QRectF(-10.25, 80.5, 900.75, 650));
}

void KWinRuntimeSnapshotParserTest::rejectsInvalidFrameGeometry()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject editor = windows[0].toObject();
    QJsonObject frame = editor.value(QStringLiteral("frame_geometry")).toObject();
    frame.insert(QStringLiteral("width"), 0);
    editor.insert(QStringLiteral("frame_geometry"), frame);
    windows[0] = editor;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.windows[0].frame_geometry"));
}

void KWinRuntimeSnapshotParserTest::rejectsOverflowingWorkArea()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject editor = windows[0].toObject();
    QJsonObject area = editor.value(QStringLiteral("work_area")).toObject();
    area.insert(QStringLiteral("x"), 2147483647);
    editor.insert(QStringLiteral("work_area"), area);
    windows[0] = editor;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.windows[0].work_area"));
}

void KWinRuntimeSnapshotParserTest::rejectsUnsupportedMaximizeMode()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonArray windows = snapshot.value(QStringLiteral("windows")).toArray();
    QJsonObject editor = windows[0].toObject();
    QJsonObject state = editor.value(QStringLiteral("state")).toObject();
    state.insert(QStringLiteral("maximize_mode"), QStringLiteral("diagonal"));
    editor.insert(QStringLiteral("state"), state);
    windows[0] = editor;
    snapshot.insert(QStringLiteral("windows"), windows);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.windows[0].state.maximize_mode"));
}

void KWinRuntimeSnapshotParserTest::rejectsMissingCapabilityInformation()
{
    QJsonObject response = validResponse();
    QJsonObject snapshot = response.value(QStringLiteral("snapshot")).toObject();
    QJsonObject capabilitiesObject = snapshot.value(QStringLiteral("capabilities")).toObject();
    capabilitiesObject.remove(QStringLiteral("desktop_activation"));
    snapshot.insert(QStringLiteral("capabilities"), capabilitiesObject);
    response.insert(QStringLiteral("snapshot"), snapshot);
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QCOMPARE(std::get<ProfileError>(result).path, QStringLiteral("snapshot.capabilities.desktop_activation"));
}

void KWinRuntimeSnapshotParserTest::rejectsRemoteInspectionErrors()
{
    QJsonObject response{{QStringLiteral("protocol_version"), KWinRuntimeSnapshotParser::ProtocolVersion},
                         {QStringLiteral("request_id"), requestId},
                         {QStringLiteral("operation"), QStringLiteral("inspect")},
                         {QStringLiteral("error"),
                          QJsonObject{{QStringLiteral("code"), QStringLiteral("unsupported_screen_count")},
                                      {QStringLiteral("message"), QStringLiteral("Multiple screens are not supported.")}}}};
    const auto result = parse(response);
    QVERIFY(std::holds_alternative<ProfileError>(result));
    QVERIFY(std::get<ProfileError>(result).message.contains(QStringLiteral("Multiple screens")));
}

QTEST_APPLESS_MAIN(KWinRuntimeSnapshotParserTest)

#include "test_kwin_runtime_snapshot_parser.moc"
