#pragma once

#include "profiles/profile_repository.h"
#include "workspaces/workspace_service.h"
#include "kwin/kwin_capture_client.h"

#include <QPointer>

#include <memory>

namespace kwm::runtime
{

struct WorkspaceRuntime
{
    std::unique_ptr<workspaces::WorkspaceService> workspaceService;
    // Non-owning access to the same KWin client owned by workspaceService.
    QPointer<kwin::KWinCaptureClient> kwinClient;
};

[[nodiscard]] WorkspaceRuntime createWorkspaceRuntime(profiles::ProfileRepository repository);
[[nodiscard]] std::unique_ptr<workspaces::WorkspaceService> createWorkspaceService(
    profiles::ProfileRepository repository);

} // namespace kwm::runtime
