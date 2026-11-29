#pragma once

#include "profiles/profile.h"
#include "profiles/profile_error.h"

#include <QRect>
#include <QString>
#include <QVector>

#include <optional>

namespace kwm::restoration
{

struct RuntimeDesktop
{
    QUuid id;
    QString name;

    bool operator==(const RuntimeDesktop &) const = default;
};

struct RuntimeWindow
{
    QUuid id;
    QString desktopFileName;
    QString resourceClass;
    std::optional<QString> role;
    bool allDesktops = false;
    QVector<QUuid> desktopIds;
    QRectF frameGeometry;
    std::optional<QRect> workArea;
    profiles::WindowState state;
    bool managed = true;
    bool normalWindow = true;
    bool dialog = false;
    // KWin-reported interactive capabilities; false is a conservative planning
    // constraint, not proof that a scripted frameGeometry setter will be rejected.
    bool moveable = true;
    bool resizeable = true;
    bool maximizable = true;
    bool fullScreenable = true;
    bool desktopMembershipChangeable = true;

    bool operator==(const RuntimeWindow &) const = default;
};

struct RuntimeSnapshot
{
    int protocolVersion = 1;
    int screenCount = 1;
    QUuid activeDesktopId;
    QVector<RuntimeDesktop> desktops;
    QVector<RuntimeWindow> windows;
    int excludedWindowCount = 0;
    bool desktopCreationSupported = true;
    bool desktopActivationSupported = true;
    bool desktopMembershipSupported = true;

    bool operator==(const RuntimeSnapshot &) const = default;
};

struct DesktopMapping
{
    QUuid profileId;
    QUuid logicalDesktopId;
    QUuid runtimeDesktopId;

    bool operator==(const DesktopMapping &) const = default;
};

class RuntimeSnapshotValidator final
{
    public:
    [[nodiscard]] static QVector<profiles::ProfileIssue> validate(const RuntimeSnapshot &snapshot);
};

} // namespace kwm::restoration
