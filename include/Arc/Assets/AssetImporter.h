#pragma once

#include <Arc/Assets/Asset.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Assets
{
struct ModelAsset;

enum class AssetImportDiagnosticSeverity
{
    Info,
    Warning,
    Error
};

struct AssetImportDiagnostic final
{
    AssetImportDiagnosticSeverity severity = AssetImportDiagnosticSeverity::Error;
    std::string message;
};

struct AssetImportContext final
{
    std::filesystem::path sourcePath;
    AssetMetadata metadata;
    std::filesystem::path assetRoot;
};

struct AssetImporterResult final
{
    bool succeeded = false;
    // Converted artifacts, rather than a copy of source, for model importers.
    std::optional<std::string> artifact;
    std::shared_ptr<const ModelAsset> modelAsset;
    std::optional<AssetImportSettings> updatedSettings;
    std::map<std::string,std::string,std::less<>> sourceFiles;
    std::vector<Core::Uuid> dependencies;
    std::map<std::string, std::string, std::less<>> properties;
    std::vector<AssetImportDiagnostic> diagnostics;
};

class AssetImporter
{
public:
    virtual ~AssetImporter() = default;

    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t version() const noexcept = 0;
    [[nodiscard]] virtual AssetType assetType() const noexcept = 0;
    [[nodiscard]] virtual AssetImporterResult import(
        const AssetImportContext& context) const = 0;
};

class AssetImporterRegistry final
{
public:
    [[nodiscard]] bool registerImporter(std::unique_ptr<AssetImporter> importer);
    [[nodiscard]] const AssetImporter* find(
        std::string_view name,
        std::uint32_t version,
        AssetType type) const noexcept;

    [[nodiscard]] static AssetImporterRegistry createDefaults();

private:
    std::vector<std::unique_ptr<AssetImporter>> importers_;
};
}
