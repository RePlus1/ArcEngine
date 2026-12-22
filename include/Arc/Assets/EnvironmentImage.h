#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Arc::Assets
{
struct EnvironmentImage {
    std::uint32_t width=0, height=0;
    std::vector<float> rgba;
};
bool isEnvironmentImage(const std::filesystem::path& path);
bool loadEnvironmentImage(const std::filesystem::path& path, EnvironmentImage& result, std::string& error);
}
