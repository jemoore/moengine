// What a game wants to remember, such as high scores.

#ifndef MOENGINE_RUNTIME_SAVE_DATA_H_
#define MOENGINE_RUNTIME_SAVE_DATA_H_

#include <cstddef>
#include <map>
#include <string>
#include <string_view>

#include "moengine/core/file_system.h"
#include "moengine/core/json.h"
#include "moengine/core/log.h"
#include "moengine/core/status.h"

namespace moengine {

inline constexpr size_t kMaxSaveBytes = size_t{1} << 20;

// Not thread-safe.
class SaveData {
 public:
  // Reads "save.json" from `files`, the user's directory for this game. With
  // null, everything is forgotten at the end. Both must outlive this.
  //
  // If the file is damaged, logs an error, keeps a copy as "save.damaged.json"
  // and starts empty. If it cannot be read, leaves it alone, and never writes.
  SaveData(Logger& logger, const FileSystem* files);
  ~SaveData();
  SaveData(const SaveData&) = delete;
  SaveData& operator=(const SaveData&) = delete;

  // Fails if the key is empty, if the value cannot be stored, or if everything
  // together would be larger than kMaxSaveBytes. Null deletes the key.
  Status Set(std::string_view key, Json value);
  // Null if there is none.
  const Json* Get(std::string_view key) const;
  void Delete(std::string_view key);

  // Writes the file, if anything has changed. Logs problems, and tries again
  // the next time.
  void Flush();

 private:
  struct Entry {
    Json value;
    size_t bytes = 0;  // About what it needs in the file.
  };

  Status Load();
  Status Write() const;

  Logger& logger_;
  const FileSystem* files_;  // Null if nothing is written.
  std::map<std::string, Entry, std::less<>> entries_;
  size_t bytes_ = 0;
  bool changed_ = false;
  bool reported_ = false;  // That it cannot be written.
};

}  // namespace moengine

#endif  // MOENGINE_RUNTIME_SAVE_DATA_H_
