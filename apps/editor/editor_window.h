// The editor as a person sees it.

#ifndef MOENGINE_APPS_EDITOR_EDITOR_WINDOW_H_
#define MOENGINE_APPS_EDITOR_EDITOR_WINDOW_H_

#include <functional>
#include <string>

#include "moengine/core/job_system.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"
#include "moengine/editor/editor.h"
#include "moengine/editor/log_history.h"

namespace moengine {

struct EditorWindowOptions {
  // All are required.
  Editor* editor = nullptr;  // Interactive, and without a project.
  const LogHistory* log = nullptr;
  Logger* logger = nullptr;
  JobSystem* jobs = nullptr;
  // Opens the first project, if there is one.
  std::function<Status()> open_project;

  std::string vulkan_library;  // See Renderer::Options.
  std::string mcp_endpoint;    // Where agents can join. See McpEndpoint.
  // For tests: closes the window after this many frames, and then fails if the
  // graphics driver has complained. 0 for never.
  int frame_limit = 0;
};

// Returns when the window is closed. The editor cannot run commands after that.
Status RunEditorWindow(const EditorWindowOptions& options);

}  // namespace moengine

#endif  // MOENGINE_APPS_EDITOR_EDITOR_WINDOW_H_
