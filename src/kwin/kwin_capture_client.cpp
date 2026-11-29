#include "kwin/kwin_capture_client.h"
#include "kwin/kwin_snapshot_parser.h"
#include "kwin/kwin_runtime_snapshot_parser.h"

#include "kwin/kwin_bridge_service.h"
#include "kwin/kwin_request_queue.h"
#include "kwin/kwin_script_controller.h"

#include <QMetaType>
#include <QStandardPaths>

namespace
{

constexpr int RequestTimeoutMs = 15000;

} // namespace

namespace kwm::kwin
{

KWinCaptureClient::KWinCaptureClient(QObject *parent)
    : kwm::workspaces::WorkspaceCaptureBackend(parent)
    , m_queue(new KWinRequestQueue(this))
    , m_bridge(new KWinBridgeService(m_queue, this))
    , m_scriptController(new KWinScriptController(this))
{
    qRegisterMetaType<kwm::workspaces::WorkspaceCaptureSnapshot>();
    qRegisterMetaType<kwm::restoration::RuntimeSnapshot>();

    connect(m_queue, &KWinRequestQueue::requestCompleted, this,
            &KWinCaptureClient::handleResponse);
    connect(m_scriptController, &KWinScriptController::started, this,
            &KWinCaptureClient::started);
    m_requestTimeout.setSingleShot(true);
    m_requestTimeout.setInterval(RequestTimeoutMs);
    connect(&m_requestTimeout, &QTimer::timeout, this, &KWinCaptureClient::handleRequestTimeout);

    connect(m_scriptController, &KWinScriptController::stopped, this, [this]() {
        failPendingRequest(QStringLiteral("state"),
                           QStringLiteral("The KWin integration script stopped before returning the requested snapshot."));
        Q_EMIT stopped();
    });
    connect(m_scriptController, &KWinScriptController::failed, this, [this](const QString &message) {
        failPendingRequest(QStringLiteral("bridge"),
                           QStringLiteral("The KWin integration script failed before returning the requested snapshot: %1").arg(message));
        Q_EMIT failed(message);
    });
}

QString KWinCaptureClient::installedScriptPath()
{
    return QStandardPaths::locate(QStandardPaths::GenericDataLocation,
                                  QStringLiteral("kwin/scripts/kde-workspace-manager/contents/code/main.js"));
}

bool KWinCaptureClient::isBridgeReady() const
{
    return m_bridge->isRegistered();
}

bool KWinCaptureClient::isRunning() const
{
    return m_scriptController->isRunning();
}

QString KWinCaptureClient::bridgeRegistrationError() const
{
    return m_bridge->registrationError();
}

void KWinCaptureClient::start()
{
    start(QString{});
}

void KWinCaptureClient::start(const QString &scriptPath)
{
    if (!m_bridge->isRegistered())
    {
        Q_EMIT failed(m_bridge->registrationError());
        return;
    }
    const QString resolvedScriptPath = scriptPath.isEmpty() ? installedScriptPath() : scriptPath;
    if (resolvedScriptPath.isEmpty())
    {
        Q_EMIT failed(QStringLiteral("The installed KWin integration script could not be located."));
        return;
    }
    m_scriptController->start(resolvedScriptPath);
}

void KWinCaptureClient::stop()
{
    failPendingRequest(QStringLiteral("state"),
                       QStringLiteral("The KWin request was cancelled because the integration script was stopped."));
    m_scriptController->stop();
}

QString KWinCaptureClient::capture(const QString &profileName)
{
    if (!m_bridge->isRegistered())
    {
        Q_EMIT captureFailed({}, QStringLiteral("bridge"), m_bridge->registrationError());
        return {};
    }
    if (!m_scriptController->isRunning())
    {
        Q_EMIT captureFailed({}, QStringLiteral("state"),
                             QStringLiteral("The KWin integration script is not running."));
        return {};
    }
    if (profileName.trimmed().isEmpty())
    {
        Q_EMIT captureFailed({}, QStringLiteral("profile_name"),
                             QStringLiteral("Profile name must not be empty."));
        return {};
    }
    if (!m_pendingProfileNames.isEmpty() || !m_pendingRuntimeInspections.isEmpty())
    {
        Q_EMIT captureFailed({}, QStringLiteral("state"),
                             QStringLiteral("A KWin request is already in progress."));
        return {};
    }

    const QString requestId = m_queue->enqueueCaptureRequest();
    m_pendingProfileNames.insert(requestId, profileName);
    m_requestTimeout.start();
    return requestId;
}

QString KWinCaptureClient::inspectRuntime()
{
    if (!m_bridge->isRegistered())
    {
        Q_EMIT runtimeInspectionFailed({}, QStringLiteral("bridge"), m_bridge->registrationError());
        return {};
    }
    if (!m_scriptController->isRunning())
    {
        Q_EMIT runtimeInspectionFailed({}, QStringLiteral("state"),
                                      QStringLiteral("The KWin integration script is not running."));
        return {};
    }
    if (!m_pendingProfileNames.isEmpty() || !m_pendingRuntimeInspections.isEmpty())
    {
        Q_EMIT runtimeInspectionFailed({}, QStringLiteral("state"),
                                      QStringLiteral("A KWin request is already in progress."));
        return {};
    }

    const QString requestId = m_queue->enqueueRuntimeInspectionRequest();
    if (requestId.isEmpty())
    {
        Q_EMIT runtimeInspectionFailed({}, QStringLiteral("queue"),
                                      QStringLiteral("The KWin runtime inspection request could not be queued."));
        return {};
    }
    m_pendingRuntimeInspections.insert(requestId);
    m_requestTimeout.start();
    return requestId;
}

void KWinCaptureClient::handleResponse(const QString &requestId, const QString &responseJson)
{
    const auto profileName = m_pendingProfileNames.find(requestId);
    if (profileName != m_pendingProfileNames.end())
    {
        const QString name = profileName.value();
        m_pendingProfileNames.erase(profileName);
        m_requestTimeout.stop();

        const auto result = KWinSnapshotParser::parse(responseJson.toUtf8(), requestId, name);
        if (const auto *error = std::get_if<profiles::ProfileError>(&result))
        {
            Q_EMIT captureFailed(requestId, error->path, error->message);
            return;
        }

        Q_EMIT captureCompleted(requestId, std::get<kwm::workspaces::WorkspaceCaptureSnapshot>(result));
        return;
    }

    if (!m_pendingRuntimeInspections.remove(requestId))
    {
        return;
    }
    m_requestTimeout.stop();

    const auto result = KWinRuntimeSnapshotParser::parse(responseJson.toUtf8(), requestId);
    if (const auto *error = std::get_if<profiles::ProfileError>(&result))
    {
        Q_EMIT runtimeInspectionFailed(requestId, error->path, error->message);
        return;
    }
    Q_EMIT runtimeInspectionCompleted(requestId, std::get<kwm::restoration::RuntimeSnapshot>(result));
}

void KWinCaptureClient::handleRequestTimeout()
{
    failPendingRequest(QStringLiteral("timeout"),
                       QStringLiteral("Timed out waiting for KWin to return the requested snapshot."));
}

void KWinCaptureClient::failPendingRequest(const QString &path, const QString &message)
{
    if (m_pendingProfileNames.isEmpty() && m_pendingRuntimeInspections.isEmpty())
    {
        return;
    }

    if (!m_pendingProfileNames.isEmpty())
    {
        const QString requestId = m_pendingProfileNames.constBegin().key();
        const bool requestCancelled = m_queue->cancelRequest(requestId);
        Q_UNUSED(requestCancelled)
        m_pendingProfileNames.remove(requestId);
        m_requestTimeout.stop();
        Q_EMIT captureFailed(requestId, path, message);
        return;
    }

    const QString requestId = *m_pendingRuntimeInspections.cbegin();
    const bool requestCancelled = m_queue->cancelRequest(requestId);
    Q_UNUSED(requestCancelled)
    m_pendingRuntimeInspections.remove(requestId);
    m_requestTimeout.stop();
    Q_EMIT runtimeInspectionFailed(requestId, path, message);
}

} // namespace kwm::kwin
