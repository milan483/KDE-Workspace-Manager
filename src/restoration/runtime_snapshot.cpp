#include "restoration/runtime_snapshot.h"

#include <QSet>

#include <cmath>
#include <limits>

namespace kwm::restoration
{

QVector<profiles::ProfileIssue> RuntimeSnapshotValidator::validate(const RuntimeSnapshot &snapshot)
{
    using profiles::ProfileIssue;
    QVector<ProfileIssue> issues;
    const auto add = [&issues](const QString &path, const QString &message) {
        issues.push_back({path, message});
    };

    if (snapshot.protocolVersion != 1)
    {
        add(QStringLiteral("protocol_version"), QStringLiteral("Runtime snapshot protocol version is unsupported."));
    }
    if (snapshot.screenCount != 1)
    {
        add(QStringLiteral("screen_count"), QStringLiteral("Runtime snapshot requires exactly one screen."));
    }
    if (snapshot.excludedWindowCount < 0)
    {
        add(QStringLiteral("excluded_window_count"), QStringLiteral("Excluded window count must not be negative."));
    }
    if (snapshot.desktops.isEmpty())
    {
        add(QStringLiteral("virtual_desktops"), QStringLiteral("At least one runtime virtual desktop is required."));
    }

    QSet<QUuid> desktopIds;
    for (qsizetype index = 0; index < snapshot.desktops.size(); ++index)
    {
        const RuntimeDesktop &desktop = snapshot.desktops.at(index);
        const QString path = QStringLiteral("virtual_desktops[%1]").arg(index);
        if (desktop.id.isNull())
        {
            add(path + QStringLiteral(".id"), QStringLiteral("Runtime desktop identifier must be a non-null UUID."));
        }
        else if (desktopIds.contains(desktop.id))
        {
            add(path + QStringLiteral(".id"), QStringLiteral("Runtime desktop identifier is duplicated."));
        }
        desktopIds.insert(desktop.id);
        if (desktop.name.trimmed().isEmpty())
        {
            add(path + QStringLiteral(".name"), QStringLiteral("Runtime desktop name must not be empty."));
        }
    }

    if (snapshot.activeDesktopId.isNull())
    {
        add(QStringLiteral("active_desktop_id"), QStringLiteral("Active runtime desktop identifier must be a non-null UUID."));
    }
    else if (!desktopIds.contains(snapshot.activeDesktopId))
    {
        add(QStringLiteral("active_desktop_id"), QStringLiteral("Active runtime desktop does not exist in the snapshot."));
    }

    QSet<QUuid> windowIds;
    for (qsizetype index = 0; index < snapshot.windows.size(); ++index)
    {
        const RuntimeWindow &window = snapshot.windows.at(index);
        const QString path = QStringLiteral("windows[%1]").arg(index);
        if (window.id.isNull())
        {
            add(path + QStringLiteral(".id"), QStringLiteral("Runtime window identifier must be a non-null UUID."));
        }
        else if (windowIds.contains(window.id))
        {
            add(path + QStringLiteral(".id"), QStringLiteral("Runtime window identifier is duplicated."));
        }
        windowIds.insert(window.id);

        if (!window.managed || (!window.normalWindow && !window.dialog))
        {
            add(path, QStringLiteral("Runtime snapshot contains a window outside the managed normal/dialog scope."));
        }
        const QRectF &frame = window.frameGeometry;
        const double minimum = std::numeric_limits<int>::min();
        const double maximum = std::numeric_limits<int>::max();
        if (!std::isfinite(frame.x()) || !std::isfinite(frame.y()) ||
            !std::isfinite(frame.width()) || !std::isfinite(frame.height()) ||
            frame.x() < minimum || frame.y() < minimum ||
            frame.width() <= 0 || frame.height() <= 0 ||
            frame.width() > maximum || frame.height() > maximum ||
            frame.right() > maximum || frame.bottom() > maximum)
        {
            add(path + QStringLiteral(".frame_geometry"),
                QStringLiteral("Runtime frame geometry must be finite, in range, and have positive dimensions."));
        }
        if (window.workArea.has_value() && (window.workArea->width() <= 0 || window.workArea->height() <= 0))
        {
            add(path + QStringLiteral(".work_area"), QStringLiteral("Runtime work area must have positive dimensions."));
        }
        if (window.role.has_value() && window.role->trimmed().isEmpty())
        {
            add(path + QStringLiteral(".role"), QStringLiteral("Runtime window role must not be empty when present."));
        }
        if (profiles::windowMaximizeModeToString(window.state.maximizeMode).isEmpty())
        {
            add(path + QStringLiteral(".state.maximize_mode"), QStringLiteral("Runtime maximize mode is unsupported."));
        }

        if (window.allDesktops && !window.desktopIds.isEmpty())
        {
            add(path + QStringLiteral(".desktop_ids"), QStringLiteral("All-desktop windows must not list specific desktop IDs."));
        }
        if (!window.allDesktops && window.desktopIds.isEmpty())
        {
            add(path + QStringLiteral(".desktop_ids"), QStringLiteral("Specific desktop membership must not be empty."));
        }

        QSet<QUuid> memberships;
        for (qsizetype desktopIndex = 0; desktopIndex < window.desktopIds.size(); ++desktopIndex)
        {
            const QUuid desktopId = window.desktopIds.at(desktopIndex);
            const QString membershipPath = path + QStringLiteral(".desktop_ids[%1]").arg(desktopIndex);
            if (desktopId.isNull() || !desktopIds.contains(desktopId))
            {
                add(membershipPath, QStringLiteral("Runtime window references an unknown desktop."));
            }
            if (memberships.contains(desktopId))
            {
                add(membershipPath, QStringLiteral("Runtime window contains a duplicate desktop membership."));
            }
            memberships.insert(desktopId);
        }
    }

    return issues;
}

} // namespace kwm::restoration
