// Reads tables with options, such as { volume = 0.5 }.

#ifndef MOENGINE_RUNTIME_SRC_SCRIPT_OPTIONS_H_
#define MOENGINE_RUNTIME_SRC_SCRIPT_OPTIONS_H_

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "moengine/core/status.h"
#include "moengine/reflect/suggest.h"
#include "moengine/script/function_registry.h"
#include "moengine/script/script_value.h"

namespace moengine {

// Call Read for each option that exists, and then Finish.
class ScriptOptions {
 public:
  explicit ScriptOptions(const std::optional<ScriptTable>& table)
      : table_(table.value_or(ScriptTable())) {}

  // Leaves `value` as it is if the option is not given.
  template <typename T>
  void Read(std::string_view name, T& value) {
    names_.push_back(name);
    const ScriptValue* const given = table_.Find(name);
    if (!given || !status_.ok()) return;
    std::optional<T> converted = ScriptType<T>::From(*given);
    if (converted) {
      value = *std::move(converted);
    } else {
      status_ =
          Status(StatusCode::kInvalidArgument,
                 std::format("option \"{}\" must be of type {}, not {}", name,
                             ScriptType<T>::Name(), TypeNameOf(*given)));
    }
  }

  // Fails for the first wrong or unknown option.
  Status Finish() const {
    if (!status_.ok()) return status_;
    for (const ScriptField& field : table_.fields) {
      if (std::ranges::find(names_, field.name) != names_.end()) continue;
      return Status(StatusCode::kInvalidArgument,
                    std::format("there is no option \"{}\"{}", field.name,
                                DidYouMean(field.name, names_)));
    }
    return OkStatus();
  }

 private:
  const ScriptTable table_;
  std::vector<std::string_view> names_;
  Status status_;
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_SRC_SCRIPT_OPTIONS_H_
