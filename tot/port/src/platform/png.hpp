// A minimal PNG writer (stored deflate blocks), for frame captures. From the CT port.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace tot {

bool WriteRgbaPng(const std::string& path, int w, int h, const std::vector<std::uint8_t>& rgba);

}  // namespace tot
