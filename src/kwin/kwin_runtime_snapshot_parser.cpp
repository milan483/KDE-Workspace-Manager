#include "kwin/kwin_runtime_snapshot_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSet>

#include <cmath>
#include <limits>

namespace kwm::kwin
{
namespace
{

using profiles::ProfileError;
using profiles::ProfileErrorCode;
using profiles::ProfileResult;
using restoration::RuntimeDesktop;
using restoration::RuntimeSnapshot;
using restoration::RuntimeWindow;

ProfileError structureError(const QString &path, const QString &message)
{
    return {ProfileErrorCode::InvalidStructure, message, path, {}};
}

ProfileError invalidArgument(const QString &path, const QString &message)
{
    return {ProfileErrorCode::InvalidArgument, message, path, {}};
}

bool requiredString(const QJsonObject &object, const QString &key, const QString &path,
                    QString &result, ProfileError &error, bool allowEmpty = false)
{
    const QJsonValue value = object.value(key);
    const QString propertyPath = path.isEmpty() ? key : path + QLatin1Char('.') + key;
    if (!value.isString() || (!allowEmpty && value.toString().trimmed().isEmpty()))
    {
        error = structureError(propertyPath, allowEmpty
            ? QStringLiteral("Required property must be a string.")
            : QStringLiteral("Required property must be a non-empty string."));
        return false;
    }
    result = value.toString();
    return true;
}

bool requiredBoolean(const QJsonObject &object, const QString &key, const QString &path,
                     bool &result, ProfileError &error)
{
    const QJsonValue value = object.value(key);
    const QString propertyPath = path.isEmpty() ? key : path + QLatin1Char('.') + key;
    if (!value.isBool())
    {
        error = structureError(propertyPath, QStringLiteral("Required property must be a boolean."));
        return false;
    }
    result = value.toBool();
    return true;
}

bool requiredInteger(const QJsonObject &object, const QString &key, const QString &path,
                     int &result, ProfileError &error, bool allowNegative = false)
{
    const QJsonValue value = object.value(key);
    const QString propertyPath = path.isEmpty() ? key : path + QLatin1Char('.') + key;
    if (!value.isDouble())
    {
        error = structureError(propertyPath, QStringLiteral("Required property must be an integer."));
        return false;
    }
    const double number = value.toDouble();
    if (!std::isfinite(number) || std::floor(number) != number ||
        number < (allowNegative ? static_cast<double>(std::numeric_limits<int>::min()) : 0.0) ||
        number > static_cast<double>(std::numeric_limits<int>::max()))
    {
        error = structureError(propertyPath, QStringLiteral("Required property must be an in-range integer."));
        return false;
    }
    result = static_cast<int>(number);
    return true;
}

bool requiredObject(const QJsonObject &object, const QString &key, const QString &path,
                    QJsonObject &result, ProfileError &error)
{
    const QJsonValue value = object.value(key);
    const QString propertyPath = path.isEmpty() ? key : path + QLatin1Char('.') + key;
    if (!value.isObject())
    {
        error = structureError(propertyPath, QStringLiteral("Required property must be an object."));
        return false;
    }
    result = value.toObject();
    return true;
}

bool parseUuid(const QString &value, const QString &path, QUuid &result, ProfileError &error)
{
    if (value != value.trimmed())
    {
        error = structureError(path, QStringLiteral("Runtime identifier must be a canonical UUID."));
        return false;
    }
    QString uuidText = value;
    const bool hasOpeningBrace = uuidText.startsWith(QLatin1Char('{'));
    const bool hasClosingBrace = uuidText.endsWith(QLatin1Char('}'));
    if (hasOpeningBrace != hasClosingBrace)
    {
        error = structureError(path, QStringLiteral("Runtime identifier must be a canonical UUID."));
        return false;
    }
    if (hasOpeningBrace)
    {
        uuidText = uuidText.mid(1, uuidText.size() - 2);
    }
    const QUuid parsed(uuidText);
    if (parsed.isNull() || parsed.toString(QUuid::WithoutBraces) != uuidText.toLower())
    {
        error = structureError(path, QStringLiteral("Runtime identifier must be a canonical UUID with or without braces."));
        return false;
    }
    result = parsed;
    return true;
}

bool requiredUuid(const QJsonObject &object, const QString &key, const QString &path,
                  QUuid &result, ProfileError &error)
{
    QString value;
    if (!requiredString(object, key, path, value, error))
    {
        return false;
    }
    return parseUuid(value, path.isEmpty() ? key : path + QLatin1Char('.') + key, result, error);
}

bool parseRect(const QJsonObject &object, const QString &path, QRect &result,
               ProfileError &error, bool allowNegativeOrigin)
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    if (!requiredInteger(object, QStringLiteral("x"), path, x, error, allowNegativeOrigin) ||
        !requiredInteger(object, QStringLiteral("y"), path, y, error, allowNegativeOrigin) ||
        !requiredInteger(object, QStringLiteral("width"), path, width, error) ||
        !requiredInteger(object, QStringLiteral("height"), path, height, error))
    {
        return false;
    }
    if (width <= 0 || height <= 0)
    {
        error = structureError(path, QStringLiteral("Rectangle width and height must be positive."));
        return false;
    }
    if (static_cast<qint64>(x) + width > std::numeric_limits<int>::max() ||
        static_cast<qint64>(y) + height > std::numeric_limits<int>::max())
    {
        error = structureError(path, QStringLiteral("Rectangle edges exceed the supported coordinate range."));
        return false;
    }
    result = QRect(x, y, width, height);
    return true;
}

bool parseFrameRect(const QJsonObject &object, const QString &path, QRectF &result,
                    ProfileError &error)
{
    double values[4]{};
    const QString keys[]{QStringLiteral("x"), QStringLiteral("y"),
                         QStringLiteral("width"), QStringLiteral("height")};
    for (int index = 0; index < 4; ++index)
    {
        const QJsonValue value = object.value(keys[index]);
        if (!value.isDouble() || !std::isfinite(value.toDouble()))
        {
            error = structureError(path + QLatin1Char('.') + keys[index],
                                   QStringLiteral("Frame coordinate must be a finite number."));
            return false;
        }
        values[index] = value.toDouble();
    }
    const double minimum = std::numeric_limits<int>::min();
    const double maximum = std::numeric_limits<int>::max();
    if (values[0] < minimum || values[1] < minimum ||
        values[2] <= 0 || values[3] <= 0 ||
        values[2] > maximum || values[3] > maximum ||
        values[0] + values[2] > maximum || values[1] + values[3] > maximum)
    {
        error = structureError(path, QStringLiteral("Frame rectangle must be in range and have positive dimensions."));
        return false;
    }
    result = QRectF(values[0], values[1], values[2], values[3]);
    return true;
}

bool parseMaximizeMode(const QJsonObject &object, const QString &path,
                       profiles::WindowMaximizeMode &result, ProfileError &error)
{
    QString value;
    if (!requiredString(object, QStringLiteral("maximize_mode"), path, value, error))
    {
        return false;
    }
    const auto mode = profiles::windowMaximizeModeFromString(value);
    if (!mode.has_value())
    {
        error = structureError(path + QStringLiteral(".maximize_mode"),
                               QStringLiteral("Runtime maximize mode is unsupported."));
        return false;
    }
    result = *mode;
    return true;
}

} // namespace

ProfileResult<restoration::RuntimeSnapshot> KWinRuntimeSnapshotParser::parse(
    const QByteArray &responseJson, const QString &expectedRequestId)
{
    if (expectedRequestId.trimmed().isEmpty())
    {
        return invalidArgument(QStringLiteral("request_id"), QStringLiteral("Expected request identifier must not be empty."));
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(responseJson, &parseError);
    if (parseError.error != QJsonParseError::NoError)
    {
        return ProfileError{ProfileErrorCode::InvalidJson, parseError.errorString(), {}, {}};
    }
    if (!document.isObject())
    {
        return structureError({}, QStringLiteral("KWin runtime inspection response must be a JSON object."));
    }

    const QJsonObject response = document.object();
    if (response.value(QStringLiteral("protocol_version")).toInt(-1) != ProtocolVersion)
    {
        return invalidArgument(QStringLiteral("protocol_version"), QStringLiteral("Unsupported KWin bridge protocol version."));
    }

    QString requestId;
    ProfileError error;
    if (!requiredString(response, QStringLiteral("request_id"), {}, requestId, error))
    {
        return error;
    }
    if (requestId != expectedRequestId)
    {
        return invalidArgument(QStringLiteral("request_id"), QStringLiteral("KWin runtime response does not match the pending request."));
    }

    QString operation;
    if (!requiredString(response, QStringLiteral("operation"), {}, operation, error))
    {
        return error;
    }
    if (operation != QStringLiteral("inspect"))
    {
        return invalidArgument(QStringLiteral("operation"), QStringLiteral("Unexpected KWin bridge operation."));
    }

    if (response.value(QStringLiteral("error")).isObject())
    {
        const QJsonObject remoteError = response.value(QStringLiteral("error")).toObject();
        const QString message = remoteError.value(QStringLiteral("message")).toString(
            QStringLiteral("KWin runtime inspection failed."));
        const QString code = remoteError.value(QStringLiteral("code")).toString();
        return invalidArgument(QStringLiteral("error") + (code.isEmpty() ? QString{} : QStringLiteral(".") + code), message);
    }

    QJsonObject snapshotObject;
    if (!requiredObject(response, QStringLiteral("snapshot"), {}, snapshotObject, error))
    {
        return error;
    }

    RuntimeSnapshot snapshot;
    if (!requiredInteger(snapshotObject, QStringLiteral("screen_count"), QStringLiteral("snapshot"),
                         snapshot.screenCount, error) ||
        !requiredUuid(snapshotObject, QStringLiteral("active_desktop_id"), QStringLiteral("snapshot"),
                      snapshot.activeDesktopId, error) ||
        !requiredInteger(snapshotObject, QStringLiteral("excluded_window_count"), QStringLiteral("snapshot"),
                         snapshot.excludedWindowCount, error))
    {
        return error;
    }
    if (snapshot.screenCount != 1)
    {
        return invalidArgument(QStringLiteral("snapshot.screen_count"),
                               QStringLiteral("Runtime inspection currently supports exactly one monitor."));
    }

    QJsonObject capabilities;
    if (!requiredObject(snapshotObject, QStringLiteral("capabilities"), QStringLiteral("snapshot"),
                        capabilities, error) ||
        !requiredBoolean(capabilities, QStringLiteral("desktop_creation"), QStringLiteral("snapshot.capabilities"),
                         snapshot.desktopCreationSupported, error) ||
        !requiredBoolean(capabilities, QStringLiteral("desktop_activation"), QStringLiteral("snapshot.capabilities"),
                         snapshot.desktopActivationSupported, error) ||
        !requiredBoolean(capabilities, QStringLiteral("desktop_membership"), QStringLiteral("snapshot.capabilities"),
                         snapshot.desktopMembershipSupported, error))
    {
        return error;
    }

    const QJsonValue desktopsValue = snapshotObject.value(QStringLiteral("virtual_desktops"));
    if (!desktopsValue.isArray() || desktopsValue.toArray().isEmpty())
    {
        return structureError(QStringLiteral("snapshot.virtual_desktops"),
                              QStringLiteral("At least one runtime virtual desktop is required."));
    }

    QSet<QUuid> desktopIds;
    const QJsonArray desktops = desktopsValue.toArray();
    for (qsizetype index = 0; index < desktops.size(); ++index)
    {
        const QString path = QStringLiteral("snapshot.virtual_desktops[%1]").arg(index);
        if (!desktops.at(index).isObject())
        {
            return structureError(path, QStringLiteral("Runtime desktop entry must be an object."));
        }
        const QJsonObject desktopObject = desktops.at(index).toObject();
        RuntimeDesktop desktop;
        if (!requiredUuid(desktopObject, QStringLiteral("id"), path, desktop.id, error) ||
            !requiredString(desktopObject, QStringLiteral("name"), path, desktop.name, error))
        {
            return error;
        }
        if (desktopIds.contains(desktop.id))
        {
            return invalidArgument(path + QStringLiteral(".id"), QStringLiteral("Runtime desktop identifier is duplicated."));
        }
        desktopIds.insert(desktop.id);
        snapshot.desktops.push_back(desktop);
    }
    if (!desktopIds.contains(snapshot.activeDesktopId))
    {
        return invalidArgument(QStringLiteral("snapshot.active_desktop_id"),
                               QStringLiteral("Active desktop does not reference a captured runtime desktop."));
    }

    const QJsonValue windowsValue = snapshotObject.value(QStringLiteral("windows"));
    if (!windowsValue.isArray())
    {
        return structureError(QStringLiteral("snapshot.windows"), QStringLiteral("Runtime windows must be an array."));
    }

    QSet<QUuid> windowIds;
    const QJsonArray windows = windowsValue.toArray();
    for (qsizetype index = 0; index < windows.size(); ++index)
    {
        const QString path = QStringLiteral("snapshot.windows[%1]").arg(index);
        if (!windows.at(index).isObject())
        {
            return structureError(path, QStringLiteral("Runtime window entry must be an object."));
        }
        const QJsonObject windowObject = windows.at(index).toObject();
        RuntimeWindow window;
        if (!requiredUuid(windowObject, QStringLiteral("id"), path, window.id, error) ||
            !requiredString(windowObject, QStringLiteral("desktop_file_name"), path,
                            window.desktopFileName, error, true) ||
            !requiredString(windowObject, QStringLiteral("resource_class"), path,
                            window.resourceClass, error, true) ||
            !requiredBoolean(windowObject, QStringLiteral("all_desktops"), path, window.allDesktops, error) ||
            !requiredBoolean(windowObject, QStringLiteral("managed"), path, window.managed, error) ||
            !requiredBoolean(windowObject, QStringLiteral("normal_window"), path, window.normalWindow, error) ||
            !requiredBoolean(windowObject, QStringLiteral("dialog"), path, window.dialog, error))
        {
            return error;
        }
        if (windowIds.contains(window.id))
        {
            return invalidArgument(path + QStringLiteral(".id"), QStringLiteral("Runtime window identifier is duplicated."));
        }
        windowIds.insert(window.id);

        if (windowObject.contains(QStringLiteral("role")))
        {
            QString role;
            if (!requiredString(windowObject, QStringLiteral("role"), path, role, error, true))
            {
                return error;
            }
            if (!role.trimmed().isEmpty())
            {
                window.role = role;
            }
        }

        const QJsonValue desktopIdsValue = windowObject.value(QStringLiteral("desktop_ids"));
        if (!desktopIdsValue.isArray())
        {
            return structureError(path + QStringLiteral(".desktop_ids"), QStringLiteral("Desktop IDs must be an array."));
        }
        QSet<QUuid> memberships;
        const QJsonArray windowDesktopIds = desktopIdsValue.toArray();
        for (qsizetype desktopIndex = 0; desktopIndex < windowDesktopIds.size(); ++desktopIndex)
        {
            const QString membershipPath = path + QStringLiteral(".desktop_ids[%1]").arg(desktopIndex);
            if (!windowDesktopIds.at(desktopIndex).isString())
            {
                return structureError(membershipPath, QStringLiteral("Desktop identifier must be a string."));
            }
            QUuid desktopId;
            if (!parseUuid(windowDesktopIds.at(desktopIndex).toString(), membershipPath, desktopId, error))
            {
                return error;
            }
            if (!desktopIds.contains(desktopId))
            {
                return invalidArgument(membershipPath, QStringLiteral("Runtime window references an unknown desktop."));
            }
            if (memberships.contains(desktopId))
            {
                return invalidArgument(membershipPath, QStringLiteral("Runtime window contains a duplicate desktop membership."));
            }
            memberships.insert(desktopId);
            window.desktopIds.push_back(desktopId);
        }
        if (window.allDesktops && !window.desktopIds.isEmpty())
        {
            return structureError(path + QStringLiteral(".desktop_ids"),
                                  QStringLiteral("All-desktop windows must not list specific desktop IDs."));
        }
        if (!window.allDesktops && window.desktopIds.isEmpty())
        {
            return structureError(path + QStringLiteral(".desktop_ids"),
                                  QStringLiteral("Specific desktop membership must not be empty."));
        }

        QJsonObject frameObject;
        if (!requiredObject(windowObject, QStringLiteral("frame_geometry"), path, frameObject, error) ||
            !parseFrameRect(frameObject, path + QStringLiteral(".frame_geometry"), window.frameGeometry, error))
        {
            return error;
        }

        if (windowObject.contains(QStringLiteral("work_area")) && !windowObject.value(QStringLiteral("work_area")).isNull())
        {
            QJsonObject workAreaObject;
            QRect workArea;
            if (!requiredObject(windowObject, QStringLiteral("work_area"), path, workAreaObject, error) ||
                !parseRect(workAreaObject, path + QStringLiteral(".work_area"), workArea, error, true))
            {
                return error;
            }
            window.workArea = workArea;
        }

        QJsonObject stateObject;
        if (!requiredObject(windowObject, QStringLiteral("state"), path, stateObject, error) ||
            !requiredBoolean(stateObject, QStringLiteral("minimized"), path + QStringLiteral(".state"),
                             window.state.minimized, error) ||
            !parseMaximizeMode(stateObject, path + QStringLiteral(".state"), window.state.maximizeMode, error) ||
            !requiredBoolean(stateObject, QStringLiteral("fullscreen"), path + QStringLiteral(".state"),
                             window.state.fullscreen, error))
        {
            return error;
        }

        QJsonObject windowCapabilities;
        if (!requiredObject(windowObject, QStringLiteral("capabilities"), path, windowCapabilities, error) ||
            !requiredBoolean(windowCapabilities, QStringLiteral("moveable"), path + QStringLiteral(".capabilities"),
                             window.moveable, error) ||
            !requiredBoolean(windowCapabilities, QStringLiteral("resizeable"), path + QStringLiteral(".capabilities"),
                             window.resizeable, error) ||
            !requiredBoolean(windowCapabilities, QStringLiteral("maximizable"), path + QStringLiteral(".capabilities"),
                             window.maximizable, error) ||
            !requiredBoolean(windowCapabilities, QStringLiteral("full_screenable"), path + QStringLiteral(".capabilities"),
                             window.fullScreenable, error) ||
            !requiredBoolean(windowCapabilities, QStringLiteral("desktop_membership_changeable"), path + QStringLiteral(".capabilities"),
                             window.desktopMembershipChangeable, error))
        {
            return error;
        }
        snapshot.windows.push_back(window);
    }

    const QVector<profiles::ProfileIssue> validationIssues = restoration::RuntimeSnapshotValidator::validate(snapshot);
    if (!validationIssues.isEmpty())
    {
        const profiles::ProfileIssue &issue = validationIssues.first();
        return structureError(issue.path, issue.message);
    }
    return snapshot;
}

} // namespace kwm::kwin
