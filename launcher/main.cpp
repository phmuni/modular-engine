// The project launcher: creates game projects from the engine's templates (in Lua, or with C++ too), adds C++ to one in
// Lua, builds and plays them, exports them to a folder (an .app bundle on macOS) to give to players, and opens them in
// VS Code or the file browser. In a window, or from a terminal: --create, --add-cpp, --export and --update.
//
// It lives in the engine's bin/launcher; the engine (a checkout, or the prebuilt package of tools/package_engine.py,
// which has the templates and the Lua runner but no sources) is two folders up. The project list is kept in the
// user's preferences folder.

#include "editor/imguiRenderer.h"
#include "editor/keepStyle.h"
#include "foundation/engineName.h"
#include "foundation/logger.h"
#include "gpu/gpu.h"
#include "systems/app/windowSystem.h"
#include <SDL3/SDL.h>
#include <imgui/imgui.h>
#include <imgui/imgui_impl_sdl3.h>
#include <imgui/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define popen _popen
#define pclose _pclose
#endif

namespace {

// A project is written in Lua; one with C++ too has a CMakeLists.txt that builds its src/ (see readProject)
enum class ProjectType { Lua, Cpp };
const char *typeName(ProjectType type) { return type == ProjectType::Lua ? "Lua" : "C++ + Lua"; }

#ifdef _WIN32
const char *kExeSuffix = ".exe";
#else
const char *kExeSuffix = "";
#endif

struct Project {
  std::string name;
  fs::path path;
  ProjectType type = ProjectType::Lua;
  fs::path executable() const { return path / "bin" / (name + kExeSuffix); }
  bool compiled() const { return type != ProjectType::Lua; }
};

std::string quoted(const fs::path &path) { return "\"" + path.string() + "\""; }

// --- The build tools -------------------------------------------------------------------------------------------------

// CMake and a compiler, which only C++ projects need. A program started from the macOS Finder does not get the shell's
// PATH (just /usr/bin:/bin:/usr/sbin:/sbin), so cmake from Homebrew or CMake.app would not be found by name: it is
// looked for in the usual places and run by its full path.
struct Toolchain {
  fs::path cmake; // empty when not found

  static Toolchain locate() {
    std::vector<fs::path> folders;
    if (const char *path = std::getenv("PATH")) {
#ifdef _WIN32
      const char separator = ';';
#else
      const char separator = ':';
#endif
      std::stringstream stream(path);
      std::string folder;
      while (std::getline(stream, folder, separator))
        if (!folder.empty())
          folders.push_back(folder);
    }
    for (const fs::path &folder : commonFolders())
      folders.push_back(folder);
    for (const fs::path &folder : folders) {
      std::error_code error;
      const fs::path candidate = folder / (std::string("cmake") + kExeSuffix);
      if (fs::is_regular_file(candidate, error))
        return {candidate};
    }
    return {};
  }

  static std::vector<fs::path> commonFolders() {
#if defined(__APPLE__)
    return {"/opt/homebrew/bin", "/usr/local/bin", "/Applications/CMake.app/Contents/bin"};
#elif defined(_WIN32)
    return {"C:\\Program Files\\CMake\\bin", "C:\\Program Files (x86)\\CMake\\bin"};
#else
    return {"/usr/local/bin", "/usr/bin", "/snap/bin"};
#endif
  }

  // A cmake command line. CMake runs git, ninja and the compiler by name, so the child's PATH starts with cmake's own
  // folder and, on macOS, Homebrew's.
  std::string command(const std::string &arguments) const {
    std::string folders = cmake.parent_path().string();
#ifdef __APPLE__
    for (const char *homebrew : {"/opt/homebrew/bin", "/usr/local/bin"})
      if (folders != homebrew)
        folders += std::string(":") + homebrew;
#endif
#ifdef _WIN32
    return "set \"PATH=" + folders + ";%PATH%\" && " + quoted(cmake) + " " + arguments;
#else
    return "PATH=\"" + folders + ":$PATH\" " + quoted(cmake) + " " + arguments;
#endif
  }

  // What `problem` looked for and found: only macOS says where a compiler is without running CMake
  static const char *found() {
#ifdef __APPLE__
    return "CMake and a compiler found";
#else
    return "CMake found (it looks for the compiler when it builds)";
#endif
  }

  // Empty when C++ projects can be built; otherwise what is missing and what to install
  std::string problem() const {
    std::string text;
#ifdef __APPLE__
    // Without the command line tools there is no compiler, and no git for downloading the dependencies
    if (std::system("xcode-select -p > /dev/null 2>&1") != 0)
      text += "No compiler found. In a terminal, run: xcode-select --install (it installs the compiler and git).\n";
    if (cmake.empty())
      text += "CMake not found. Install it with Homebrew (brew install cmake) or from cmake.org, then try again.\n";
#elif defined(_WIN32)
    if (cmake.empty())
      text += "CMake not found. Install CMake (cmake.org) and Visual Studio Build Tools with the C++ workload, then "
              "try again.\n";
#else
    if (cmake.empty())
      text += "CMake not found. Install a C++ compiler, git and cmake with your package manager (for example: "
              "sudo apt install build-essential git cmake), then try again.\n";
#endif
    return text;
  }
};

// Without throwing, as the list may hold a folder on a drive that is not there or that cannot be read
bool isThere(const fs::path &path) {
  std::error_code error;
  return fs::exists(path, error);
}
bool isProject(const fs::path &folder) { return isThere(folder / "project.json"); }

// Whether a program or a folder can have this name: what an export makes, and replaces, is named so
bool isFileName(const std::string &name) {
  return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:*?\"<>|") == std::string::npos;
}

// The project in a folder: its name is project.json's (the folder's when that cannot be read or name a file, as
// keep_add_project in the engine's CMakeLists.txt has it too), and CMakeLists.txt is what one with C++ has and one in
// Lua alone does not. Nothing else keeps the kind, so nothing can disagree with it.
Project readProject(const fs::path &folder) {
  Project project{folder.filename().string(), folder,
                  isThere(folder / "CMakeLists.txt") ? ProjectType::Cpp : ProjectType::Lua};
  try {
    std::ifstream file(folder / "project.json");
    const std::string name = nlohmann::json::parse(file).value("name", project.name);
    if (isFileName(name))
      project.name = name;
  } catch (const std::exception &) {
  }
  return project;
}

// A new project's name is a C++ class's too
bool validName(const std::string &name) { return std::regex_match(name, std::regex("[A-Za-z_][A-Za-z0-9_]*")); }

// Starts a program without waiting for it
void launch(const std::string &command) {
#ifdef _WIN32
  // Not with std::system("start ..."): a game in development is a console program, for its log in a terminal, and
  // Windows opens a console window for one started that way. Here the console it gets has no window. Through cmd for
  // what is not an .exe (VS Code's `code` is a script).
  std::string line = "cmd.exe /S /C \"" + command + "\"";
  STARTUPINFOA startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  const bool failed = !CreateProcessA(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                                      &startup, &process);
  if (!failed) {
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
  }
#else
  const bool failed = std::system((command + " > /dev/null 2>&1 &").c_str()) != 0;
#endif
  if (failed)
    LOG_W("[Launcher] Could not start: %s", command.c_str());
}

void openFolder(const fs::path &path) {
#ifdef _WIN32
  launch("explorer " + quoted(path));
#elif defined(__APPLE__)
  launch("open " + quoted(path));
#else
  launch("xdg-open " + quoted(path));
#endif
}

void openInCode(const fs::path &path) {
#ifdef __APPLE__
  // `code` is only on the PATH when VS Code installed its shell command; the app itself always opens
  if (std::system(("code " + quoted(path) + " > /dev/null 2>&1").c_str()) != 0)
    launch("open -a \"Visual Studio Code\" " + quoted(path));
#else
  launch("code " + quoted(path));
#endif
}

// --- Background tasks: one command at a time, its output into the log ----------------------------------------------

class Tasks {
public:
  ~Tasks() {
    if (m_thread.joinable())
      m_thread.join();
  }

  bool busy() const { return m_busy; }

  // Runs the commands in order (each through the shell), stopping at the first that fails; then `done` with whether
  // they all worked (on the main thread, in poll())
  void run(std::string title, std::vector<std::string> commands, std::function<void(bool)> done) {
    if (m_busy)
      return;
    if (m_thread.joinable())
      m_thread.join();
    m_busy = true;
    append("\n== " + title + "\n");
    m_thread = std::thread([this, commands = std::move(commands), done = std::move(done)] {
      bool ok = true;
      for (const std::string &command : commands) {
        append("$ " + command + "\n");
        FILE *pipe = popen((command + " 2>&1").c_str(), "r");
        if (!pipe) {
          append("could not start it\n");
          ok = false;
          break;
        }
        char line[1024];
        while (fgets(line, sizeof(line), pipe))
          append(line);
        if (pclose(pipe) != 0) {
          ok = false;
          break;
        }
      }
      append(ok ? "== done\n" : "== failed\n");
      std::lock_guard<std::mutex> lock(m_mutex);
      m_finished = [done, ok] { done(ok); };
    });
  }

  // On the main thread, every frame: hands over a finished task's continuation
  void poll() {
    std::function<void()> finished;
    {
      std::lock_guard<std::mutex> lock(m_mutex);
      finished.swap(m_finished);
    }
    if (finished) {
      m_busy = false;
      finished();
    }
  }

  void append(const std::string &text) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_log += text;
    if (m_log.size() > 200000)
      m_log.erase(0, m_log.size() - 150000);
    m_logChanged = true;
  }

  std::string log(bool &changed) {
    std::lock_guard<std::mutex> lock(m_mutex);
    changed = m_logChanged;
    m_logChanged = false;
    return m_log;
  }

private:
  std::thread m_thread;
  std::atomic<bool> m_busy{false};
  std::mutex m_mutex;
  std::string m_log;
  bool m_logChanged = false;
  std::function<void()> m_finished;
};

// What a build is asked for: Visual Studio's build folders hold every configuration and make a Debug one when not told,
// which runs the engine many times slower. Elsewhere the folder has its own, and this changes nothing.
const char *const kRelease = " --config Release";

// How many files to compile at once. Never a bare -j: with Makefiles it means no limit, and a compiler per source file
// (over a hundred, of 100 MB and more each) takes all the memory and freezes the computer.
std::string parallelJobs() {
  const unsigned cores = std::thread::hardware_concurrency();
  return " -j " + std::to_string(cores > 2 ? std::min(cores - 2, 8u) : 1u);
}

// --- Creating projects (the window and --create share it) ---------------------------------------------------------

enum class ExampleGame { Dodge, Aliens, Knight };

struct ProjectFiles {
  fs::path engineDir;

  fs::path runner() const { return engineDir / "bin" / "runner" / (std::string("runner") + kExeSuffix); }
  // The runner an exported Lua game gets: without the developer's tools, whatever its project.json says
  fs::path playerRunner() const {
    return engineDir / "bin" / "runner-player" / (std::string("runner-player") + kExeSuffix);
  }

  fs::path templates() const { return engineDir / "templates"; }

  // The packaged engine has no sources: its runner is already built, and cannot be
  bool hasSources() const { return fs::exists(engineDir / "CMakeLists.txt"); }

  std::vector<std::string> buildRunnerCommands(const Toolchain &toolchain) const {
    const fs::path build = engineDir / "build";
    return {toolchain.command("-S " + quoted(engineDir) + " -B " + quoted(build)),
            toolchain.command("--build " + quoted(build) + " --target runner" + kRelease + parallelJobs())};
  }
  std::vector<std::string> buildPlayerRunnerCommands(const Toolchain &toolchain) const {
    const fs::path build = engineDir / "build";
    return {toolchain.command("-S " + quoted(engineDir) + " -B " + quoted(build)),
            toolchain.command("--build " + quoted(build) + " --target runner-player" + kRelease + parallelJobs())};
  }

  // A new project's files. Every project is the Lua one: the example game's files (templates/lua, or an example of
  // examples/assets), or an empty project's (the ones templates/empty/keep.txt lists, with templates/empty/lua over
  // them), and what all of them get: the Lua API definitions and editor settings (templates/common/lua) and the AI
  // assistants' settings that reach the open editor (templates/common/all). One with C++ has that side over it
  // (templates/cpp), the same that addCpp gives a project later; one without has the runner in bin/. Throws on failure.
  void create(const Project &project, bool empty = false, ExampleGame example = ExampleGame::Dodge) const {
    if (empty) {
      copyTemplate("lua", project.path, readKeepList());
      copyTemplate("empty/lua", project.path);
    } else if (example == ExampleGame::Dodge) {
      copyTemplate("lua", project.path);
      for (const char *sound : {"sounds/explosion.wav", "sounds/player_hit.wav"})
        copyAsset(sound, project.path / "assets");
    } else {
      copyExampleGame(project, example);
    }
    copyTemplate("common/lua", project.path);
    copyTemplate("common/all", project.path);
    assignMcpPort(project.path);
    if (project.compiled()) {
      if (!empty && example == ExampleGame::Dodge) {
        copyTemplate("cpp", project.path);
      } else {
        copyTemplate("cpp", project.path, {".gitignore", "AGENTS.md", "CMakeLists.txt"});
        copyTemplate("empty/cpp", project.path, empty ? std::vector<std::string>{} : std::vector<std::string>{"src"});
      }
    }
    for (const auto &entry : fs::recursive_directory_iterator(project.path))
      if (entry.is_regular_file())
        fillPlaceholders(entry.path(), project.name);
    if (!project.compiled())
      installRunner(project);
  }

  // --- C++ for a project that has none ---

  // Why C++ cannot be added to it; empty when it can
  static std::string cppObstacle(const Project &project) {
    if (isThere(project.path / "CMakeLists.txt"))
      return project.name + " has C++ already (a CMakeLists.txt)";
    if (!validName(project.name))
      return "The name in project.json names a C++ class: letters, digits and _ only, not \"" + project.name + "\"";
    if (isThere(project.path / "src"))
      return (project.path / "src").string() + " is in the way: C++ code goes there";
    return "";
  }

  // The C++ side of an empty project, into one written in Lua, whose scripts, scenes, assets and project.json stay as
  // they are. Returns what is left for the developer to do, if anything. Throws on failure.
  std::string addCpp(Project &project) const {
    if (const std::string obstacle = cppObstacle(project); !obstacle.empty())
      throw std::runtime_error(obstacle);
    const fs::path agents = project.path / "AGENTS.md", ignore = project.path / ".gitignore";
    const std::optional<std::string> oldAgents = textIfThere(agents), oldIgnore = textIfThere(ignore);
    std::string note;
    try {
      // The instructions for AI assistants say how the game is built: the new ones, unless these are the developer's
      if (!oldAgents || withoutReturns(*oldAgents) ==
                            withoutReturns(filled(readText(templates() / "lua" / "AGENTS.md"), project.name))) {
        copyTemplate("cpp", project.path, {"AGENTS.md"});
        fillPlaceholders(agents, project.name);
      } else {
        note = "AGENTS.md is not the one this engine makes, so it was kept: it may still say that nothing is compiled. "
               "The one for C++ is " +
               (templates() / "cpp" / "AGENTS.md").string() + "\n";
      }

      std::string ignored = oldIgnore.value_or("");
      std::istringstream wanted(withoutReturns(readText(templates() / "cpp" / ".gitignore")));
      for (std::string line; std::getline(wanted, line);)
        if (("\n" + withoutReturns(ignored) + "\n").find("\n" + line + "\n") == std::string::npos)
          ignored += (ignored.empty() || ignored.back() == '\n' ? "" : "\n") + line + "\n";
      writeText(ignore, ignored);

      copyTemplate("empty/cpp", project.path, {"src"});
      for (const auto &entry : fs::recursive_directory_iterator(project.path / "src"))
        if (entry.is_regular_file())
          fillPlaceholders(entry.path(), project.name);
      copyTemplate("cpp", project.path, {"CMakeLists.txt"});
      fillPlaceholders(project.path / "CMakeLists.txt", project.name);

      // The build puts the game where the runner is. Windows does not let go of a program that is running.
      std::error_code busy;
      fs::remove(project.executable(), busy);
      if (busy)
        throw std::runtime_error(project.executable().string() + " is in use: close the game and try again");
    } catch (const std::exception &) {
      // The Lua project it was: src/ and CMakeLists.txt were not there (cppObstacle)
      std::error_code ignoredError;
      fs::remove_all(project.path / "src", ignoredError);
      fs::remove(project.path / "CMakeLists.txt", ignoredError);
      putBack(agents, oldAgents);
      putBack(ignore, oldIgnore);
      throw;
    }
    project.type = ProjectType::Cpp;
    return note;
  }

  // A file or folder of examples/assets, at the same path in `assets`
  void copyAsset(const std::string &name, const fs::path &assets) const {
    const fs::path source = engineDir / "examples" / "assets" / name;
    if (!fs::exists(source))
      throw std::runtime_error("missing example asset: " + source.string());
    if (fs::is_regular_file(source)) {
      fs::create_directories((assets / name).parent_path());
      fs::copy_file(source, assets / name, fs::copy_options::overwrite_existing);
      return;
    }
    for (const auto &entry : fs::recursive_directory_iterator(source)) {
      if (!entry.is_regular_file() || entry.path().filename() == ".DS_Store")
        continue;
      const fs::path target = assets / name / fs::relative(entry.path(), source);
      fs::create_directories(target.parent_path());
      fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing);
    }
  }

  // A game of examples/assets/games, with the models and sounds it uses, under its own paths
  void copyExampleGame(const Project &project, ExampleGame example) const {
    copyTemplate("lua", project.path, {".gitignore", "AGENTS.md", "CLAUDE.md"});
    std::vector<std::string> assets;
    if (example == ExampleGame::Aliens) {
      assets = {"games/aliens", "models/alien", "models/spaceship", "textures/skybox/space.png"};
      for (const char *sound : {"laser", "enemy_shot", "explosion", "player_hit", "music", "ui_click", "ui_hover"})
        assets.push_back(std::string("sounds/") + sound + ".wav");
    } else {
      assets = {"games/knight", "models/knight"};
    }
    for (const std::string &asset : assets)
      copyAsset(asset, project.path / "assets");
    // Its project.json is the project's, under the new name
    const fs::path file = project.path / "assets" / assets.front() / "project.json";
    nlohmann::ordered_json json = nlohmann::ordered_json::parse(readText(file));
    json["name"] = project.name;
    writeText(project.path / "project.json", json.dump(2) + "\n");
    fs::remove(file);
  }

  // The paths templates/empty/keep.txt lists (one per line; # starts a comment)
  std::vector<std::string> readKeepList() const {
    const fs::path path = templates() / "empty" / "keep.txt";
    std::ifstream file(path);
    if (!file)
      throw std::runtime_error("no empty-project list at " + path.string());
    std::vector<std::string> keep;
    for (std::string line; std::getline(file, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
        line.pop_back();
      if (!line.empty() && line[0] != '#')
        keep.push_back(line);
    }
    return keep;
  }

  // The files of templates/<name> into `into`; with `only`, just those paths (a folder's name takes what is in it)
  void copyTemplate(const std::string &name, const fs::path &into, const std::vector<std::string> &only = {}) const {
    const fs::path source = templates() / name;
    if (!fs::exists(source))
      throw std::runtime_error("no template at " + source.string());
    const auto wanted = [&only](const fs::path &relative) {
      const std::string path = relative.generic_string();
      for (const std::string &entry : only)
        if (path == entry || path.rfind(entry + "/", 0) == 0)
          return true;
      return false;
    };
    for (const auto &entry : fs::recursive_directory_iterator(source)) {
      const fs::path relative = fs::relative(entry.path(), source);
      const std::string first = relative.begin()->string();
      if (first == "build" || first == "bin" || entry.path().filename() == ".DS_Store")
        continue;
      const fs::path target = into / relative;
      if (entry.is_directory()) {
        if (only.empty())
          fs::create_directories(target);
      } else if (only.empty() || wanted(relative)) {
        fs::create_directories(target.parent_path());
        fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing);
      }
    }
  }

  static std::string readText(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in)
      throw std::runtime_error("cannot read " + file.string());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }

  static std::optional<std::string> textIfThere(const fs::path &file) {
    return isThere(file) ? std::optional<std::string>(readText(file)) : std::nullopt;
  }

  // A file as textIfThere found it; one that cannot be written was not changed either
  static void putBack(const fs::path &file, const std::optional<std::string> &text) {
    std::error_code error;
    if (!text)
      fs::remove(file, error);
    else
      std::ofstream(file, std::ios::binary) << *text;
  }

  static std::string withoutReturns(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
  }

  static void writeText(const fs::path &file, const std::string &text) {
    std::ofstream out(file, std::ios::binary);
    out << text;
    if (!out.flush())
      throw std::runtime_error("cannot write " + file.string());
  }

  // A template's text for a project
  std::string filled(std::string text, const std::string &name) const {
    replaceAll(text, "MyGame", name);
    // With no engine sources here (the package), an empty directory makes the project download the engine
    replaceAll(text, "@ENGINE_DIR@", hasSources() ? engineDir.generic_string() : "");
    return text;
  }

  // The same, in a file copied from a template (one that is not text is left alone)
  void fillPlaceholders(const fs::path &file, const std::string &name) const {
    const std::vector<std::string> textFiles = {".txt", ".cpp", ".h", ".md", ".json", ".lua", ".rml", ".rcss"};
    if (std::find(textFiles.begin(), textFiles.end(), file.extension().string()) == textFiles.end())
      return;
    const std::string text = readText(file);
    if (const std::string result = filled(text, name); result != text)
      writeText(file, result);
  }

  // The project's own port for the editor's MCP server, written into the AI assistants' settings
  // (templates/common/all), which the engine reads back (McpService::projectPort): two editors open at once never
  // answer for each other's project. Below the ranges systems hand out for outgoing connections (32768 and up).
  static void assignMcpPort(const fs::path &folder) {
    std::random_device device;
    const std::string port = std::to_string(21000 + static_cast<int>(device() % 9000));
    for (const char *name : {".mcp.json", ".vscode/mcp.json", ".cursor/mcp.json"}) {
      const fs::path file = folder / name;
      std::ifstream in(file, std::ios::binary);
      if (!in)
        continue;
      std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      in.close();
      const std::string from = "127.0.0.1:47621";
      for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at))
        text.replace(at, from.size(), "127.0.0.1:" + port);
      std::ofstream(file, std::ios::binary) << text;
    }
  }

  static void replaceAll(std::string &text, const std::string &from, const std::string &to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
      text.replace(at, from.size(), to);
  }

  // --- Updating a project made with an older engine ---
  // The engine's part of it, and nothing else: the program and its libraries, engine-assets, the Lua API's definitions
  // (types/). What the game is made of (assets/, src/, project.json, the README, the instructions for AI assistants)
  // stays as it is; settings that newer projects have are added when they are missing.
  //
  // prepareUpdate, then updateCommands (one after the other), then finishUpdate. The first and the last throw on
  // failure.

  // A C++ project is built with the engine its CMakeLists.txt points at: this one from now on. The packaged engine has
  // no sources to point at, so the project keeps the one it has (GitHub's newest, when it downloads it).
  void prepareUpdate(const Project &project) const {
    if (!project.compiled() || !hasSources())
      return;
    const fs::path file = project.path / "CMakeLists.txt";
    const std::string text = readText(file);
    const std::regex line("set\\(\\s*KEEP_DIR\\s+\"[^\"]*\"");
    std::smatch match;
    if (!std::regex_search(text, match, line))
      throw std::runtime_error(file.string() + " has no set(KEEP_DIR \"...\") line saying where the engine is");
    const std::string updated =
        match.prefix().str() + "set(KEEP_DIR \"" + engineDir.generic_string() + "\"" + match.suffix().str();
    if (updated != text)
      writeText(file, updated);
  }

  // Lua: the runner, from the sources when there are any and a compiler; the one already built otherwise. C++: the
  // game.
  std::vector<std::string> updateCommands(const Project &project, const Toolchain &toolchain) const {
    if (!project.compiled())
      return hasSources() && toolchain.problem().empty() ? buildRunnerCommands(toolchain) : std::vector<std::string>{};
    const fs::path build = project.path / "build";
    // The build folder remembers where the engine was, over what CMakeLists.txt says
    const std::string engine = hasSources() ? " -DKEEP_DIR=\"" + engineDir.generic_string() + "\"" : "";
    return {toolchain.command("-S " + quoted(project.path) + " -B " + quoted(build) + engine),
            toolchain.command("--build " + quoted(build) + kRelease + parallelJobs())};
  }

  // What to say of an update that could not have the newest runner; empty when it has
  std::string updateWarning(const Project &project, const Toolchain &toolchain) const {
    if (project.compiled() || !hasSources() || toolchain.problem().empty())
      return "";
    return "Without CMake and a compiler the runner could not be built again: the one already built was used, which may "
           "be older than the engine's sources\n";
  }

  void finishUpdate(const Project &project) const {
    if (!project.compiled()) {
      if (!fs::exists(runner()))
        throw std::runtime_error("this engine has no Lua runner (" + runner().string() + ")");
      installRunner(project);
    }
    copyTemplate("common/lua", project.path, {"types"});
    for (const char *name : {".luarc.json", ".vscode/extensions.json"})
      if (!fs::exists(project.path / name))
        copyTemplate("common/lua", project.path, {name});
    // All of them or none: they share the project's port
    const std::vector<std::string> assistants = {".mcp.json", ".vscode/mcp.json", ".cursor/mcp.json"};
    if (std::none_of(assistants.begin(), assistants.end(),
                     [&](const std::string &name) { return fs::exists(project.path / name); })) {
      copyTemplate("common/all", project.path);
      assignMcpPort(project.path);
    }
  }

  void installRunner(const Project &project) const {
    const fs::path bin = project.path / "bin";
    fs::create_directories(bin);
    // What a running game holds goes first, the libraries and then the program: Windows does not let go of them, and
    // then nothing was changed yet
    std::vector<fs::path> held;
    for (const auto &entry : fs::directory_iterator(runner().parent_path()))
      if (entry.is_regular_file() && entry.path() != runner())
        held.push_back(bin / entry.path().filename());
    held.push_back(project.executable());
    for (const fs::path &file : held) {
      std::error_code busy;
      fs::remove(file, busy);
      if (busy)
        throw std::runtime_error(file.string() + " is in use: close the game and try again");
    }
    for (const auto &entry : fs::recursive_directory_iterator(runner().parent_path())) {
      const fs::path relative = fs::relative(entry.path(), runner().parent_path());
      if (relative.begin()->string() == "cache" || entry.path().filename() == ".DS_Store")
        continue;
      const fs::path target = bin / relative;
      if (entry.is_directory()) {
        fs::create_directories(target);
      } else {
        fs::remove(target); // a new file, not new contents: macOS stops a program whose signed library changed under it
        fs::copy_file(entry.path(), target);
      }
    }
    fs::rename(bin / runner().filename(), project.executable());
    fs::permissions(project.executable(), fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                              fs::perms::others_read | fs::perms::others_exec);
  }
};

// --- Exporting: the files a player needs, and nothing else -----------------------------------------------------------
// An exported game is for players: built without the developer's tools (the editor, the engine's keys, the command line
// options, the log; see src/foundation/developerTools.h) or the names and paths of its source, and on Windows with no
// console window.

struct Exporter {
  static fs::path releaseDir(const Project &project) { return project.path / "build-release"; }

  // What an export makes in outputDir, and replaces: <name>.app on macOS, a <name> folder elsewhere
  static fs::path resultIn(const Project &project, const fs::path &outputDir) {
#ifdef __APPLE__
    return outputDir / (project.name + ".app");
#else
    return outputDir / project.name;
#endif
  }

  // Why the project cannot be exported there, "" when it can: the export replaces a folder, which must be neither the
  // project (~/Games/Dodge exported to ~/Games, outside macOS), nor in the assets it copies, nor any but an earlier
  // export
  static std::string obstacle(const Project &project, const fs::path &outputDir) {
    std::error_code error;
    const fs::path result = fs::weakly_canonical(resultIn(project, outputDir), error);
    const fs::path source = fs::weakly_canonical(project.path, error);
    auto holds = [](const fs::path &folder, const fs::path &path) {
      return std::mismatch(folder.begin(), folder.end(), path.begin(), path.end()).first == folder.end();
    };
    if (error || holds(result, source) || holds(source / "assets", result))
      return "Exporting to " + outputDir.string() + " would write over the project: choose another folder";
    if (!isThere(result) || (fs::is_directory(result, error) && fs::is_empty(result, error)))
      return "";
#ifdef __APPLE__
    const fs::path file = result / "Contents" / "project.json";
#else
    const fs::path file = result / "project.json";
#endif
    std::ifstream stream(file);
    const nlohmann::json json = nlohmann::json::parse(stream, nullptr, false);
    const auto tools = json.is_object() ? json.find("developerTools") : json.end();
    if (json.is_object() && tools != json.end() && *tools == false && !isThere(result / "src"))
      return "";
    return result.string() + " is there and is not a game exported before: move it, or choose another folder";
  }

  // A C++ project is built in Release in its own build folder and its own output folder, so the build/ and bin/ the
  // developer plays from stay as they are; a Lua project has nothing to build, but in a checkout the engine's player
  // runner is brought up to date
  static std::vector<std::string> buildCommands(const Project &project, const Toolchain &toolchain,
                                                const ProjectFiles &files) {
    if (!project.compiled())
      return files.hasSources() && toolchain.problem().empty() ? files.buildPlayerRunnerCommands(toolchain)
                                                               : std::vector<std::string>{};
    // Its bin/ is made again, so nothing of an earlier build is exported (the program under the game's old name)
    const fs::path build = releaseDir(project);
    return {toolchain.command("-E rm -rf " + quoted(build / "bin")),
            toolchain.command("-S " + quoted(project.path) + " -B " + quoted(build) +
                              " -DCMAKE_BUILD_TYPE=Release -DKEEP_DEVELOPER_TOOLS=OFF" +
                              " -DKEEP_GAME_OUTPUT_DIR=" + quoted(build / "bin")),
            toolchain.command("--build " + quoted(build) + kRelease + parallelJobs())};
  }

  // The game from the built program, SDL, the engine's assets and the project's assets into outputDir; returns what
  // was made: <name>.app on macOS, a <name> folder elsewhere. A Lua project takes the engine's `playerRunner` (its
  // folder), never the one in its own bin/, which has the developer's tools. Throws on failure.
  static fs::path assemble(const Project &project, const fs::path &outputDir, const fs::path &playerRunner) {
    const fs::path builtProgram =
        project.compiled() ? releaseDir(project) / "bin" / (project.name + kExeSuffix) : playerRunner;
    const fs::path built = builtProgram.parent_path();
    if (!fs::exists(builtProgram))
      throw std::runtime_error(builtProgram.string() + " is not there (build " +
                               (project.compiled() ? "it" : "the engine's runner-player target") + " first)");
    if (!fs::exists(project.path / "assets"))
      throw std::runtime_error(project.path.string() + " has no assets folder");
    if (!isProject(project.path))
      throw std::runtime_error(project.path.string() + " has no project.json");
    if (const std::string problem = obstacle(project, outputDir); !problem.empty())
      throw std::runtime_error(problem);

    // The program looks for ../assets and ../project.json from its base folder, which is its own folder, except in a
    // macOS app bundle, where SDL makes it Contents/Resources: there engine-assets and Vulkan (vulkan/) go with it,
    // and the program and SDL's library stay in Contents/MacOS
    const fs::path result = resultIn(project, outputDir);
#ifdef __APPLE__
    const fs::path root = result / "Contents";
    const fs::path program = root / "MacOS";
    const fs::path baseFolder = root / "Resources";
#else
    const fs::path root = result;
    const fs::path program = root / "bin";
    const fs::path baseFolder = program;
#endif
    std::error_code error;
    fs::remove_all(result, error);
    fs::create_directories(program);

    copyTree(built, program, [](const fs::path &relative) {
      // What a run leaves behind: the texture and mesh caches, saved settings, screenshots, logs
      const std::string extension = relative.extension().string();
      return relative.begin()->string() == "cache" || extension == ".ini" || extension == ".bmp" ||
             extension == ".log" || extension == ".pdb" || extension == ".ilk" || extension == ".lib" ||
             extension == ".exp";
    });
    const fs::path exported = program / (project.name + kExeSuffix);
    if (!project.compiled())
      fs::rename(program / playerRunner.filename(), exported);
#ifdef _WIN32
    if (!makeWindowProgram(exported))
      std::fprintf(stderr, "launcher: %s still opens a console window (its header could not be changed)\n",
                   exported.string().c_str());
#endif
    if (baseFolder != program) {
      fs::create_directories(baseFolder);
      for (const char *folder : {"engine-assets", "vulkan"})
        fs::rename(program / folder, baseFolder / folder);
    }
    copyTree(project.path / "assets", root / "assets", [](const fs::path &) { return false; });
    writeProjectForPlayers(project.name, project.path / "project.json", root / "project.json");
#ifdef __APPLE__
    writeInfoPlist(project, root / "Info.plist");
    // The game's own icon (assets/brand/icon.icns), or the engine's
    for (const fs::path &icon : {root / "assets/brand/icon.icns", baseFolder / "engine-assets/brand/icon.icns"})
      if (fs::exists(icon)) {
        fs::copy_file(icon, baseFolder / "icon.icns", fs::copy_options::overwrite_existing);
        break;
      }
    // The programs are signed ad hoc by the linker; signing the bundle too lets macOS treat it as one app. Optional.
    std::system(("codesign --force --deep --sign - " + quoted(result) + " > /dev/null 2>&1").c_str());
#endif
    return result;
  }

  static void copyTree(const fs::path &from, const fs::path &to, const std::function<bool(const fs::path &)> &skip) {
    fs::create_directories(to);
    for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it) {
      const fs::path relative = fs::relative(it->path(), from);
      // Hidden files are of the system and of tools (.DS_Store, .git, .vscode), and a .tmp is a write cut short
      if (it->path().filename().string()[0] == '.' || it->path().extension() == ".tmp" || skip(relative)) {
        if (it->is_directory() && !it->is_symlink())
          it.disable_recursion_pending();
        continue;
      }
      const fs::path target = to / relative;
      if (it->is_symlink())
        fs::copy_symlink(it->path(), target);
      else if (it->is_directory())
        fs::create_directories(target);
      else
        fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing);
    }
  }

  // project.json with "developerTools": false, and the name the export has: the folder's when the file's cannot name
  // one, as the saves go in a folder of that name too
  static void writeProjectForPlayers(const std::string &name, const fs::path &from, const fs::path &to) {
    nlohmann::json json;
    try {
      std::ifstream file(from);
      json = nlohmann::json::parse(file);
    } catch (const std::exception &exception) {
      throw std::runtime_error(from.string() + " is not valid JSON: " + exception.what());
    }
    if (!json.is_object())
      throw std::runtime_error(from.string() + " is not a JSON object");
    json["developerTools"] = false;
    json["name"] = name;
    std::ofstream(to) << json.dump(2) << "\n";
  }

  // A Windows program made a window program, so no console window opens with it (what "editbin /SUBSYSTEM:WINDOWS"
  // does): the Subsystem field of its PE header, 2 instead of 3. Its main() still runs, from the same entry point.
  // False when it is not a Windows console program (a macOS or Linux one is left as it is).
  static bool makeWindowProgram(const fs::path &path) {
    std::error_code error;
    fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, error);
    std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
    char header[64];
    if (!file || !file.read(header, sizeof(header)) || header[0] != 'M' || header[1] != 'Z')
      return false;
    uint32_t peAt = 0;
    std::memcpy(&peAt, header + 0x3C, sizeof(peAt));
    char signature[4];
    file.seekg(peAt);
    if (!file.read(signature, sizeof(signature)) || std::memcmp(signature, "PE\0\0", 4) != 0)
      return false;
    // After the signature and the 20 bytes of the file header comes the optional header, with Subsystem at byte 68 in
    // its 32-bit (magic 0x10B) and 64-bit (0x20B) forms alike
    const std::streamoff optionalAt = static_cast<std::streamoff>(peAt) + 4 + 20;
    uint16_t optionalSize = 0, magic = 0;
    file.seekg(static_cast<std::streamoff>(peAt) + 4 + 16);
    if (!file.read(reinterpret_cast<char *>(&optionalSize), sizeof(optionalSize)) || optionalSize < 70)
      return false;
    file.seekg(optionalAt);
    if (!file.read(reinterpret_cast<char *>(&magic), sizeof(magic)) || (magic != 0x10B && magic != 0x20B))
      return false;
    const std::streamoff subsystemAt = optionalAt + 68;
    uint16_t subsystem = 0;
    file.seekg(subsystemAt);
    if (!file.read(reinterpret_cast<char *>(&subsystem), sizeof(subsystem)) || subsystem != 3) // 3: console
      return false;
    subsystem = 2; // a window program
    file.seekp(subsystemAt);
    file.write(reinterpret_cast<const char *>(&subsystem), sizeof(subsystem));
    return static_cast<bool>(file);
  }

  static std::string xmlEscaped(const std::string &text) {
    std::string escaped;
    for (const char character : text) {
      if (character == '&')
        escaped += "&amp;";
      else if (character == '<')
        escaped += "&lt;";
      else if (character == '>')
        escaped += "&gt;";
      else
        escaped += character;
    }
    return escaped;
  }

  static void writeInfoPlist(const Project &project, const fs::path &path) {
    const std::string name = xmlEscaped(project.name);
    std::string identifier = project.name; // letters, digits, hyphens and dots are all it may have
    for (char &character : identifier)
      if (!std::isalnum(static_cast<unsigned char>(character)) && character != '.')
        character = '-';
    std::ofstream(path) << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                           "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                           "<plist version=\"1.0\">\n<dict>\n"
                           "  <key>CFBundleExecutable</key><string>"
                        << name
                        << "</string>\n"
                           "  <key>CFBundleIdentifier</key><string>com.keep."
                        << identifier
                        << "</string>\n"
                           "  <key>CFBundleName</key><string>"
                        << name
                        << "</string>\n"
                           "  <key>CFBundlePackageType</key><string>APPL</string>\n"
                           "  <key>CFBundleIconFile</key><string>icon</string>\n"
                           "  <key>CFBundleShortVersionString</key><string>1.0</string>\n"
                           "  <key>CFBundleVersion</key><string>1</string>\n"
                           "  <key>LSMinimumSystemVersion</key><string>26.0</string>\n"
                           "  <key>NSHighResolutionCapable</key><true/>\n"
                           "</dict>\n</plist>\n";
  }
};

// The projects the launcher knows: where they are, and nothing that their own files say (see readProject). The window
// shows it, and --create adds to it too.
struct ProjectList {
  std::string location; // where New project puts them
  std::vector<Project> projects;

  static fs::path file() {
    const std::string preferences = EngineName::preferencesFolder("launcher");
    return fs::path(preferences.empty() ? "." : preferences) / "projects.json";
  }

  static ProjectList load() {
    ProjectList list;
    const char *home = SDL_GetUserFolder(SDL_FOLDER_HOME);
    list.location = (fs::path(home ? home : ".") / "Games").string();
    try {
      std::ifstream in(file());
      const nlohmann::json json = nlohmann::json::parse(in);
      list.location = json.value("location", list.location);
      for (const auto &entry : json.value("projects", nlohmann::json::array()))
        if (entry.is_object() && entry.contains("path") && entry["path"].is_string() && entry["path"] != "")
          list.projects.push_back(readProject(entry["path"].get<std::string>()));
    } catch (const std::exception &) { // none yet
    }
    return list;
  }

  void save() const {
    nlohmann::json json = {{"location", location}, {"projects", nlohmann::json::array()}};
    for (const Project &project : projects)
      json["projects"].push_back({{"path", project.path.string()}});
    std::ofstream(file()) << json.dump(2);
  }

  // What the projects' files say now: they change outside of the launcher too
  void refresh() {
    for (Project &project : projects)
      project = readProject(project.path);
  }

  // On top of the list, once
  void add(const Project &project) {
    projects.erase(
        std::remove_if(projects.begin(), projects.end(), [&](const Project &p) { return p.path == project.path; }),
        projects.end());
    projects.insert(projects.begin(), project);
    save();
  }
};

// --- The launcher ----------------------------------------------------------------------------------------------------

class Launcher {
public:
  Launcher(SDL_Window *window, fs::path engineDir)
      : m_window(window), m_engineDir(engineDir), m_files{std::move(engineDir)}, m_list(ProjectList::load()) {}

  void frame() {
    m_tasks.poll();
    if (const uint64_t now = SDL_GetTicks(); now >= m_refreshAt) {
      m_list.refresh();
      m_refreshAt = now + 1000;
    }
    pickedFolder();

    const ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("Launcher", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

    const float logoTop = ImGui::GetCursorPosY();
    const float logoFoot = KeepStyle::logo(ImGui::GetTextLineHeight() * 2.4f);
    ImGui::SameLine();
    // On the letters' baseline
    ImGui::SetCursorPosY(logoTop + logoFoot - ImGui::GetFont()->Ascent * ImGui::GetIO().FontGlobalScale);
    ImGui::TextDisabled("  %s", m_engineDir.string().c_str());
    ImGui::Spacing();
    if (ImGui::Button("New project", ImVec2(140, 0)))
      m_newOpen = true;
    ImGui::SameLine();
    if (ImGui::Button("Add existing...", ImVec2(140, 0)))
      pickFolder(PickPurpose::AddExisting);
    if (m_tasks.busy()) {
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "  Working...");
    }
    if (!m_message.empty()) {
      ImGui::SameLine();
      ImGui::TextColored(m_messageIsError ? ImVec4(1.0f, 0.45f, 0.4f, 1.0f) : ImVec4(0.5f, 0.9f, 0.55f, 1.0f), "  %s",
                         m_message.c_str());
    }
    ImGui::Separator();

    projectTable();
    logPanel();
    ImGui::End();

    newProjectDialog();
    addCppDialog();
  }

private:
  SDL_Window *m_window;
  fs::path m_engineDir;
  ProjectFiles m_files;
  ProjectList m_list;
  uint64_t m_refreshAt = 0; // when to read the projects' files again
  Tasks m_tasks;
  std::string m_message;
  bool m_messageIsError = false;

  // New project dialog
  bool m_newOpen = false;
  std::string m_newName = "MyGame";
  int m_newType = 0;    // a ProjectType
  int m_newContent = 0; // 0: an example game, 1: an empty project
  int m_newExample = 0; // an ExampleGame

  // Add C++ dialog: the project it is for, and what was found when it opened
  bool m_addCppOpen = false;
  Project m_addCpp;
  std::string m_addCppObstacle;
  std::string m_addCppMissing;

  // The system's folder picker answers on its own time (and maybe thread)
  enum class PickPurpose { Location, AddExisting, ExportTo };
  PickPurpose m_pickPurpose = PickPurpose::Location;
  std::mutex m_pickMutex;
  std::string m_picked;
  bool m_hasPick = false;
  Project m_exporting; // the project whose Export asked for a folder

  void say(std::string message, bool error = false) {
    m_message = std::move(message);
    m_messageIsError = error;
  }

  // --- The list ---------------------------------------------------------------------------------------------------

  void projectTable() {
    const float logHeight = 220.0f;
    ImGui::BeginChild("Projects", ImVec2(0, -logHeight));
    if (m_list.projects.empty())
      ImGui::TextDisabled("No projects yet: New project creates one.");
    if (ImGui::BeginTable("projects", 4,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Project", ImGuiTableColumnFlags_WidthStretch, 1.0f);
      ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 80.0f);
      ImGui::TableSetupColumn("Folder", ImGuiTableColumnFlags_WidthStretch, 2.0f);
      ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 340.0f);
      ImGui::TableHeadersRow();
      int remove = -1;
      for (size_t i = 0; i < m_list.projects.size(); ++i) {
        const Project &project = m_list.projects[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool found = isProject(project.path);
        ImGui::TextUnformatted(project.name.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(typeName(project.type));
        ImGui::TableNextColumn();
        if (found)
          ImGui::TextDisabled("%s", project.path.string().c_str());
        else
          ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s: %s",
                             isThere(project.path) ? "no project.json" : "missing", project.path.string().c_str());
        ImGui::TableNextColumn();
        ImGui::BeginDisabled(!found || m_tasks.busy());
        if (ImGui::Button("Open"))
          open(project);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Opens it in the editor; Play (Ctrl+P) there starts the game");
        if (project.compiled()) {
          ImGui::SameLine();
          if (ImGui::Button("Build"))
            build(project, false);
        }
        ImGui::SameLine();
        if (ImGui::Button("Export")) {
          m_exporting = project;
          pickFolder(PickPurpose::ExportTo);
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Makes the game to give to players (an app on macOS), in a folder you choose");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!found);
        ImGui::SameLine();
        if (ImGui::Button("VS Code"))
          openInCode(project.path);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("..."))
          ImGui::OpenPopup("more");
        if (ImGui::BeginPopup("more")) {
          if (moreMenu(project, found))
            remove = static_cast<int>(i);
          ImGui::EndPopup();
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
      if (remove >= 0) {
        m_list.projects.erase(m_list.projects.begin() + remove);
        m_list.save();
      }
    }
    ImGui::EndChild();
  }

  // What is done to a project now and then; true for Remove
  bool moreMenu(const Project &project, bool found) {
    const bool ready = found && !m_tasks.busy();
    if (!project.compiled() && ImGui::MenuItem("Add C++...", nullptr, false, ready))
      askToAddCpp(project);
    if (ImGui::MenuItem("Update engine", nullptr, false, ready))
      updateEngine(project);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", project.compiled()
                                  ? "For a project made with an older engine: points it at this one and builds it.\n"
                                    "Your code and assets are not touched."
                                  : "For a project made with an older engine: puts this one's runner, engine-assets\n"
                                    "and Lua definitions in it. Your scripts and assets are not touched.");
    if (ImGui::MenuItem("Open folder", nullptr, false, found))
      openFolder(project.path);
    ImGui::Separator();
    const bool remove = ImGui::MenuItem("Remove from list");
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Takes it off this list; the folder stays");
    return remove;
  }

  void logPanel() {
    ImGui::Separator();
    ImGui::TextDisabled("Output");
    ImGui::BeginChild("Log", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    bool changed = false;
    const std::string log = m_tasks.log(changed);
    ImGui::TextUnformatted(log.c_str());
    if (changed)
      ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
  }

  // --- Folder picker ----------------------------------------------------------------------------------------------

  void pickFolder(PickPurpose purpose) {
    m_pickPurpose = purpose;
    SDL_ShowOpenFolderDialog(
        [](void *userdata, const char *const *files, int) {
          auto *self = static_cast<Launcher *>(userdata);
          if (!files || !files[0])
            return;
          std::lock_guard<std::mutex> lock(self->m_pickMutex);
          self->m_picked = files[0];
          self->m_hasPick = true;
        },
        this, m_window, m_list.location.c_str(), false);
  }

  void pickedFolder() {
    std::string picked;
    {
      std::lock_guard<std::mutex> lock(m_pickMutex);
      if (!m_hasPick)
        return;
      picked.swap(m_picked);
      m_hasPick = false;
    }
    if (m_pickPurpose == PickPurpose::Location) {
      m_list.location = picked;
      return;
    }
    if (m_pickPurpose == PickPurpose::ExportTo) {
      exportProject(m_exporting, picked);
      return;
    }
    const fs::path folder(picked);
    if (!isProject(folder)) {
      say(folder.string() + " is not a project of the engine: it has no project.json", true);
      return;
    }
    const Project project = readProject(folder);
    if (!project.compiled()) {
      const fs::path exe = project.executable();
      if (!fs::exists(exe)) {
        if (!fs::exists(folder / "assets")) {
          say(project.name + " has no assets folder: for the engine's examples, use New project > Example game", true);
          return;
        }
        // bin/ is not versioned, so a cloned project has none: it gets the runner a new one would
        if (!fs::exists(m_files.runner())) {
          say(project.name + " has no executable in bin/, and the Lua runner is not built: create a Lua project first",
              true);
          return;
        }
        try {
          m_files.installRunner(project);
        } catch (const std::exception &exception) {
          say("Could not put the runner in " + folder.string() + ": " + exception.what(), true);
          return;
        }
      }
    }
    m_list.add(project);
    say("Added " + project.name);
  }

  // --- New project ------------------------------------------------------------------------------------------------

  void newProjectDialog() {
    if (m_newOpen) {
      ImGui::OpenPopup("New project");
      m_newOpen = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("New project", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
      return;
    ImGui::InputText("Name", &m_newName);
    ImGui::InputText("Location", &m_list.location);
    ImGui::SameLine();
    if (ImGui::Button("Choose..."))
      pickFolder(PickPurpose::Location);
    ImGui::TextDisabled("Created in %s", (fs::path(m_list.location) / m_newName).string().c_str());
    ImGui::Spacing();
    ImGui::TextUnformatted("Code");
    ImGui::RadioButton(typeName(ProjectType::Lua), &m_newType, static_cast<int>(ProjectType::Lua));
    ImGui::SameLine(160);
    ImGui::TextDisabled("runs right away, nothing to compile");
    ImGui::RadioButton(typeName(ProjectType::Cpp), &m_newType, static_cast<int>(ProjectType::Cpp));
    ImGui::SameLine(160);
    ImGui::TextDisabled("C++ code, with Lua scripts if you want them; needs CMake");
    ImGui::SetCursorPosX(160);
    ImGui::TextDisabled("and a compiler. You can add C++ to a Lua project later.");
    ImGui::Spacing();
    ImGui::TextUnformatted("Start from");
    ImGui::RadioButton("Example game", &m_newContent, 0);
    ImGui::SameLine(160);
    static const char *const kExamples[] = {"Dodge", "Space Aliens", "Knight"};
    ImGui::BeginDisabled(m_newContent != 0);
    ImGui::SetNextItemWidth(220);
    ImGui::Combo("##exampleGame", &m_newExample, kExamples, 3);
    ImGui::EndDisabled();
    ImGui::RadioButton("Empty project", &m_newContent, 1);
    ImGui::SameLine(160);
    ImGui::TextDisabled("a camera, a light, a sky and a floor, with the code stubbed");
    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("Create", ImVec2(120, 0))) {
      if (create())
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  bool create() {
    if (!validName(m_newName)) {
      say("The name is used for the program and C++ code: letters, digits and _ only", true);
      return false;
    }
    const fs::path folder = fs::path(m_list.location) / m_newName;
    std::error_code error;
    if (fs::exists(folder) && !fs::is_empty(folder, error)) {
      say(folder.string() + " already exists and is not empty", true);
      return false;
    }
    const Project project{m_newName, folder, static_cast<ProjectType>(m_newType)};
    const bool empty = m_newContent == 1;
    const ExampleGame example = static_cast<ExampleGame>(m_newExample);

    if (!project.compiled() && !fs::exists(m_files.runner())) {
      if (!m_files.hasSources()) {
        say("This engine has no Lua runner (bin/runner) and no sources to build one from", true);
        return false;
      }
      const Toolchain toolchain = Toolchain::locate();
      if (!requireToolchain(toolchain))
        return false;
      // The prebuilt runner comes first: build it, then create
      m_tasks.run("Building the Lua runner (once)", m_files.buildRunnerCommands(toolchain),
                  [this, project, empty, example](bool ok) {
                    if (ok)
                      finishCreating(project, empty, example);
                    else
                      say("Could not build the Lua runner; see the output", true);
                  });
      return true;
    }
    finishCreating(project, empty, example);
    return true;
  }

  void finishCreating(const Project &project, bool empty, ExampleGame example = ExampleGame::Dodge) {
    try {
      m_files.create(project, empty, example);
    } catch (const std::exception &exception) {
      say(std::string("Could not create it: ") + exception.what(), true);
      return;
    }
    m_list.add(project);
    if (project.compiled()) {
      say("Created " + project.name + "; building it");
      build(project, false);
    } else {
      say("Created " + project.name + ": Open shows it in the editor");
    }
  }

  // --- Add C++ ----------------------------------------------------------------------------------------------------

  void askToAddCpp(const Project &project) {
    m_addCpp = project;
    m_addCppObstacle = ProjectFiles::cppObstacle(project);
    m_addCppMissing = Toolchain::locate().problem();
    m_addCppOpen = true;
  }

  void addCppDialog() {
    if (m_addCppOpen) {
      ImGui::OpenPopup("Add C++");
      m_addCppOpen = false;
    }
    ImGui::SetNextWindowSize(ImVec2(620, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Add C++", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
      return;
    ImGui::Text("%s gets a C++ side. Your scripts, scenes and assets stay as they are.", m_addCpp.name.c_str());
    ImGui::Spacing();
    ImGui::TextDisabled("Adds");
    ImGui::SameLine(100);
    ImGui::TextUnformatted("src/main.cpp and CMakeLists.txt");
    ImGui::TextDisabled("Changes");
    ImGui::SameLine(100);
    ImGui::TextUnformatted("the game is built with CMake from now on");
    ImGui::Spacing();
    ImGui::PushTextWrapPos(600);
    if (!m_addCppObstacle.empty())
      ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1.0f), "%s", m_addCppObstacle.c_str());
    else if (!m_addCppMissing.empty())
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%s", m_addCppMissing.c_str());
    else
      ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.55f, 1.0f), "%s", Toolchain::found());
    ImGui::TextDisabled("The first build compiles the engine too, so it takes a few minutes.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::BeginDisabled(!m_addCppObstacle.empty() || !m_addCppMissing.empty() || m_tasks.busy());
    if (ImGui::Button("Add and build", ImVec2(140, 0))) {
      addCpp(m_addCpp);
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)))
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  // Has C++ from here on, whether the build works or not: Build is there to try again
  void addCpp(Project project) {
    try {
      const std::string note = m_files.addCpp(project);
      if (!note.empty())
        m_tasks.append("\n" + note);
    } catch (const std::exception &exception) {
      say("Could not add C++ to " + project.name + ": " + exception.what(), true);
      return;
    }
    m_list.refresh();
    say("Added C++ to " + project.name + "; building it");
    build(project, false);
  }

  // --- Build and play ---------------------------------------------------------------------------------------------

  // Whether C++ can be built here; if not, the output says what to install
  bool requireToolchain(const Toolchain &toolchain) {
    const std::string problem = toolchain.problem();
    if (problem.empty())
      return true;
    m_tasks.append("\n== C++ needs CMake and a compiler\n" + problem);
    say("C++ needs CMake and a compiler: the output says what to install", true);
    return false;
  }

  void build(const Project &project, bool thenOpen) {
    const Toolchain toolchain = Toolchain::locate();
    if (!requireToolchain(toolchain))
      return;
    const fs::path buildDir = project.path / "build";
    std::vector<std::string> commands;
    if (!fs::exists(buildDir / "CMakeCache.txt"))
      commands.push_back(toolchain.command("-S " + quoted(project.path) + " -B " + quoted(buildDir)));
    commands.push_back(toolchain.command("--build " + quoted(buildDir) + kRelease + parallelJobs()));
    m_tasks.run("Building " + project.name, commands, [this, project, thenOpen](bool ok) {
      if (!ok) {
        say("The build of " + project.name + " failed; the output shows why", true);
        return;
      }
      say("Built " + project.name);
      if (thenOpen)
        start(project);
    });
  }

  // Brings a project made with an older engine to this one
  void updateEngine(const Project &project) {
    const Toolchain toolchain = Toolchain::locate();
    if ((project.compiled() || (m_files.hasSources() && !fs::exists(m_files.runner()))) && !requireToolchain(toolchain))
      return;
    try {
      m_files.prepareUpdate(project);
    } catch (const std::exception &exception) {
      say("Could not update " + project.name + ": " + exception.what(), true);
      return;
    }
    m_tasks.run("Updating the engine of " + project.name, m_files.updateCommands(project, toolchain),
                [this, project, warning = m_files.updateWarning(project, toolchain)](bool ok) {
                  if (!ok) {
                    say("Could not update " + project.name + ": the build failed; the output shows why", true);
                    return;
                  }
                  try {
                    m_files.finishUpdate(project);
                    if (!warning.empty())
                      m_tasks.append("Warning: " + warning);
                    say("Updated the engine of " + project.name);
                  } catch (const std::exception &exception) {
                    say("Could not update " + project.name + ": " + exception.what(), true);
                  }
                });
  }

  // Opens the game in the editor
  void open(const Project &project) {
    if (project.compiled())
      build(project, true); // only what changed is built again
    else
      start(project);
  }

  // A C++ project is built in Release first; then the files a player needs go into the folder
  void exportProject(const Project &project, const fs::path &folder) {
    if (const std::string problem = Exporter::obstacle(project, folder); !problem.empty()) {
      say(problem, true);
      return;
    }
    const Toolchain toolchain = Toolchain::locate();
    if (project.compiled() && !requireToolchain(toolchain))
      return;
    m_tasks.run("Exporting " + project.name, Exporter::buildCommands(project, toolchain, m_files),
                [this, project, folder](bool ok) {
                  if (!ok) {
                    say("The build of " + project.name + " failed; the output shows why", true);
                    return;
                  }
                  try {
                    const fs::path result = Exporter::assemble(project, folder, m_files.playerRunner());
                    m_tasks.append("Exported to " + result.string() + "\n");
                    say("Exported " + project.name + " to " + result.string());
                    openFolder(folder);
                  } catch (const std::exception &exception) {
                    say(std::string("Could not export: ") + exception.what(), true);
                  }
                });
  }

  void start(const Project &project) {
    if (!fs::exists(project.executable())) {
      say(project.executable().string() + " is not there", true);
      return;
    }
    launch(quoted(project.executable()) + " --edit");
    say("Opened " + project.name);
  }
};

// launcher --create <folder> <lua|cpp> [name] [--empty] [--example dodge|aliens|knight]: the same as New project,
// from a terminal.
int createFromCommandLine(const fs::path &engineDir, int argc, char **argv) {
  std::vector<std::string> arguments;
  bool empty = false;
  ExampleGame example = ExampleGame::Dodge;
  for (int i = 2; i < argc; ++i) {
    if (std::string(argv[i]) == "--empty") {
      empty = true;
    } else if (std::string(argv[i]) == "--example" && i + 1 < argc) {
      const std::string chosen = argv[++i];
      if (chosen == "aliens")
        example = ExampleGame::Aliens;
      else if (chosen == "knight")
        example = ExampleGame::Knight;
      else if (chosen == "dodge")
        example = ExampleGame::Dodge;
      else {
        std::fprintf(stderr, "launcher: unknown --example \"%s\" (dodge, aliens or knight)\n", chosen.c_str());
        return 1;
      }
    } else {
      arguments.push_back(argv[i]);
    }
  }
  if (arguments.size() < 2 || arguments.size() > 3) {
    std::fprintf(
        stderr, "usage: launcher --create <folder> <lua|cpp> [name] [--empty] [--example dodge|aliens|knight]\n"
                "  --empty: a camera, a light, a sky and a floor with the code stubbed, instead of the example game\n");
    return 1;
  }
  const fs::path folder = fs::absolute(arguments[0]);
  const std::string kind = arguments[1];
  if (kind != "lua" && kind != "cpp") {
    std::fprintf(stderr, "launcher: the type is lua or cpp, not '%s'\n", kind.c_str());
    return 1;
  }
  const std::string name = arguments.size() > 2 ? arguments[2] : folder.filename().string();
  if (!validName(name)) {
    std::fprintf(stderr, "launcher: '%s' cannot name the program and C++ code: letters, digits and _ only\n",
                 name.c_str());
    return 1;
  }
  std::error_code error;
  if (fs::exists(folder) && !fs::is_empty(folder, error)) {
    std::fprintf(stderr, "launcher: %s is not empty\n", folder.string().c_str());
    return 1;
  }
  const Project project{name, folder, kind == "cpp" ? ProjectType::Cpp : ProjectType::Lua};
  const ProjectFiles files{engineDir};
  if (!project.compiled() && !fs::exists(files.runner())) {
    if (!files.hasSources()) {
      std::fprintf(stderr, "launcher: this engine has no Lua runner (bin/runner) and no sources to build one from\n");
      return 1;
    }
    const Toolchain toolchain = Toolchain::locate();
    if (const std::string problem = toolchain.problem(); !problem.empty()) {
      std::fprintf(stderr, "launcher: building the Lua runner needs CMake and a compiler\n%s", problem.c_str());
      return 1;
    }
    std::printf("Building the Lua runner (once)...\n");
    for (const std::string &command : files.buildRunnerCommands(toolchain))
      if (std::system(command.c_str()) != 0) {
        std::fprintf(stderr, "launcher: could not build the Lua runner\n");
        return 1;
      }
    if (!fs::exists(files.runner())) {
      std::fprintf(stderr, "launcher: could not build the Lua runner\n");
      return 1;
    }
  }
  try {
    files.create(project, empty, example);
  } catch (const std::exception &exception) {
    std::fprintf(stderr, "launcher: could not create it: %s\n", exception.what());
    return 1;
  }

  ProjectList::load().add(project); // on the window's list too

  std::printf("Created %s (%s%s) in %s\n\n  cd %s\n", name.c_str(), typeName(project.type), empty ? ", empty" : "",
              folder.string().c_str(), folder.string().c_str());
  if (project.compiled())
    std::printf("  cmake -B build && cmake --build build --config Release -j 8\n");
  std::printf("  ./bin/%s\n", name.c_str());
  return 0;
}

// The project a command is for, from its folder; says so when it is not one
std::optional<Project> projectArgument(const char *argument) {
  fs::path folder = fs::absolute(argument).lexically_normal();
  if (folder.filename().empty()) // "Dodge/"
    folder = folder.parent_path();
  if (isProject(folder))
    return readProject(folder);
  std::fprintf(stderr, "launcher: %s is not a project of the engine: it has no project.json\n",
               folder.string().c_str());
  return std::nullopt;
}

// launcher --add-cpp <projectDir>: the same as the window's Add C++, without the build
int addCppFromCommandLine(const fs::path &engineDir, int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: launcher --add-cpp <projectDir>\n");
    return 1;
  }
  std::optional<Project> project = projectArgument(argv[2]);
  if (!project)
    return 1;
  try {
    std::printf("%s", ProjectFiles{engineDir}.addCpp(*project).c_str());
  } catch (const std::exception &exception) {
    std::fprintf(stderr, "launcher: could not add C++: %s\n", exception.what());
    return 1;
  }
  std::printf("Added C++ to %s\n\n  cd %s\n  cmake -B build && cmake --build build --config Release -j 8\n  ./bin/%s\n",
              project->name.c_str(), project->path.string().c_str(), project->name.c_str());
  return 0;
}

// launcher --export <projectDir> <outputDir>: the same as the window's Export
int exportFromCommandLine(const fs::path &engineDir, int argc, char **argv) {
  const ProjectFiles files{engineDir};
  if (argc < 4) {
    std::fprintf(stderr, "usage: launcher --export <projectDir> <outputDir>\n");
    return 1;
  }
  const fs::path output = fs::absolute(argv[3]).lexically_normal();
  const std::optional<Project> found = projectArgument(argv[2]);
  if (!found)
    return 1;
  const Project &project = *found;
  if (const std::string problem = Exporter::obstacle(project, output); !problem.empty()) {
    std::fprintf(stderr, "launcher: %s\n", problem.c_str());
    return 1;
  }
  const Toolchain toolchain = Toolchain::locate();
  if (project.compiled()) {
    if (const std::string problem = toolchain.problem(); !problem.empty()) {
      std::fprintf(stderr, "launcher: C++ needs CMake and a compiler\n%s", problem.c_str());
      return 1;
    }
  }
  for (const std::string &command : Exporter::buildCommands(project, toolchain, files)) {
    std::printf("$ %s\n", command.c_str());
    std::fflush(stdout);
    if (std::system(command.c_str()) != 0) {
      std::fprintf(stderr, "launcher: the build of %s failed\n", project.name.c_str());
      return 1;
    }
  }
  try {
    std::printf("Exported %s to %s\n", project.name.c_str(),
                Exporter::assemble(project, output, files.playerRunner()).string().c_str());
  } catch (const std::exception &exception) {
    std::fprintf(stderr, "launcher: could not export: %s\n", exception.what());
    return 1;
  }
  return 0;
}

// launcher --update <projectDir>: the same as the window's Update engine
int updateFromCommandLine(const fs::path &engineDir, int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: launcher --update <projectDir>\n");
    return 1;
  }
  const std::optional<Project> found = projectArgument(argv[2]);
  if (!found)
    return 1;
  const Project &project = *found;
  const ProjectFiles files{engineDir};
  const Toolchain toolchain = Toolchain::locate();
  if (project.compiled() || (files.hasSources() && !fs::exists(files.runner()))) {
    if (const std::string problem = toolchain.problem(); !problem.empty()) {
      std::fprintf(stderr, "launcher: C++ needs CMake and a compiler\n%s", problem.c_str());
      return 1;
    }
  }
  try {
    files.prepareUpdate(project);
    for (const std::string &command : files.updateCommands(project, toolchain)) {
      std::printf("$ %s\n", command.c_str());
      std::fflush(stdout);
      if (std::system(command.c_str()) != 0) {
        std::fprintf(stderr, "launcher: could not update %s: the build failed\n", project.name.c_str());
        return 1;
      }
    }
    files.finishUpdate(project);
    if (const std::string warning = files.updateWarning(project, toolchain); !warning.empty())
      std::fprintf(stderr, "launcher: warning: %s", warning.c_str());
  } catch (const std::exception &exception) {
    std::fprintf(stderr, "launcher: could not update %s: %s\n", project.name.c_str(), exception.what());
    return 1;
  }
  std::printf("Updated the engine of %s\n", project.name.c_str());
  return 0;
}

// What the window is about to show, as a BMP
void saveScreenshot(const std::string &path) {
  const glm::ivec2 size = gpu::screenSize();
  std::vector<uint8_t> pixels = gpu::read(gpu::screen());
  if (SDL_Surface *surface = SDL_CreateSurfaceFrom(size.x, size.y, SDL_PIXELFORMAT_RGBA32, pixels.data(), size.x * 4)) {
    SDL_SaveBMP(surface, path.c_str());
    SDL_DestroySurface(surface);
  }
}

} // namespace

int main(int argc, char **argv) {
  // The engine checkout: bin/launcher/ is two folders below it
  const char *base = SDL_GetBasePath();
  const fs::path engineDir = fs::weakly_canonical(fs::path(base ? base : ".") / ".." / "..");
  if (argc > 1 && std::string(argv[1]) == "--create")
    return fs::exists(engineDir / "templates") ? createFromCommandLine(engineDir, argc, argv) : 1;
  if (argc > 1 && std::string(argv[1]) == "--add-cpp")
    return fs::exists(engineDir / "templates") ? addCppFromCommandLine(engineDir, argc, argv) : 1;
  if (argc > 1 && std::string(argv[1]) == "--export")
    return fs::exists(engineDir / "templates") ? exportFromCommandLine(engineDir, argc, argv) : 1;
  if (argc > 1 && std::string(argv[1]) == "--update")
    return fs::exists(engineDir / "templates") ? updateFromCommandLine(engineDir, argc, argv) : 1;
  std::string screenshot; // --screenshot <file.bmp>: saves the window after a few frames and quits
  if (argc > 2 && std::string(argv[1]) == "--screenshot")
    screenshot = fs::absolute(argv[2]).string();

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
    return 1;
  }
  if (!fs::exists(engineDir / "templates")) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Launcher",
                             "The launcher has to stay in the engine's bin/launcher folder (no templates found).",
                             nullptr);
    return 1;
  }

  SDL_Window *window =
      WindowSystem::createWindow("Keep - Projects", 1100, 680, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (!window || !WindowSystem::startGpu(window, true)) {
    std::fprintf(stderr, "Could not open the window\n");
    return 1;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;
  KeepStyle::apply();
  const float density = std::max(SDL_GetWindowPixelDensity(window), 1.0f);
  KeepStyle::addFonts(16.0f * density);
  ImGui::GetIO().FontGlobalScale = 1.0f / density;
  WindowSystem::setIcon(window);
  ImGui_ImplSDL3_InitForVulkan(window);

  {
    ImGuiRenderer renderer;
    renderer.makeFonts();
    Launcher launcher(window, engineDir);
    bool running = true;
    int frames = 0;
    while (running) {
      SDL_Event event;
      while (SDL_PollEvent(&event)) {
        ImGui_ImplSDL3_ProcessEvent(&event);
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
          running = false;
      }
      ImGui_ImplSDL3_NewFrame();
      ImGui::NewFrame();
      launcher.frame();
      ImGui::Render();
      gpu::Target screen{gpu::screen()};
      screen.clear = {0.137f, 0.141f, 0.153f, 1.0f}; // the theme's background
      renderer.draw(screen);
      if (!screenshot.empty() && ++frames == 10) {
        saveScreenshot(screenshot);
        running = false;
      }
      gpu::endFrame();
    }
  }

  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  gpu::shutdown();
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
