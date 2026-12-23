// Files dropped on the window from the system's file manager: brought into the assets folder with what they need (a
// glTF's buffers and images, an OBJ's material library and textures, a folder whole), the same file not copied twice
// and another of the same name kept apart; and, in the editor, a model let go over the Game view placed there.

#include "components/model.h"
#include "describe.h"
#include "foundation/core/config.h"
#include "foundation/core/engine.h"
#include "systems/editor/assetImport.h"
#include "systems/editor/assetBrowser.h"
#include "systems/editorUISystem.h"
#include "systems/inputSystem.h"
#include "systems/stateSystem.h"
#include "testing.h"
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace {
void writeFile(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out << text;
}

std::string readFile(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool contains(const std::vector<std::string> &list, const std::string &part) {
  for (const std::string &item : list)
    if (item.find(part) != std::string::npos)
      return true;
  return false;
}
} // namespace

TEST_CASE(asset_import_brings_models_with_their_files_and_folders_whole) {
  const fs::path outside = testing::tempDir("import_outside");
  const fs::path assets = testing::tempDir("import_assets");

  // A glTF naming a buffer beside it and an image in a folder below, one with a space ("%20"), and one that is missing
  writeFile(outside / "crate" / "crate.gltf",
            R"({"asset":{"version":"2.0"},"buffers":[{"uri":"crate.bin","byteLength":4}],)"
            R"("images":[{"uri":"textures/crate%20color.png"},{"uri":"textures/gone.png"},)"
            R"({"uri":"data:image/png;base64,AAAA"}]})");
  writeFile(outside / "crate" / "crate.bin", "abcd");
  writeFile(outside / "crate" / "textures" / "crate color.png", "png");
  writeFile(outside / "crate" / "unrelated.txt", "not named by the model");
  // An OBJ with its material library and a texture after options, and one outside its folder
  writeFile(outside / "rock" / "rock.obj", "mtllib rock.mtl\nv 0 0 0\n");
  writeFile(outside / "rock" / "rock.mtl", "newmtl stone\nmap_Kd -bm 1 rock_albedo.png\nbump ../shared/rock_n.png\n");
  writeFile(outside / "rock" / "rock_albedo.png", "albedo");
  // A folder of textures, and a single file
  writeFile(outside / "bricks" / "bricks_color.png", "c");
  writeFile(outside / "bricks" / "more" / "bricks_height.png", "h");
  writeFile(outside / "beep.wav", "wave");

  const AssetImport first = importIntoAssets(
      {(outside / "crate" / "crate.gltf").string(), (outside / "rock" / "rock.obj").string(),
       (outside / "bricks").string(), (outside / "beep.wav").string(), (outside / "nothing.png").string()},
      assets.string(), "imported");
  CHECK_EQ(first.imported.size(), size_t(5));
  if (first.imported.size() != 5)
    return;
  CHECK_EQ(first.imported[0], std::string("imported/crate/crate.gltf"));
  CHECK(fs::exists(assets / "imported/crate/crate.bin"));
  CHECK_EQ(readFile(assets / "imported/crate/textures/crate color.png"), std::string("png"));
  CHECK(!fs::exists(assets / "imported/crate/unrelated.txt")); // only what the model names
  CHECK(contains(first.warnings, "textures/gone.png"));
  CHECK_EQ(first.imported[1], std::string("imported/rock/rock.obj"));
  CHECK(fs::exists(assets / "imported/rock/rock.mtl"));
  CHECK(fs::exists(assets / "imported/rock/rock_albedo.png"));
  CHECK(contains(first.warnings, "../shared/rock_n.png")); // outside its folder: not copied, said so
  CHECK_EQ(first.imported[2], std::string("imported/bricks"));
  CHECK(fs::exists(assets / "imported/bricks/more/bricks_height.png"));
  CHECK_EQ(first.imported[3], std::string("imported/beep.wav"));
  CHECK_EQ(first.imported[4], std::string()); // not there
  CHECK(contains(first.warnings, "nothing.png"));
  CHECK_EQ(first.filesCopied, 9);

  // The same files again: nothing copied, the same places (a folder is a new copy, as Finder would make)
  const AssetImport again = importIntoAssets({(outside / "crate" / "crate.gltf").string(),
                                              (outside / "beep.wav").string()},
                                             assets.string(), "imported");
  CHECK_EQ(again.imported[0], std::string("imported/crate/crate.gltf"));
  CHECK_EQ(again.imported[1], std::string("imported/beep.wav"));
  CHECK_EQ(again.filesCopied, 0);

  // Another file with a name already taken is kept apart; another model of the same name gets a folder of its own
  writeFile(outside / "other" / "beep.wav", "another sound");
  writeFile(outside / "other" / "crate.gltf", R"({"asset":{"version":"2.0"}})");
  const AssetImport other = importIntoAssets({(outside / "other" / "beep.wav").string(),
                                              (outside / "other" / "crate.gltf").string(),
                                              (outside / "bricks").string()},
                                             assets.string(), "imported");
  CHECK_EQ(other.imported[0], std::string("imported/beep 2.wav"));
  CHECK_EQ(readFile(assets / "imported/beep.wav"), std::string("wave")); // the first untouched
  CHECK_EQ(other.imported[1], std::string("imported/crate 2/crate.gltf"));
  CHECK_EQ(other.imported[2], std::string("imported/bricks 2"));

  // Something already in the assets folder is used where it is
  const AssetImport inside = importIntoAssets({(assets / "imported/beep.wav").string()}, assets.string(), "");
  CHECK_EQ(inside.imported[0], std::string("imported/beep.wav"));
  CHECK_EQ(inside.filesCopied, 0);
}

// Dropped on the window with the editor open: the file goes to the folder the Assets panel shows, and a model let go
// over the Game view is placed in the scene there
TEST_CASE(asset_import_drop_on_the_game_view_places_the_model) {
  const fs::path outside = testing::tempDir("import_drop");
  const std::string stem = "drop_" + outside.filename().string(); // unique: runs in parallel stay apart
  writeFile(outside / (stem + ".obj"),
            "v -0.5 0 -0.5\nv 0.5 0 -0.5\nv 0.5 0 0.5\nv -0.5 0 0.5\nvn 0 1 0\nf 1//1 3//1 2//1\nf 1//1 4//1 3//1\n");
  const fs::path folder = fs::path(AssetBrowser::rootPath()) / stem; // the Assets panel starts at the top
  engine.getSystemManager().getSystem<StateSystem>().setToggle(Toggle::ShowUI, true);
  steps.step(4, [&engine, outside, stem] {
    const glm::vec4 view = engine.getSystemManager().getSystem<EditorUISystem>().gameViewRect();
    CHECK(view.z > 0.0f && view.w > 0.0f);
    engine.getSystemManager().getSystem<InputSystem>().simulateDrop(
        (outside / (stem + ".obj")).string(), glm::vec2(view.x + view.z * 0.5f, view.y + view.w * 0.5f));
  });
  steps.step(3, [&engine, folder, stem] {
    CHECK(fs::exists(folder / (stem + ".obj")));
    GameEntity placed = engine.find(stem);
    CHECK(placed.valid());
    if (placed.valid())
      CHECK(engine.has<Model>(placed.id()));
    std::error_code ec;
    fs::remove_all(folder, ec);
  });
}

// What a dropped thing must not do: copy the project into itself, overwrite a model's other files, leave its folder
// through the paths it names; and an OBJ's library in a folder of its own names textures relative to that folder
TEST_CASE(asset_import_refuses_what_would_harm_the_project) {
  const fs::path outside = testing::tempDir("import_guard");
  const fs::path project = testing::tempDir("import_guard_project");
  const fs::path assets = project / "assets";
  fs::create_directories(assets);

  // The project folder (holding the assets folder) dropped on itself: refused, nothing copied
  const AssetImport self = importIntoAssets({project.string()}, assets.string(), "");
  CHECK_EQ(self.imported[0], std::string());
  CHECK(contains(self.warnings, "holds the project"));
  CHECK_EQ(self.filesCopied, 0);

  // Paths a glTF names that leave its folder (a way up, a root) are not followed
  writeFile(outside / "evil" / "evil.gltf",
            R"({"asset":{"version":"2.0"},"buffers":[{"uri":"../secret.bin"},{"uri":"/etc/hosts"},)"
            R"({"uri":"..%2Fsecret.bin"}],"images":[{"uri":"..dots.png"}]})");
  writeFile(outside / "secret.bin", "secret");
  writeFile(outside / "evil" / "..dots.png", "a name that starts with two dots");
  const AssetImport evil = importIntoAssets({(outside / "evil" / "evil.gltf").string()}, assets.string(), "");
  CHECK_EQ(evil.imported[0], std::string("evil/evil.gltf"));
  CHECK(!fs::exists(assets / "secret.bin"));
  CHECK(contains(evil.warnings, "../secret.bin"));
  CHECK(contains(evil.warnings, "/etc/hosts"));
  CHECK(fs::exists(assets / "evil" / "..dots.png")); // below its folder: brought

  // The same model with another .bin: a folder of its own, the first .bin untouched
  writeFile(outside / "ship" / "ship.gltf", R"({"asset":{"version":"2.0"},"buffers":[{"uri":"ship.bin"}]})");
  writeFile(outside / "ship" / "ship.bin", "first");
  importIntoAssets({(outside / "ship" / "ship.gltf").string()}, assets.string(), "");
  writeFile(outside / "ship" / "ship.bin", "second");
  const AssetImport changed = importIntoAssets({(outside / "ship" / "ship.gltf").string()}, assets.string(), "");
  CHECK_EQ(changed.imported[0], std::string("ship 2/ship.gltf"));
  CHECK_EQ(readFile(assets / "ship" / "ship.bin"), std::string("first"));
  CHECK_EQ(readFile(assets / "ship 2" / "ship.bin"), std::string("second"));

  // An OBJ whose library is in a folder below: the textures are found beside the library
  writeFile(outside / "statue" / "statue.obj", "mtllib mtl/statue.mtl\n");
  writeFile(outside / "statue" / "mtl" / "statue.mtl", "newmtl s\nmap_Kd statue.png\n");
  writeFile(outside / "statue" / "mtl" / "statue.png", "png");
  const AssetImport statue = importIntoAssets({(outside / "statue" / "statue.obj").string()}, assets.string(), "");
  CHECK(fs::exists(assets / "statue" / "mtl" / "statue.png"));
  CHECK(!contains(statue.warnings, "statue.png"));

  // Hidden files of a dropped folder are left out
  writeFile(outside / "pack" / "a.png", "a");
  writeFile(outside / "pack" / ".DS_Store", "finder");
  writeFile(outside / "pack" / ".git" / "HEAD", "ref");
  importIntoAssets({(outside / "pack").string()}, assets.string(), "");
  CHECK(fs::exists(assets / "pack" / "a.png"));
  CHECK(!fs::exists(assets / "pack" / ".DS_Store"));
  CHECK(!fs::exists(assets / "pack" / ".git"));
}

// A .gltf with its buffer in a file beside it (named with a space, "%20" in the uri) loads, as one brought from outside
TEST_CASE(gltf_with_a_separate_buffer_file_loads) {
  const fs::path dir = testing::tempDir("gltf_external");
  std::string text = readFile(EngineConfig::resolvePath("../tests/fixtures/pbr/pbr.gltf"));
  const std::string prefix = "data:application/octet-stream;base64,";
  const size_t start = text.find(prefix);
  CHECK(start != std::string::npos);
  if (start == std::string::npos)
    return;
  const size_t end = text.find('"', start);
  const std::string encoded = text.substr(start + prefix.size(), end - start - prefix.size());
  // Base64 by hand: the fixture's buffer is small
  const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string bytes;
  int bits = 0;
  uint32_t value = 0; // the bits already taken fall off its top
  for (char c : encoded) {
    const size_t index = alphabet.find(c);
    if (index == std::string::npos)
      break;
    value = (value << 6) | static_cast<uint32_t>(index);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      bytes += char((value >> bits) & 0xFF);
    }
  }
  writeFile(dir / "mesh data.bin", bytes);
  text.replace(start, end - start, "mesh%20data.bin");
  writeFile(dir / "external.gltf", text);
  fs::copy_file(EngineConfig::resolvePath("../tests/fixtures/pbr/orm.png"), dir / "orm.png", fs::copy_options::overwrite_existing);

  GameEntity entity = engine.create("External", Desc((dir / "external.gltf").string()).at(0, 0, 0));
  CHECK(engine.has<Model>(entity.id()));
  if (engine.has<Model>(entity.id()))
    CHECK_EQ(engine.get<Model>(entity.id()).materialHandles.size(), size_t(2));
}
