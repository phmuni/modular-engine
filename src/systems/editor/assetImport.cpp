#include "systems/editor/assetImport.h"
#include "systems/editor/fbxToGlb.h"

#include <nlohmann/json.hpp>
#include <optional>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace fs = std::filesystem;

namespace {
// Paths come in and go out as UTF-8 (SDL's drops, the engine's asset paths); on Windows a plain std::string path would
// be read in the ANSI code page
fs::path fromUtf8(const std::string &text) { return fs::u8path(text); }
std::string toUtf8(const fs::path &path) { return path.generic_u8string(); }

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return std::tolower(c); });
  return text;
}

bool sameBytes(const fs::path &a, const fs::path &b) {
  std::error_code ec;
  if (!fs::is_regular_file(a, ec) || !fs::is_regular_file(b, ec) || fs::file_size(a, ec) != fs::file_size(b, ec))
    return false;
  std::ifstream x(a, std::ios::binary), y(b, std::ios::binary);
  return std::equal(std::istreambuf_iterator<char>(x), std::istreambuf_iterator<char>(),
                    std::istreambuf_iterator<char>(y));
}

// "%20" and the like in a glTF uri
std::string decodeUri(const std::string &uri) {
  std::string out;
  for (size_t i = 0; i < uri.size(); ++i) {
    if (uri[i] == '%' && i + 2 < uri.size() && std::isxdigit(static_cast<unsigned char>(uri[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(uri[i + 2]))) {
      out += static_cast<char>(std::stoi(uri.substr(i + 1, 2), nullptr, 16));
      i += 2;
    } else {
      out += uri[i];
    }
  }
  return out;
}

// Whether `relative` (a path a model names) stays below the folder it is read from: no root ("/x", "C:x" and "\x" on
// Windows), no "..", no NUL
bool staysBelow(const fs::path &relative) {
  if (relative.empty() || relative.has_root_name() || relative.has_root_directory())
    return false;
  if (relative.native().find(fs::path::value_type(0)) != fs::path::string_type::npos)
    return false;
  for (const fs::path &part : relative.lexically_normal())
    if (part == "..")
      return false;
  return true;
}

// Whether `path` is `folder` or inside it (both made absolute and normal first; component by component, so a name
// that starts with ".." is not taken for a way up)
bool isInside(const fs::path &path, const fs::path &folder) {
  std::error_code ec;
  const fs::path relative = fs::weakly_canonical(path, ec).lexically_relative(fs::weakly_canonical(folder, ec));
  if (relative.empty())
    return false;
  return *relative.begin() != "..";
}

bool hidden(const fs::path &path) {
  const std::string name = path.filename().u8string();
  return !name.empty() && name[0] == '.';
}

// A folder dropped whole is refused past these: a Downloads or home folder let go by mistake would copy for minutes
constexpr size_t kMaxFolderFiles = 5000;
constexpr uintmax_t kMaxFolderBytes = uintmax_t(4) << 30; // 4 GB

struct Importer {
  fs::path root; // the assets folder
  AssetImport result;

  std::string relative(const fs::path &path) const { return toUtf8(path.lexically_relative(root)); }

  void warn(const std::string &text) { result.warnings.push_back(text); }

  // Where a new file or folder called like `source` goes in `dir`: its name, or "<stem> 2<ext>" and on while that is
  // taken by something else. `same` is set when a file there already has these bytes (nothing to copy).
  fs::path freeName(const fs::path &dir, const fs::path &source, bool &same) const {
    std::error_code ec;
    same = false;
    const bool folder = fs::is_directory(source, ec);
    const std::string stem = folder ? source.filename().u8string() : source.stem().u8string();
    const std::string ext = folder ? std::string() : source.extension().u8string();
    fs::path target = dir / source.filename();
    for (int n = 2; fs::exists(target, ec); ++n) {
      if (!folder && sameBytes(source, target)) {
        same = true;
        return target;
      }
      target = dir / fromUtf8(stem + " " + std::to_string(n) + ext);
    }
    return target;
  }

  // Copies into a place that is free or holds these same bytes (never over another file: the callers pick such places)
  bool copyFile(const fs::path &from, const fs::path &to) {
    std::error_code ec;
    if (fs::exists(to, ec)) {
      if (sameBytes(from, to))
        return true;
      warn("Not copied over another file: " + toUtf8(to));
      return false;
    }
    fs::create_directories(to.parent_path(), ec);
    const fs::path tmp = fromUtf8(to.u8string() + ".tmp");
    fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
    if (!ec)
      fs::rename(tmp, to, ec);
    if (ec) {
      fs::remove(tmp, ec);
      warn("Cannot copy " + toUtf8(from) + " to " + toUtf8(to) + ": " + ec.message());
      return false;
    }
    ++result.filesCopied;
    return true;
  }

  // The files of a folder that would be copied (hidden ones and what is under hidden folders left out), or nothing
  // with a warning when it is too much
  std::optional<std::vector<fs::path>> folderFiles(const fs::path &from) {
    std::vector<fs::path> files;
    uintmax_t bytes = 0;
    std::error_code ec;
    fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
      if (hidden(it->path())) {
        if (it->is_directory(ec))
          it.disable_recursion_pending();
        continue;
      }
      if (it->is_symlink(ec)) // a link is not followed: it may lead anywhere
        continue;
      if (!it->is_regular_file(ec))
        continue;
      files.push_back(it->path());
      bytes += it->file_size(ec);
      if (files.size() > kMaxFolderFiles || bytes > kMaxFolderBytes) {
        warn("Not brought in: " + toUtf8(from) + " has more than " + std::to_string(kMaxFolderFiles) +
             " files or 4 GB; bring in the folders you need");
        return std::nullopt;
      }
    }
    if (ec)
      warn("Could not read all of " + toUtf8(from) + ": " + ec.message());
    return files;
  }

  // The files a model names beside it: a glTF's buffers and images, an OBJ's material libraries and the textures
  // those name (relative to the library's own folder), all relative to the model's folder
  std::vector<fs::path> companions(const fs::path &model) {
    std::vector<fs::path> found;
    const std::string ext = lower(model.extension().u8string());
    if (ext == ".gltf") {
      std::ifstream in(model);
      const nlohmann::json data = nlohmann::json::parse(in, nullptr, false);
      if (data.is_discarded())
        return found;
      for (const char *list : {"buffers", "images"})
        if (data.contains(list) && data[list].is_array())
          for (const auto &item : data[list])
            if (item.is_object() && item.contains("uri") && item["uri"].is_string()) {
              const std::string uri = item["uri"].get<std::string>();
              if (uri.rfind("data:", 0) != 0)
                found.push_back(fromUtf8(decodeUri(uri)));
            }
    } else if (ext == ".obj") {
      std::ifstream in(model);
      std::string line;
      std::vector<fs::path> libraries;
      while (std::getline(in, line))
        if (line.rfind("mtllib ", 0) == 0) {
          std::string name = line.substr(7);
          while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back())))
            name.pop_back();
          libraries.push_back(fromUtf8(name));
        }
      for (const fs::path &library : libraries) {
        found.push_back(library);
        if (!staysBelow(library))
          continue;
        std::ifstream mtl(model.parent_path() / library);
        while (std::getline(mtl, line)) {
          std::istringstream words(line);
          std::string key;
          words >> key;
          const std::string k = lower(key);
          if (k.rfind("map_", 0) != 0 && k != "bump" && k != "disp" && k != "norm" && k != "refl")
            continue;
          std::string last, word;
          while (words >> word) // the options (-bm 1 ...) come first: the file is the last word
            last = word;
          if (!last.empty())
            found.push_back(library.parent_path() / fromUtf8(last));
        }
      }
    }
    return found;
  }

  // A folder for a model and the files it names: `<stem>`, or `<stem> 2` and on unless every file that is there already
  // has the same bytes (so bringing the same model again copies nothing, and a changed .bin never replaces one)
  fs::path modelFolder(const fs::path &dir, const fs::path &model, const std::vector<fs::path> &files) {
    std::error_code ec;
    const std::string stem = model.stem().u8string();
    for (int n = 1;; ++n) {
      const fs::path folder = dir / fromUtf8(n == 1 ? stem : stem + " " + std::to_string(n));
      bool fits = !fs::exists(folder / model.filename(), ec) || sameBytes(model, folder / model.filename());
      for (const fs::path &file : files)
        if (fits && fs::exists(folder / file, ec) && !sameBytes(model.parent_path() / file, folder / file))
          fits = false;
      if (fits)
        return folder;
    }
  }

  // The .glb of an .fbx, in `dir`: made aside, then put there as any file is (the same one again copies nothing)
  fs::path bringFbx(const fs::path &source, const fs::path &dir) {
    std::error_code ec;
    const fs::path aside = fs::temp_directory_path(ec) / "modular-engine-fbx" /
                           std::to_string(std::hash<std::string>()(toUtf8(fs::absolute(source, ec)) + toUtf8(root)));
    fs::create_directories(aside, ec);
    const fs::path made = aside / fromUtf8(source.stem().u8string() + ".glb");
    const FbxConversion conversion = fbxToGlb(source, made);
    for (const std::string &warning : conversion.warnings)
      warn(warning);
    fs::path target;
    if (!conversion.error.empty()) {
      warn("Cannot turn " + toUtf8(source) + " into a .glb: " + conversion.error);
    } else {
      bool same = false;
      target = freeName(dir, made, same);
      if (!same && !copyFile(made, target))
        target.clear();
    }
    fs::remove(made, ec);
    fs::remove(aside, ec);
    return target;
  }

  std::string bring(const fs::path &source, const fs::path &dir) {
    std::error_code ec;
    if (!fs::exists(source, ec)) {
      warn("Not found: " + toUtf8(source));
      return {};
    }
    const bool fbx = lower(source.extension().u8string()) == ".fbx" && !fs::is_directory(source, ec);
    // Already in the project: used where it is
    if (isInside(source, root)) {
      if (fbx) {
        const fs::path made = bringFbx(source, source.parent_path());
        return made.empty() ? std::string()
                            : toUtf8(fs::weakly_canonical(made, ec).lexically_relative(fs::weakly_canonical(root, ec)));
      }
      return toUtf8(fs::weakly_canonical(source, ec).lexically_relative(fs::weakly_canonical(root, ec)));
    }

    if (fs::is_directory(source, ec)) {
      // A folder holding the project (the project itself, a parent of it) would be copied into itself
      if (isInside(root, source)) {
        warn("Not brought in: " + toUtf8(source) + " holds the project's assets folder");
        return {};
      }
      const std::optional<std::vector<fs::path>> files = folderFiles(source);
      if (!files)
        return {};
      bool same = false;
      const fs::path target = freeName(dir, source, same);
      const size_t warningsBefore = result.warnings.size();
      fs::create_directories(target, ec);
      // What is made from an .fbx goes in last: the folder's own files keep their names
      for (const bool fbxTurn : {false, true})
        for (const fs::path &file : *files) {
          const fs::path place = target / file.lexically_relative(source);
          if ((lower(file.extension().u8string()) == ".fbx") != fbxTurn)
            continue;
          if (fbxTurn)
            bringFbx(file, place.parent_path());
          else
            copyFile(file, place);
        }
      if (result.warnings.size() > warningsBefore && result.filesCopied == 0)
        return {};
      return relative(target);
    }
    if (fbx) {
      const fs::path made = bringFbx(source, dir);
      return made.empty() ? std::string() : relative(made);
    }
    const std::string ext = lower(source.extension().u8string());
    if (ext == ".gltf" || ext == ".obj") {
      // In a folder of its own with what it names, which stay where they are relative to it
      std::vector<fs::path> files;
      for (const fs::path &companion : companions(source)) {
        if (!staysBelow(companion))
          warn(source.filename().u8string() + " names " + toUtf8(companion) + ", outside its folder: copy it by hand");
        else if (!fs::is_regular_file(source.parent_path() / companion, ec))
          warn(source.filename().u8string() + " names " + toUtf8(companion) + ", which is not there");
        else
          files.push_back(companion.lexically_normal());
      }
      const fs::path folder = modelFolder(dir, source, files);
      if (!copyFile(source, folder / source.filename()))
        return {};
      for (const fs::path &file : files)
        copyFile(source.parent_path() / file, folder / file);
      return relative(folder / source.filename());
    }
    bool same = false;
    const fs::path target = freeName(dir, source, same);
    if (!same && !copyFile(source, target))
      return {};
    return relative(target);
  }
};
} // namespace

AssetImport importIntoAssets(const std::vector<std::string> &sources, const std::string &assetsRoot,
                             const std::string &folder) {
  Importer importer;
  importer.root = fromUtf8(assetsRoot);
  const fs::path dir = folder.empty() ? importer.root : importer.root / fromUtf8(folder);
  std::error_code ec;
  fs::create_directories(dir, ec);
  for (const std::string &source : sources)
    importer.result.imported.push_back(importer.bring(fromUtf8(source), dir));
  return importer.result;
}
