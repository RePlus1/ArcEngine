#pragma once
#include <Arc/Project/ProjectContext.h>
#include <map>
#include <variant>

namespace Arc::Project
{
using SaveValue = std::variant<bool, std::int64_t, double, std::string>;
using SaveValues = std::map<std::string, SaveValue, std::less<>>;

class ProjectSaveStore final
{
public:
    explicit ProjectSaveStore(const ProjectContext& project);
    [[nodiscard]] bool save(std::string_view slot, const SaveValues& values, std::string& error,
        std::string_view physicsContract = {}) const;
    [[nodiscard]] bool load(std::string_view slot, SaveValues& values, std::string& error,
        std::string_view physicsContract = {}, bool allowLegacyBox2D = false) const;
    [[nodiscard]] bool exists(std::string_view slot) const;
    [[nodiscard]] const std::filesystem::path& directory() const noexcept { return directory_; }
private:
    [[nodiscard]] bool slotPath(std::string_view slot, std::filesystem::path& path, std::string& error) const;
    Core::Uuid project_;
    std::filesystem::path root_;
    std::filesystem::path directory_;
};
}
