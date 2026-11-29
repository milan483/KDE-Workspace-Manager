#pragma once

#include "profiles/profile.h"
#include "restoration/restoration_plan.h"
#include "restoration/runtime_snapshot.h"

#include <QVector>

namespace kwm::restoration
{

class RestorationPlanner final
{
    public:
    [[nodiscard]] static RestorationPlan createPlan(const profiles::Profile &profile,
                                                    const RuntimeSnapshot &snapshot,
                                                    const QVector<DesktopMapping> &desktopMappings);
};

} // namespace kwm::restoration
