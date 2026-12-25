#pragma once
// Writing JSON files so that a crash or a full disk never leaves half of one.

#include <nlohmann/json_fwd.hpp>
#include <string>

namespace JsonFile {
// Through a temporary file that is then renamed, indented by 2; makes the folder if needed. False, with a warning, when
// it cannot be written: the file that was there stays as it was.
bool write(const std::string &diskPath, const nlohmann::json &data);
// The same for a text that is ready (JSON whose fields keep their order)
bool writeText(const std::string &diskPath, const std::string &text);
} // namespace JsonFile
