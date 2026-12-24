#pragma once
// Shared tinygltf3 image extraction helpers used by meshGlb.cpp and modelExtract.cpp.

#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <tiny_gltf_loader/tiny_gltf_v3.h>
#include <vector>

namespace gltfImages {

inline std::string toStdString(const tg3_str &value) {
  if (!value.data || value.len == 0)
    return {};
  return std::string(value.data, value.len);
}

// glTF image URIs are percent-encoded ("my%20texture.png")
inline std::string decodeUri(std::string_view uri) {
  std::string result;
  result.reserve(uri.size());
  for (size_t i = 0; i < uri.size(); ++i) {
    if (uri[i] == '%' && i + 2 < uri.size() && std::isxdigit(static_cast<unsigned char>(uri[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(uri[i + 2]))) {
      result.push_back(static_cast<char>(std::stoi(std::string(uri.substr(i + 1, 2)), nullptr, 16)));
      i += 2;
    } else {
      result.push_back(uri[i]);
    }
  }
  return result;
}

// Relative to the model's folder, like OBJ texture paths: ResourceSystem::loadModel prepends the base directory
inline std::string textureFileUri(const tg3_model &model, int32_t textureIndex) {
  if (textureIndex < 0 || textureIndex >= static_cast<int32_t>(model.textures_count))
    return {};

  const tg3_texture &texture = model.textures[textureIndex];
  if (texture.source < 0 || texture.source >= static_cast<int32_t>(model.images_count))
    return {};

  const tg3_image &image = model.images[texture.source];
  if (image.uri.len == 0 || tg3_is_data_uri(image.uri.data, image.uri.len))
    return {};

  return decodeUri(std::string_view(image.uri.data, image.uri.len));
}

inline int decodeBase64Char(unsigned char c) {
  if (c >= 'A' && c <= 'Z')
    return static_cast<int>(c - 'A');
  if (c >= 'a' && c <= 'z')
    return static_cast<int>(c - 'a' + 26);
  if (c >= '0' && c <= '9')
    return static_cast<int>(c - '0' + 52);
  if (c == '+')
    return 62;
  if (c == '/')
    return 63;
  return -1;
}

inline std::vector<uint8_t> decodeBase64(std::string_view encoded) {
  std::vector<uint8_t> decoded;
  int value = 0;
  int bits = -8;

  for (unsigned char c : encoded) {
    if (std::isspace(c) || c == '=')
      continue;

    int digit = decodeBase64Char(c);
    if (digit < 0)
      return {};

    value = ((value << 6) | digit) & 0xFFFF; // only the last 14 bits are ever read
    bits += 6;
    if (bits >= 0) {
      decoded.push_back(static_cast<uint8_t>((value >> bits) & 0xFF));
      bits -= 8;
    }
  }

  return decoded;
}

inline std::vector<uint8_t> extractImageBytes(const tg3_model &model, const tg3_image &image) {
  if (image.image.data && image.image.count > 0)
    return std::vector<uint8_t>(image.image.data, image.image.data + image.image.count);

  if (image.buffer_view >= 0 && image.buffer_view < static_cast<int32_t>(model.buffer_views_count)) {
    const tg3_buffer_view &bufferView = model.buffer_views[image.buffer_view];
    if (bufferView.buffer >= 0 && bufferView.buffer < static_cast<int32_t>(model.buffers_count)) {
      const tg3_buffer &buffer = model.buffers[bufferView.buffer];
      size_t offset = static_cast<size_t>(bufferView.byte_offset);
      size_t length = static_cast<size_t>(bufferView.byte_length);
      if (buffer.data.data && offset <= buffer.data.count && length <= buffer.data.count - offset) {
        return std::vector<uint8_t>(buffer.data.data + offset, buffer.data.data + offset + length);
      }
    }
  }

  if (image.uri.data && image.uri.len > 0 && tg3_is_data_uri(image.uri.data, image.uri.len)) {
    std::string_view uri(image.uri.data, image.uri.len);
    auto comma = uri.find(',');
    if (comma != std::string_view::npos) {
      std::string_view payload = uri.substr(comma + 1);
      return decodeBase64(payload);
    }
  }

  return {};
}

} // namespace gltfImages
