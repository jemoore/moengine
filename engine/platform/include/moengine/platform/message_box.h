// Tells the user something before there is a window, or when there is none.

#ifndef MOENGINE_PLATFORM_MESSAGE_BOX_H_
#define MOENGINE_PLATFORM_MESSAGE_BOX_H_

#include <string>

namespace moengine {

// Shows an error, and returns once the user has read it. Also prints it. Linux
// has no such function, so there it needs one of the usual helper programs.
// The text is UTF-8.
void ShowError(const std::string& title, const std::string& text);

}  // namespace moengine

#endif  // MOENGINE_PLATFORM_MESSAGE_BOX_H_
