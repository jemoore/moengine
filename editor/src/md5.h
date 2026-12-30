// The MD5 checksum, for files whose publisher gives no better one. It finds
// damage, but does not protect from someone who makes a file on purpose.

#ifndef MOENGINE_EDITOR_SRC_MD5_H_
#define MOENGINE_EDITOR_SRC_MD5_H_

#include <string>
#include <string_view>

namespace moengine {

// As 32 lower-case hexadecimal digits.
std::string Md5(std::string_view data);

}  // namespace moengine

#endif  // MOENGINE_EDITOR_SRC_MD5_H_
