#pragma once
#include <cstdio>
#include <string>
#include <string_view>

// A JSON string. Bytes that are not valid UTF-8 become U+FFFD, so the output is always valid JSON.
inline std::string quote(std::string_view text) {
  std::string out = "\"";
  for (std::size_t i = 0; i < text.size();) {
    const auto byte = static_cast<unsigned char>(text[i]);
    if (byte < 0x80) {
      if (byte == '"' || byte == '\\') (out += '\\') += text[i];
      else if (byte >= 0x20) out += text[i];
      else {
        char escape[8];
        std::snprintf(escape, sizeof(escape), "\\u%04x", byte);
        out += escape;
      }
      ++i;
      continue;
    }
    const std::size_t size = byte >= 0xC2 && byte <= 0xDF ? 2 : (byte & 0xF0) == 0xE0 ? 3 : byte >= 0xF0 && byte <= 0xF4 ? 4 : 0;
    bool valid = size && i + size <= text.size();
    for (std::size_t n = 1; valid && n < size; ++n) valid = (static_cast<unsigned char>(text[i + n]) & 0xC0) == 0x80;
    if (valid && size > 2) {
      const auto next = static_cast<unsigned char>(text[i + 1]);
      // No overlong form, no surrogate, nothing past U+10FFFF.
      valid = !(byte == 0xE0 && next < 0xA0) && !(byte == 0xED && next > 0x9F) && !(byte == 0xF0 && next < 0x90) && !(byte == 0xF4 && next > 0x8F);
    }
    if (valid) out.append(text.substr(i, size));
    else out += "\xEF\xBF\xBD";
    i += valid ? size : 1;
  }
  return out + '"';
}
