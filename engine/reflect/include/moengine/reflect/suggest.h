// "Did you mean" hints for error messages.

#ifndef MOENGINE_REFLECT_SUGGEST_H_
#define MOENGINE_REFLECT_SUGGEST_H_

#include <span>
#include <string>
#include <string_view>

namespace moengine {

// `; did you mean "color"?` for the candidate closest to `name`, or an empty
// string if none is similar.
std::string DidYouMean(std::string_view name,
                       std::span<const std::string_view> candidates);

}  // namespace moengine

#endif  // MOENGINE_REFLECT_SUGGEST_H_
