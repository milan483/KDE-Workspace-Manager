#include "runtime/workspace_service_factory.h"

#include "kwin/kwin_capture_client.h"

#include <utility>

namespace kwm::runtime
{

WorkspaceRuntime createWorkspaceRuntime(profiles::ProfileRepository repository)
{
    auto *captureBackend = new kwm::kwin::KWinCaptureClient;
    auto service = std::make_unique<workspaces::WorkspaceService>(std::move(repository), captureBackend);
    return {std::move(service), captureBackend};
}

std::unique_ptr<workspaces::WorkspaceService> createWorkspaceService(profiles::ProfileRepository repository)
{
    WorkspaceRuntime runtime = createWorkspaceRuntime(std::move(repository));
    return std::move(runtime.workspaceService);
}

} // namespace kwm::runtime
