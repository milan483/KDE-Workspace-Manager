#pragma once

#include "profiles/profile.h"
#include "restoration/runtime_snapshot.h"
#include "restoration/window_match.h"

#include <QVector>


namespace kwm::restoration
{

struct ExpectedWindow
{
    QUuid applicationId;
    profiles::Window window;
};


class WindowMatcher final
{
    public:
    [[nodiscard]] static QVector<WindowMatchDecision> match(const QVector<ExpectedWindow> &expected,
                                                            const QVector<RuntimeWindow> &runtimeWindows);
};

} // namespace kwm::restoration
