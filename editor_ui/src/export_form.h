// What the dialog for exporting the game contains.

#ifndef MOENGINE_EDITOR_UI_SRC_EXPORT_FORM_H_
#define MOENGINE_EDITOR_UI_SRC_EXPORT_FORM_H_

#include <string>
#include <vector>

#include "ui_context.h"

namespace moengine {

class ExportForm {
 public:
  // Call this when the dialog opens.
  void Begin(UiContext& context);
  void Draw(UiContext& context);

 private:
  struct Platform {
    std::string name;
    bool is_available = false;
    bool is_this = false;
  };

  void Start(UiContext& context);
  void DrawResult();

  std::vector<Platform> platforms_;
  std::string platform_;  // The chosen one.
  bool tests_ = true;
  std::string certificate_;
  std::string notary_profile_;
  // How many frames until the export begins. The window does nothing while it
  // runs, so it has to say that first. 0 if nothing is to be done.
  int countdown_ = 0;
  Json result_;  // Null before the first export.
};

}  // namespace moengine

#endif  // MOENGINE_EDITOR_UI_SRC_EXPORT_FORM_H_
