#include "foundation/jsonFile.h"

#include "foundation/logger.h"
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

bool JsonFile::write(const std::string &diskPath, const nlohmann::json &data) {
  return writeText(diskPath, data.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + '\n');
}

bool JsonFile::writeText(const std::string &diskPath, const std::string &text) {
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path target(diskPath);
  if (target.has_parent_path())
    fs::create_directories(target.parent_path(), ec);
  const std::string tmp = diskPath + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    if (!out || !(out << text)) {
      LOG_W("[File] Cannot write %s", diskPath.c_str());
      fs::remove(tmp, ec);
      return false;
    }
    out.flush();
    if (!out) {
      LOG_W("[File] Cannot flush %s", diskPath.c_str());
      fs::remove(tmp, ec);
      return false;
    }
  }
  fs::rename(tmp, target, ec);
  if (ec) {
    LOG_W("[File] Cannot rename %s to %s: %s", tmp.c_str(), diskPath.c_str(), ec.message().c_str());
    fs::remove(tmp, ec);
    return false;
  }
  return true;
}
