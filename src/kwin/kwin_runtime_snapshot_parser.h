#pragma once

#include "profiles/profile_error.h"
#include "restoration/runtime_snapshot.h"

#include <QByteArray>

namespace kwm::kwin
{

class KWinRuntimeSnapshotParser final
{
    public:
    static constexpr int ProtocolVersion = 1;

    [[nodiscard]] static profiles::ProfileResult<restoration::RuntimeSnapshot> parse(
        const QByteArray &responseJson, const QString &expectedRequestId);
};

} // namespace kwm::kwin
