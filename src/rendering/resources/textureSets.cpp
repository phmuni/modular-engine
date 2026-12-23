// Texture set matching by filename (D12), roughness/metallic packing (D13), and DirectX normal flipping (D14).

#include "rendering/resources/textureSets.h"

#include "foundation/config.h"
#include "foundation/logger.h"
#include "rendering/resources/material.h"
#include "systems/render/materialFile.h"
#include "systems/render/resourceSystem.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stb_image/stb_image.h>
#include <stb_image/stb_image_write.h>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {
std::string lowerStr(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

bool isImageExtension(const std::string &extLower) {
  return extLower == ".png" || extLower == ".jpg" || extLower == ".jpeg" || extLower == ".tga" || extLower == ".bmp";
}

bool isDroppedToken(const std::string &tok) {
  return tok == "1k" || tok == "2k" || tok == "4k" || tok == "8k" || tok == "16k" || tok == "png" || tok == "jpg" ||
         tok == "jpeg" || tok == "tga";
}

// Splits stem on '_', '-', '.', space, and lower->upper case transitions, lowercasing each token and dropping
// resolution/format tokens.
std::vector<std::string> tokenizeStem(const std::string &stem) {
  std::vector<std::string> raw;
  std::string current;
  auto flush = [&]() {
    if (!current.empty()) {
      std::string low = lowerStr(current);
      if (!isDroppedToken(low))
        raw.push_back(std::move(low));
      current.clear();
    }
  };
  for (size_t i = 0; i < stem.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(stem[i]);
    if (c == '_' || c == '-' || c == '.' || std::isspace(c)) {
      flush();
      continue;
    }
    if (!current.empty() && std::islower(static_cast<unsigned char>(current.back())) && std::isupper(c))
      flush();
    current.push_back(static_cast<char>(c));
  }
  flush();
  return raw;
}

TextureSetSlot matchSingleToken(const std::string &t) {
  if (t == "albedo" || t == "basecolor" || t == "diffuse" || t == "diff" || t == "color" || t == "col")
    return TextureSetSlot::Diffuse;
  if (t == "normal" || t == "normalgl" || t == "nrm" || t == "nor" || t == "norm")
    return TextureSetSlot::NormalGL;
  if (t == "normaldx")
    return TextureSetSlot::NormalDX;
  if (t == "roughness" || t == "rough" || t == "rgh")
    return TextureSetSlot::Roughness;
  if (t == "gloss" || t == "glossiness")
    return TextureSetSlot::Gloss;
  if (t == "metallic" || t == "metalness" || t == "metal" || t == "met")
    return TextureSetSlot::Metallic;
  if (t == "ao" || t == "occlusion" || t == "ambientocclusion")
    return TextureSetSlot::Occlusion;
  if (t == "orm" || t == "arm" || t == "occlusionroughnessmetallic")
    return TextureSetSlot::Orm;
  if (t == "emissive" || t == "emission" || t == "emit" || t == "glow")
    return TextureSetSlot::Emission;
  if (t == "height" || t == "displacement" || t == "disp" || t == "bump")
    return TextureSetSlot::Height;
  if (t == "opacity" || t == "alpha" || t == "mask" || t == "specular" || t == "spec")
    return TextureSetSlot::Ignored;
  return TextureSetSlot::None;
}

TextureSetSlot matchPairTokens(const std::string &a, const std::string &b) {
  if (a == "base" && b == "color")
    return TextureSetSlot::Diffuse;
  if (a == "ambient" && b == "occlusion")
    return TextureSetSlot::Occlusion;
  if ((a == "normal" || a == "nor") && b == "gl")
    return TextureSetSlot::NormalGL;
  if ((a == "normal" || a == "nor") && b == "dx")
    return TextureSetSlot::NormalDX;
  return TextureSetSlot::None;
}

bool writeBytesAtomic(const std::string &diskPath, const uint8_t *data, size_t size) {
  std::error_code ec;
  const fs::path target(diskPath);
  if (target.has_parent_path())
    fs::create_directories(target.parent_path(), ec);
  const std::string tmp = diskPath + ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary);
    if (!out || !out.write(reinterpret_cast<const char *>(data), static_cast<std::streamsize>(size))) {
      fs::remove(tmp, ec);
      return false;
    }
    out.flush();
    if (!out) {
      fs::remove(tmp, ec);
      return false;
    }
  }
  fs::rename(tmp, target, ec);
  if (ec) {
    fs::remove(tmp, ec);
    return false;
  }
  return true;
}

bool writePngAtomic(const std::string &diskPath, int width, int height, int channels, const unsigned char *pixels) {
  std::vector<uint8_t> encoded;
  auto sink = [](void *ctx, void *data, int size) {
    auto *out = static_cast<std::vector<uint8_t> *>(ctx);
    const auto *bytes = static_cast<const uint8_t *>(data);
    out->insert(out->end(), bytes, bytes + size);
  };
  if (!stbi_write_png_to_func(sink, &encoded, width, height, channels, pixels, width * channels) || encoded.empty())
    return false;
  return writeBytesAtomic(diskPath, encoded.data(), encoded.size());
}

unsigned char sampleBilinearChannel0(const unsigned char *pixels, int srcW, int srcH, int comp, int dstX, int dstY,
                                     int dstW, int dstH) {
  if (srcW == dstW && srcH == dstH)
    return pixels[(static_cast<size_t>(dstY) * srcW + dstX) * comp];
  const float u = (static_cast<float>(dstX) + 0.5f) * static_cast<float>(srcW) / static_cast<float>(dstW) - 0.5f;
  const float v = (static_cast<float>(dstY) + 0.5f) * static_cast<float>(srcH) / static_cast<float>(dstH) - 0.5f;
  const int x0 = std::clamp(static_cast<int>(std::floor(u)), 0, srcW - 1);
  const int y0 = std::clamp(static_cast<int>(std::floor(v)), 0, srcH - 1);
  const int x1 = std::min(x0 + 1, srcW - 1);
  const int y1 = std::min(y0 + 1, srcH - 1);
  const float fx = std::clamp(u - static_cast<float>(x0), 0.0f, 1.0f);
  const float fy = std::clamp(v - static_cast<float>(y0), 0.0f, 1.0f);

  const float c00 = static_cast<float>(pixels[(static_cast<size_t>(y0) * srcW + x0) * comp]);
  const float c10 = static_cast<float>(pixels[(static_cast<size_t>(y0) * srcW + x1) * comp]);
  const float c01 = static_cast<float>(pixels[(static_cast<size_t>(y1) * srcW + x0) * comp]);
  const float c11 = static_cast<float>(pixels[(static_cast<size_t>(y1) * srcW + x1) * comp]);
  const float top = c00 + (c10 - c00) * fx;
  const float bot = c01 + (c11 - c01) * fx;
  const float val = top + (bot - top) * fy;
  return static_cast<unsigned char>(std::clamp(static_cast<int>(std::lround(val)), 0, 255));
}

bool isNewerOrEqual(const std::string &outputPath, const std::vector<std::string> &sources) {
  std::error_code ec;
  if (!fs::exists(outputPath, ec))
    return false;
  const auto outTime = fs::last_write_time(outputPath, ec);
  if (ec)
    return false;
  for (const std::string &src : sources) {
    if (src.empty())
      continue;
    const auto srcTime = fs::last_write_time(src, ec);
    if (ec || outTime < srcTime)
      return false;
  }
  return true;
}

// Whether an image is small enough to load whole for packing or flipping (see kMaxProcessedImageSide)
bool withinSizeCap(const std::string &path) {
  int w = 0, h = 0, comp = 0;
  if (!stbi_info(path.c_str(), &w, &h, &comp))
    return true; // unreadable: the load reports it
  if (w > kMaxProcessedImageSide || h > kMaxProcessedImageSide) {
    LOG_W("[TextureSet] %s is %dx%d, larger than %d on a side; it is not packed or flipped", path.c_str(), w, h,
          kMaxProcessedImageSide);
    return false;
  }
  return true;
}

bool sameFileContents(const fs::path &a, const fs::path &b) {
  std::error_code ec;
  if (fs::file_size(a, ec) != fs::file_size(b, ec) || ec)
    return false;
  std::ifstream ia(a, std::ios::binary), ib(b, std::ios::binary);
  if (!ia || !ib)
    return false;
  std::vector<char> ba(1 << 16), bb(1 << 16);
  while (ia && ib) {
    ia.read(ba.data(), static_cast<std::streamsize>(ba.size()));
    ib.read(bb.data(), static_cast<std::streamsize>(bb.size()));
    if (ia.gcount() != ib.gcount() || std::memcmp(ba.data(), bb.data(), static_cast<size_t>(ia.gcount())) != 0)
      return false;
  }
  return true;
}

// A file this code wrote next to its sources: `<source>_gl` / `<source>_flipped` (flipped normals) when the source
// image is beside it, and `<set>_mr` (packed roughness/metallic) when another file of that set is. A user's own
// `Wood_Normal_GL.png` with no `Wood_Normal` beside it is a real OpenGL normal map and is kept.
bool isGeneratedHelperFile(const fs::path &p, const std::unordered_set<std::string> &folderStems) {
  const std::string stem = lowerStr(p.stem().string());
  auto baseOf = [&](const char *suffix) -> std::string {
    const size_t n = std::strlen(suffix);
    if (stem.size() > n && stem.compare(stem.size() - n, n, suffix) == 0)
      return stem.substr(0, stem.size() - n);
    return {};
  };
  for (const char *suffix : {"_gl", "_flipped"}) {
    const std::string base = baseOf(suffix);
    if (!base.empty() && folderStems.count(base))
      return true;
  }
  const std::string base = baseOf("_mr");
  if (base.empty())
    return false;
  const std::string prefix = base + "_";
  for (const std::string &other : folderStems)
    if (other != stem && other.compare(0, prefix.size(), prefix) == 0)
      return true;
  return false;
}
} // namespace

TextureFileMatch classifyTextureFile(const std::string &path) {
  TextureFileMatch result;
  result.path = path;
  const std::string stem = fs::path(path).stem().string();
  const std::vector<std::string> tokens = tokenizeStem(stem);
  if (tokens.empty())
    return result;

  // Scan from the end: rightmost keyword (3-token, 2-token, or 1-token) determines the slot
  size_t matchStart = tokens.size();
  TextureSetSlot foundSlot = TextureSetSlot::None;
  std::string foundKeyword;

  for (size_t i = tokens.size(); i-- > 0;) {
    // 3-token: occlusion roughness metallic
    if (i >= 2 && tokens[i - 2] == "occlusion" && tokens[i - 1] == "roughness" && tokens[i] == "metallic") {
      foundSlot = TextureSetSlot::Orm;
      matchStart = i - 2;
      foundKeyword = "occlusion roughness metallic";
      break;
    }
    // 2-token: base color, ambient occlusion, nor gl/dx, normal gl/dx
    if (i >= 1) {
      const TextureSetSlot pair = matchPairTokens(tokens[i - 1], tokens[i]);
      if (pair != TextureSetSlot::None) {
        foundSlot = pair;
        matchStart = i - 1;
        foundKeyword = tokens[i - 1] + " " + tokens[i];
        break;
      }
    }
    // 1-token keyword
    const TextureSetSlot single = matchSingleToken(tokens[i]);
    if (single != TextureSetSlot::None) {
      foundSlot = single;
      matchStart = i;
      foundKeyword = tokens[i];
      break;
    }
  }

  if (foundSlot == TextureSetSlot::None)
    return result;

  result.slot = foundSlot;
  result.keyword = std::move(foundKeyword);
  for (size_t j = 0; j < matchStart; ++j) {
    if (j > 0)
      result.setName.push_back('_');
    result.setName += tokens[j];
  }
  return result;
}

std::vector<TextureSet> matchTextureSet(const std::vector<std::string> &paths) {
  // Sort by filename so the first by sorted file name wins on duplicates (D12)
  std::vector<std::string> sorted = paths;
  std::sort(sorted.begin(), sorted.end(), [](const std::string &a, const std::string &b) {
    const std::string fa = fs::path(a).filename().string();
    const std::string fb = fs::path(b).filename().string();
    return fa != fb ? fa < fb : a < b;
  });

  std::map<std::string, TextureSet> sets;
  for (const std::string &path : sorted) {
    const TextureFileMatch m = classifyTextureFile(path);
    if (m.slot == TextureSetSlot::None)
      continue;
    TextureSet &set = sets[m.setName];
    if (set.name.empty()) {
      set.name = m.setName;
      set.folder = PathUtils::normalizeSeparators(fs::path(path).parent_path().string());
    }
    auto assign = [&](std::string &target) -> bool {
      if (target.empty()) {
        target = path;
        return true;
      }
      set.duplicates.push_back(path);
      return false;
    };
    switch (m.slot) {
    case TextureSetSlot::Diffuse:
      assign(set.diffuse);
      break;
    case TextureSetSlot::NormalGL:
      if (assign(set.normal))
        set.normalIsDirectX = false;
      break;
    case TextureSetSlot::NormalDX:
      if (assign(set.normal))
        set.normalIsDirectX = true;
      break;
    case TextureSetSlot::Roughness:
      if (assign(set.roughness))
        set.roughnessIsGloss = false;
      break;
    case TextureSetSlot::Gloss:
      if (assign(set.roughness))
        set.roughnessIsGloss = true;
      break;
    case TextureSetSlot::Metallic:
      assign(set.metallic);
      break;
    case TextureSetSlot::Occlusion:
      assign(set.occlusion);
      break;
    case TextureSetSlot::Orm:
      assign(set.orm);
      break;
    case TextureSetSlot::Emission:
      assign(set.emission);
      break;
    case TextureSetSlot::Height:
      assign(set.height);
      break;
    case TextureSetSlot::Ignored:
      set.ignored.push_back(path);
      break;
    case TextureSetSlot::None:
      break;
    }
  }

  std::vector<TextureSet> result;
  for (auto &[name, set] : sets) {
    // Only emit sets that have at least one usable slot
    if (!set.diffuse.empty() || !set.normal.empty() || !set.roughness.empty() || !set.metallic.empty() ||
        !set.occlusion.empty() || !set.orm.empty() || !set.emission.empty() || !set.height.empty())
      result.push_back(std::move(set));
  }
  return result;
}

std::vector<TextureSet> scanTextureSetsInFolder(const std::string &folderDisk) {
  std::vector<std::string> files;
  std::error_code ec;
  if (!fs::is_directory(folderDisk, ec))
    return {};
  std::vector<fs::path> images;
  std::unordered_set<std::string> stems;
  for (const auto &entry : fs::directory_iterator(folderDisk, ec)) {
    if (!entry.is_regular_file(ec))
      continue;
    const std::string ext = lowerStr(entry.path().extension().string());
    if (!isImageExtension(ext))
      continue;
    images.push_back(entry.path());
    stems.insert(lowerStr(entry.path().stem().string()));
  }
  for (const fs::path &image : images) {
    if (isGeneratedHelperFile(image, stems))
      continue;
    files.push_back(PathUtils::normalizeSeparators(image.string()));
  }
  return matchTextureSet(files);
}

std::string packMetallicRoughness(const std::string &roughnessPath, bool isGloss, const std::string &metallicPath,
                                  const std::string &outputPath, bool *reused) {
  if (reused)
    *reused = false;
  if (roughnessPath.empty() && metallicPath.empty())
    return {};

  if (isNewerOrEqual(outputPath, {roughnessPath, metallicPath})) {
    if (reused)
      *reused = true;
    return outputPath;
  }
  if ((!roughnessPath.empty() && !withinSizeCap(roughnessPath)) ||
      (!metallicPath.empty() && !withinSizeCap(metallicPath)))
    return {};

  stbi_set_flip_vertically_on_load_thread(0);
  int rw = 0, rh = 0, rComp = 0;
  unsigned char *rPix = nullptr;
  if (!roughnessPath.empty()) {
    rPix = stbi_load(roughnessPath.c_str(), &rw, &rh, &rComp, 0);
    if (!rPix || rw <= 0 || rh <= 0 || rComp <= 0) {
      LOG_W("[TextureSet] Cannot read roughness image %s", roughnessPath.c_str());
      if (rPix)
        stbi_image_free(rPix);
      rPix = nullptr;
      rw = rh = 0;
    }
  }
  int mw = 0, mh = 0, mComp = 0;
  unsigned char *mPix = nullptr;
  if (!metallicPath.empty()) {
    mPix = stbi_load(metallicPath.c_str(), &mw, &mh, &mComp, 0);
    if (!mPix || mw <= 0 || mh <= 0 || mComp <= 0) {
      LOG_W("[TextureSet] Cannot read metallic image %s", metallicPath.c_str());
      if (mPix)
        stbi_image_free(mPix);
      mPix = nullptr;
      mw = mh = 0;
    }
  }

  if (!rPix && !mPix)
    return {};

  const int outW = std::max(rw, mw);
  const int outH = std::max(rh, mh);
  std::vector<unsigned char> out(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 3);
  for (int y = 0; y < outH; ++y) {
    for (int x = 0; x < outW; ++x) {
      unsigned char g = 255;
      if (rPix) {
        g = sampleBilinearChannel0(rPix, rw, rh, rComp, x, y, outW, outH);
        if (isGloss)
          g = static_cast<unsigned char>(255 - g);
      }
      unsigned char b = 0;
      if (mPix)
        b = sampleBilinearChannel0(mPix, mw, mh, mComp, x, y, outW, outH);
      const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(outW) + static_cast<size_t>(x)) * 3;
      out[idx + 0] = 255;
      out[idx + 1] = g;
      out[idx + 2] = b;
    }
  }
  if (rPix)
    stbi_image_free(rPix);
  if (mPix)
    stbi_image_free(mPix);

  if (!writePngAtomic(outputPath, outW, outH, 3, out.data())) {
    LOG_W("[TextureSet] Cannot write packed metallic-roughness %s", outputPath.c_str());
    return {};
  }
  return outputPath;
}

std::string flipNormalGreen(const std::string &sourcePath, const std::string &suffix, bool reuseIfNewer, bool *reused) {
  if (reused)
    *reused = false;
  if (sourcePath.empty())
    return {};
  const fs::path src(sourcePath);
  const std::string outPath =
      PathUtils::normalizeSeparators((src.parent_path() / (src.stem().string() + suffix + ".png")).string());

  if (reuseIfNewer && isNewerOrEqual(outPath, {sourcePath})) {
    if (reused)
      *reused = true;
    return outPath;
  }
  if (!withinSizeCap(sourcePath))
    return {};

  stbi_set_flip_vertically_on_load_thread(0);
  int w = 0, h = 0, comp = 0;
  unsigned char *pixels = stbi_load(sourcePath.c_str(), &w, &h, &comp, 0);
  if (!pixels || w <= 0 || h <= 0) {
    LOG_W("[TextureSet] Cannot read normal map %s", sourcePath.c_str());
    if (pixels)
      stbi_image_free(pixels);
    return {};
  }
  if (comp < 3) {
    stbi_image_free(pixels);
    pixels = stbi_load(sourcePath.c_str(), &w, &h, &comp, 3);
    comp = 3;
    if (!pixels)
      return {};
  }
  const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
  for (size_t i = 0; i < count; ++i)
    pixels[i * static_cast<size_t>(comp) + 1] =
        static_cast<unsigned char>(255 - pixels[i * static_cast<size_t>(comp) + 1]);

  const bool ok = writePngAtomic(outPath, w, h, comp, pixels);
  stbi_image_free(pixels);
  if (!ok) {
    LOG_W("[TextureSet] Cannot write flipped normal map %s", outPath.c_str());
    return {};
  }
  return outPath;
}

PreparedTextureSet prepareTextureSet(const TextureSet &set) {
  PreparedTextureSet out;
  out.setName = set.name;
  out.diffuse = set.diffuse;
  out.emission = set.emission;
  out.height = set.height;

  for (const std::string &ig : set.ignored)
    out.warnings.push_back("Ignored unsupported map: " + fs::path(ig).filename().string());
  for (const std::string &dup : set.duplicates)
    out.warnings.push_back("Skipped duplicate map: " + fs::path(dup).filename().string());

  // Normal map (D14: auto-flip DirectX normals into <stem>_gl.png)
  if (!set.normal.empty()) {
    if (set.normalIsDirectX) {
      const std::string flipped = flipNormalGreen(set.normal, "_gl", true);
      if (!flipped.empty()) {
        out.normal = flipped;
        out.flippedDirectXNormal = true;
      } else {
        // Used as it is: a normal map with its green inverted beats none, and the warning says so
        out.normal = set.normal;
        out.warnings.push_back("Could not flip DirectX normal map (used unflipped): " + set.normal);
      }
    } else {
      out.normal = set.normal;
    }
  }

  // Roughness / metallic / occlusion (D13)
  if (!set.orm.empty()) {
    out.metallicRoughness = set.orm;
    out.occlusion = !set.occlusion.empty() ? set.occlusion : set.orm;
    out.roughnessFactor = 1.0f;
    out.metallicFactor = 1.0f;
  } else {
    if (!set.occlusion.empty())
      out.occlusion = set.occlusion;
    if (!set.roughness.empty() || !set.metallic.empty()) {
      const std::string stem = set.name.empty() ? std::string("packed") : set.name;
      const fs::path folder = !set.folder.empty()
                                  ? fs::path(set.folder)
                                  : fs::path(!set.roughness.empty() ? set.roughness : set.metallic).parent_path();
      const std::string mrPath = PathUtils::normalizeSeparators((folder / (stem + "_mr.png")).string());
      const std::string packed = packMetallicRoughness(set.roughness, set.roughnessIsGloss, set.metallic, mrPath);
      if (!packed.empty()) {
        out.metallicRoughness = packed;
        out.packedMetallicRoughness = true;
        if (!set.roughness.empty())
          out.roughnessFactor = 1.0f;
        if (!set.metallic.empty())
          out.metallicFactor = 1.0f;
      } else {
        out.warnings.push_back("Could not pack metallic/roughness texture");
      }
    }
  }

  return out;
}

void applyPreparedTextureSet(ResourceSystem &resources, Entity entity, int submesh,
                             const PreparedTextureSet &prepared) {
  // Roughness and metallic values set for a metallic-roughness map being cleared (1 and 1 when it was packed or an ORM)
  // go back to a plain material's 0.5 and 0, or a part would turn fully metallic; values set by hand on a part that
  // had no such map are kept
  bool resetFactors = false;
  if (prepared.metallicRoughness.empty()) {
    const Material *current = resources.partMaterial(entity, submesh);
    resetFactors = current && !Material::isDefaultTexture(current->getMetallicRoughness());
  }
  const std::pair<TextureSlot, const std::string *> slots[] = {
      {TextureSlot::Diffuse, &prepared.diffuse},     {TextureSlot::Normal, &prepared.normal},
      {TextureSlot::Emission, &prepared.emission},   {TextureSlot::MetallicRoughness, &prepared.metallicRoughness},
      {TextureSlot::Occlusion, &prepared.occlusion}, {TextureSlot::Height, &prepared.height}};
  for (const auto &[slot, path] : slots) {
    if (!path->empty())
      resources.setTexture(entity, submesh, slot, *path);
    else
      resources.removeTexture(entity, submesh, slot);
  }
  if (prepared.roughnessFactor)
    resources.setRoughness(entity, submesh, *prepared.roughnessFactor);
  else if (resetFactors)
    resources.setRoughness(entity, submesh, 0.5f);
  if (prepared.metallicFactor)
    resources.setMetallic(entity, submesh, *prepared.metallicFactor);
  else if (resetFactors)
    resources.setMetallic(entity, submesh, 0.0f);
}

std::string createMaterialFromTextureSet(ResourceSystem &resources, const std::string &texturePath,
                                         std::string *statusOut) {
  const std::string resolved = PathUtils::normalizeSeparators(EngineConfig::resolveAsset(texturePath));
  const fs::path texFs(resolved);
  const fs::path folderFs = texFs.parent_path();
  const std::string folderDisk = PathUtils::normalizeSeparators(folderFs.string());

  const std::vector<TextureSet> sets = scanTextureSetsInFolder(folderDisk);
  const TextureFileMatch clicked = classifyTextureFile(resolved);

  const TextureSet *chosen = nullptr;
  for (const TextureSet &s : sets) {
    if (s.diffuse == resolved || s.normal == resolved || s.roughness == resolved || s.metallic == resolved ||
        s.occlusion == resolved || s.orm == resolved || s.emission == resolved || s.height == resolved) {
      chosen = &s;
      break;
    }
  }
  if (!chosen && clicked.slot != TextureSetSlot::None) {
    for (const TextureSet &s : sets) {
      if (s.name == clicked.setName) {
        chosen = &s;
        break;
      }
    }
  }
  if (!chosen) {
    if (statusOut)
      *statusOut = "No texture set matched " + texFs.filename().string();
    return {};
  }

  const PreparedTextureSet prep = prepareTextureSet(*chosen);
  const std::string matBaseName = !prep.setName.empty() ? prep.setName : texFs.stem().string();
  const std::string matDisk = MaterialFile::uniquePath(folderDisk, matBaseName, ".mat.json");
  const std::string savePath = MaterialFile::assetRelativePath(matDisk, matDisk);

  // Build a scratch material handle, populate its textures and factors, and save via saveMaterialFile
  uint32_t handle = resources.createMaterial(resources.getMaterial(0).getShaderHandle());
  auto loadSlot = [&](TextureSlot slot, const std::string &diskPath, TextureKind kind) {
    if (diskPath.empty())
      return;
    const GLuint tex = resources.loadTexture(diskPath, kind);
    if (tex != 0)
      resources.setMaterialTexture(handle, slot, tex);
  };
  loadSlot(TextureSlot::Diffuse, prep.diffuse, TextureKind::Color);
  loadSlot(TextureSlot::Normal, prep.normal, TextureKind::Normal);
  loadSlot(TextureSlot::Emission, prep.emission, TextureKind::Color);
  loadSlot(TextureSlot::MetallicRoughness, prep.metallicRoughness, TextureKind::Data);
  loadSlot(TextureSlot::Occlusion, prep.occlusion, TextureKind::Data);
  loadSlot(TextureSlot::Height, prep.height, TextureKind::Data);
  Material &mat = resources.getMaterial(handle);
  if (prep.roughnessFactor)
    mat.setRoughness(*prep.roughnessFactor);
  if (prep.metallicFactor)
    mat.setMetallic(*prep.metallicFactor);

  if (!resources.saveMaterialFile(handle, savePath)) {
    if (statusOut)
      *statusOut = "Could not write material file " + savePath;
    return {};
  }
  if (statusOut) {
    *statusOut = "Created " + savePath;
    if (prep.flippedDirectXNormal)
      *statusOut += " (flipped DirectX normal)";
  }
  return savePath;
}

std::string copyTextureIntoAssets(const std::string &path, const std::string &subfolder) {
  if (path.empty() || !fs::path(MaterialFile::assetRelativePath(path)).is_absolute())
    return path;
  const fs::path source(path);
  std::error_code ec;
  if (!fs::is_regular_file(source, ec))
    return path;
  std::string relFolder = "textures";
  if (!subfolder.empty())
    relFolder += "/" + MaterialFile::safeName(subfolder);
  const fs::path folder(EngineConfig::resolveAsset(relFolder));
  fs::create_directories(folder, ec);
  const std::string ext = source.extension().string();
  // An identical copy under the name or a numbered one ("<stem> 2") made by an earlier import is reused
  const std::string stem = MaterialFile::safeName(source.stem().string());
  fs::path target = folder / (stem + ext);
  for (int n = 2; fs::exists(target, ec); ++n) {
    if (sameFileContents(source, target))
      return PathUtils::normalizeSeparators(target.string());
    target = folder / (stem + " " + std::to_string(n) + ext);
  }
  const fs::path tmp = target.string() + ".tmp";
  fs::copy_file(source, tmp, fs::copy_options::overwrite_existing, ec);
  if (!ec)
    fs::rename(tmp, target, ec);
  if (ec) {
    fs::remove(tmp, ec);
    LOG_W("[TextureSet] Cannot copy %s into %s; it is used from where it is", path.c_str(), folder.string().c_str());
    return path;
  }
  LOG_I("[TextureSet] Copied %s into the project as %s", path.c_str(), target.string().c_str());
  return PathUtils::normalizeSeparators(target.string());
}

TextureSet copyTextureSetIntoAssets(const TextureSet &set) {
  TextureSet out = set;
  const std::string sub = !set.name.empty() ? set.name : fs::path(set.folder).filename().string();
  for (std::string *path :
       {&out.diffuse, &out.normal, &out.roughness, &out.metallic, &out.occlusion, &out.orm, &out.emission, &out.height})
    *path = copyTextureIntoAssets(*path, sub);
  for (const std::string *path :
       {&out.diffuse, &out.normal, &out.roughness, &out.metallic, &out.occlusion, &out.orm, &out.emission, &out.height})
    if (!path->empty()) {
      out.folder = PathUtils::normalizeSeparators(fs::path(*path).parent_path().string());
      break;
    }
  return out;
}
