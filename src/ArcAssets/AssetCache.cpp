#include <Arc/Assets/AssetCache.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Path.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#define Arc ArcWin32GdiArc
#include <Windows.h>
#undef Arc
#include <bcrypt.h>
#endif

#include "IblImage.inl"
#include "IblStorage.inl"

namespace Arc::Assets
{
namespace
{
class PortableSha256 final
{
public:
    void update(const unsigned char* data, std::size_t size)
    {
        totalBytes_ += size;
        while (size > 0)
        {
            const std::size_t count = std::min(size, block_.size() - blockSize_);
            std::memcpy(block_.data() + blockSize_, data, count);
            blockSize_ += count;
            data += count;
            size -= count;
            if (blockSize_ == block_.size())
            {
                transform(block_.data());
                blockSize_ = 0;
            }
        }
    }

    [[nodiscard]] std::string finish()
    {
        const std::uint64_t bitCount = totalBytes_ * 8U;
        block_[blockSize_++] = 0x80U;
        if (blockSize_ > 56)
        {
            while (blockSize_ < 64)
                block_[blockSize_++] = 0;
            transform(block_.data());
            blockSize_ = 0;
        }
        while (blockSize_ < 56)
            block_[blockSize_++] = 0;
        for (std::size_t index = 0; index < 8; ++index)
        {
            block_[56 + index] = static_cast<unsigned char>(
                bitCount >> ((7U - index) * 8U));
        }
        transform(block_.data());

        std::ostringstream output;
        output << std::hex << std::setfill('0');
        for (const std::uint32_t value : state_)
            output << std::setw(8) << value;
        return output.str();
    }

private:
    static constexpr std::array<std::uint32_t, 64> constants_{
        0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
        0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
        0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
        0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
        0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
        0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
        0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
        0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U};

    void transform(const unsigned char* data)
    {
        std::array<std::uint32_t, 64> words{};
        for (std::size_t index = 0; index < 16; ++index)
        {
            words[index] = (static_cast<std::uint32_t>(data[index * 4]) << 24U)
                | (static_cast<std::uint32_t>(data[index * 4 + 1]) << 16U)
                | (static_cast<std::uint32_t>(data[index * 4 + 2]) << 8U)
                | static_cast<std::uint32_t>(data[index * 4 + 3]);
        }
        for (std::size_t index = 16; index < 64; ++index)
        {
            const std::uint32_t s0 = std::rotr(words[index - 15], 7)
                ^ std::rotr(words[index - 15], 18) ^ (words[index - 15] >> 3U);
            const std::uint32_t s1 = std::rotr(words[index - 2], 17)
                ^ std::rotr(words[index - 2], 19) ^ (words[index - 2] >> 10U);
            words[index] = words[index - 16] + s0
                + words[index - 7] + s1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];
        for (std::size_t index = 0; index < 64; ++index)
        {
            const std::uint32_t sum1 = std::rotr(e, 6) ^ std::rotr(e, 11)
                ^ std::rotr(e, 25);
            const std::uint32_t choose = (e & f) ^ (~e & g);
            const std::uint32_t temporary1 = h + sum1 + choose
                + constants_[index] + words[index];
            const std::uint32_t sum0 = std::rotr(a, 2) ^ std::rotr(a, 13)
                ^ std::rotr(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temporary2 = sum0 + majority;
            h = g; g = f; f = e; e = d + temporary1;
            d = c; c = b; b = a; a = temporary1 + temporary2;
        }
        state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d;
        state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    std::array<unsigned char, 64> block_{};
    std::size_t blockSize_ = 0;
    std::uint64_t totalBytes_ = 0;
};

#if defined(_WIN32)
// Resolve the OS provider without adding a link or package dependency. Each hash
// owns its mutable state; only the algorithm provider is shared across workers.
struct SystemSha256 final
{
    HMODULE module = LoadLibraryExW(L"bcrypt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    decltype(&BCryptOpenAlgorithmProvider) open = symbol<decltype(open)>("BCryptOpenAlgorithmProvider");
    decltype(&BCryptCloseAlgorithmProvider) close = symbol<decltype(close)>("BCryptCloseAlgorithmProvider");
    decltype(&BCryptCreateHash) create = symbol<decltype(create)>("BCryptCreateHash");
    decltype(&BCryptHashData) update = symbol<decltype(update)>("BCryptHashData");
    decltype(&BCryptFinishHash) finish = symbol<decltype(finish)>("BCryptFinishHash");
    decltype(&BCryptDestroyHash) destroy = symbol<decltype(destroy)>("BCryptDestroyHash");
    BCRYPT_ALG_HANDLE algorithm = nullptr;

    template<class Function> Function symbol(const char* name) const
    {
        return module ? reinterpret_cast<Function>(GetProcAddress(module, name)) : nullptr;
    }
    SystemSha256()
    {
        if (open && close && create && update && finish && destroy)
            if (open(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
                algorithm = nullptr;
    }
    ~SystemSha256()
    {
        if (algorithm) close(algorithm, 0);
        if (module) FreeLibrary(module);
    }
};
#endif

class Sha256 final
{
public:
    Sha256()
    {
#if defined(_WIN32)
        static const SystemSha256 system;
        system_ = &system;
        if (system.algorithm && system.create(system.algorithm, &hash_, nullptr, 0, nullptr, 0, 0) < 0)
            hash_ = nullptr;
#endif
    }
    ~Sha256()
    {
#if defined(_WIN32)
        if (hash_) system_->destroy(hash_);
#endif
    }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    void update(const unsigned char* data, std::size_t size)
    {
#if defined(_WIN32)
        if (hash_)
        {
            while (size != 0)
            {
                const auto count = static_cast<ULONG>(std::min(size,
                    static_cast<std::size_t>(std::numeric_limits<ULONG>::max())));
                if (system_->update(hash_, const_cast<PUCHAR>(data), count, 0) < 0)
                    throw std::runtime_error("System SHA-256 update failed");
                data += count;
                size -= count;
            }
            return;
        }
#endif
        portable_.update(data, size);
    }
    [[nodiscard]] std::string finish()
    {
#if defined(_WIN32)
        if (hash_)
        {
            unsigned char digest[32];
            if (system_->finish(hash_, digest, sizeof(digest), 0) < 0)
                throw std::runtime_error("System SHA-256 finish failed");
            constexpr char hex[] = "0123456789abcdef";
            std::string result(64, '0');
            for (std::size_t index = 0; index < sizeof(digest); ++index)
            {
                result[2 * index] = hex[digest[index] >> 4];
                result[2 * index + 1] = hex[digest[index] & 15];
            }
            return result;
        }
#endif
        return portable_.finish();
    }
private:
    PortableSha256 portable_;
#if defined(_WIN32)
    const SystemSha256* system_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
#endif
};

std::string hashText(const std::string_view text)
{
    Sha256 hash;
    hash.update(reinterpret_cast<const unsigned char*>(text.data()), text.size());
    return hash.finish();
}

std::string canonicalSettings(const AssetMetadata& metadata)
{
    std::string output;
    output.reserve(256);
    const auto integer=[&output](const auto value) {
        char text[32];
        const auto result=std::to_chars(std::begin(text),std::end(text),value);
        output.append(text,result.ptr);
    };
    output.append(assetTypeName(metadata.type));output+='\n';
    integer(metadata.importer.size());output+=':';output+=metadata.importer;output+='\n';
    integer(metadata.importerVersion);output+='\n';
    for (const auto& [name, value] : metadata.importSettings)
    {
        integer(name.size());output+=':';output+=name;output+='=';integer(value.index());output+=':';
        std::visit([&output,&integer](const auto& typedValue) {
            using Value = std::decay_t<decltype(typedValue)>;
            if constexpr (std::is_same_v<Value, std::string>)
            {
                integer(typedValue.size());output+=':';output+=typedValue;
            }
            else if constexpr (std::is_same_v<Value, double>)
            {
                // Preserve the legacy stream's exact exponent/rounding format.
                std::ostringstream formatted;
                formatted.imbue(std::locale::classic());
                formatted<<std::setprecision(std::numeric_limits<double>::max_digits10)<<typedValue;
                output+=formatted.str();
            }
            else
                integer(static_cast<std::conditional_t<std::is_same_v<Value,bool>,int,Value>>(typedValue));
        }, value);
        output+='\n';
    }
    return output;
}

bool validKey(const std::string_view key)
{
    return key.size() == 64
        && std::ranges::all_of(key, [](const unsigned char character) {
            return std::isxdigit(character) != 0;
        });
}
}

AssetCache::AssetCache(std::filesystem::path libraryRoot)
    : libraryRoot_(std::filesystem::absolute(std::move(libraryRoot)).lexically_normal())
    , cacheRoot_(libraryRoot_ / "AssetCache")
{
}

std::string AssetCache::hashText(std::string_view text)
{
    Sha256 hash;
    hash.update(reinterpret_cast<const unsigned char*>(text.data()),text.size());
    return hash.finish();
}

std::optional<std::string> AssetCache::hashFile(
    const std::filesystem::path& sourcePath,
    std::string* errorMessage)
try
{
    std::ifstream input(Core::nativeFilePath(sourcePath), std::ios::binary);
    if (!input)
    {
        if (errorMessage != nullptr)
            *errorMessage = "Unable to open source file for hashing";
        return std::nullopt;
    }
    Sha256 hash;
    std::array<unsigned char, 64U * 1024U> buffer{};
    while (input)
    {
        input.read(reinterpret_cast<char*>(buffer.data()),
            static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0)
            hash.update(buffer.data(), static_cast<std::size_t>(count));
    }
    if (!input.eof())
    {
        if (errorMessage != nullptr)
            *errorMessage = "Unable to read source file for hashing";
        return std::nullopt;
    }
    if (errorMessage != nullptr)
        errorMessage->clear();
    return hash.finish();
}
catch (const std::runtime_error& error)
{
    if (errorMessage != nullptr)
        *errorMessage = error.what();
    return std::nullopt;
}

std::string AssetCache::cacheKey(
    const std::string_view sourceHash,
    const AssetMetadata& metadata)
{
    return hashText(std::string(sourceHash) + '\n' + canonicalSettings(metadata));
}

std::optional<std::filesystem::path> AssetCache::resolve(
    const std::filesystem::path& relativeCachePath) const
{
    if (relativeCachePath.empty() || relativeCachePath.is_absolute()
        || relativeCachePath.has_root_name() || relativeCachePath.has_root_directory())
    {
        return std::nullopt;
    }
    const std::filesystem::path normalized = relativeCachePath.lexically_normal();
    auto part = normalized.begin();
    if (part == normalized.end() || *part != "AssetCache")
        return std::nullopt;
    for (const auto& value : normalized)
    {
        if (value == "..")
            return std::nullopt;
    }
    return libraryRoot_ / normalized;
}

bool AssetCache::contains(const std::filesystem::path& relativeCachePath) const
{
    const auto absolute = resolve(relativeCachePath);
    if (!absolute.has_value())
        return false;
    std::error_code error;
    return std::filesystem::is_regular_file(*absolute, error) && !error;
}

std::filesystem::path AssetCache::relativePath(
    const Core::Uuid id,
    const std::string_view key)
{
    if (!id.isValid() || !validKey(key))
        return {};
    return std::filesystem::path("AssetCache")
        / id.toString() / (std::string(key) + ".bin");
}

bool AssetCache::storeAtomic(
    const std::filesystem::path& sourcePath,
    const Core::Uuid id,
    const std::string_view key,
    std::filesystem::path& relativeCachePath,
    std::string* errorMessage) const
{
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };
    if (!id.isValid() || !validKey(key))
        return fail("Asset cache key or UUID is invalid");

    const std::filesystem::path relative = relativePath(id, key);
    const auto destination = resolve(relative);
    if (!destination.has_value())
        return fail("Asset cache destination is unsafe");
    std::error_code error;
    std::filesystem::create_directories(destination->parent_path(), error);
    if (error)
        return fail("Unable to create asset cache directory");

    const std::filesystem::path temporary = destination->parent_path()
        / (Core::Uuid::generate().toString() + ".tmp");
    std::ifstream input(sourcePath, std::ios::binary);
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!input || !output)
    {
        output.close();
        std::filesystem::remove(temporary, error);
        return fail("Unable to open source or temporary cache file");
    }
    output << input.rdbuf();
    output.flush();
    if (input.bad() || !output)
    {
        output.close();
        std::filesystem::remove(temporary, error);
        return fail("Unable to write asset cache file");
    }
    output.close();

    bool replaced = false;
#if defined(_WIN32)
    replaced = MoveFileExW(
        temporary.c_str(), destination->c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::filesystem::rename(temporary, *destination, error);
    replaced = !error;
#endif
    if (!replaced)
    {
        std::filesystem::remove(temporary, error);
        return fail("Unable to atomically replace asset cache file");
    }
    relativeCachePath = relative;
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

bool AssetCache::remove(
    const std::filesystem::path& relativeCachePath,
    std::string* errorMessage) const
{
    const auto absolute = resolve(relativeCachePath);
    if (!absolute.has_value())
    {
        if (errorMessage != nullptr)
            *errorMessage = "Refusing to remove an unsafe asset cache path";
        return false;
    }
    std::error_code error;
    std::filesystem::remove(*absolute, error);
    if (error)
    {
        if (errorMessage != nullptr)
            *errorMessage = "Unable to remove stale asset cache file";
        return false;
    }
    // Acceptance runs retain even empty fixture directories; file invalidation is unchanged.
    if(std::getenv("ARC_RETAIN_TEST_FIXTURES")==nullptr)
        std::filesystem::remove(absolute->parent_path(), error);
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}

bool AssetCache::clear(std::string* errorMessage) const
{
    const auto fail = [errorMessage](std::string message) {
        if (errorMessage != nullptr)
            *errorMessage = std::move(message);
        return false;
    };
    if (cacheRoot_.filename() != "AssetCache"
        || cacheRoot_.parent_path() != libraryRoot_
        || libraryRoot_.empty() || libraryRoot_ == libraryRoot_.root_path())
    {
        return fail("Refusing to clear an unsafe asset cache path");
    }
    std::error_code error;
    std::filesystem::remove_all(cacheRoot_, error);
    if (error)
        return fail("Unable to clear the asset cache");
    if (errorMessage != nullptr)
        errorMessage->clear();
    return true;
}
}

namespace Arc::Assets {
bool AssetCache::storeTextAtomic(std::string_view text,Core::Uuid id,std::string_view key,
    std::filesystem::path& output,std::string* error) const {
    const auto* flag=std::getenv("ARC_ASSET_PROFILE_MODEL");const bool profile=flag&&std::string_view(flag)=="1";
    using Clock=std::chrono::steady_clock;const auto started=profile?Clock::now():Clock::time_point{};
    auto relative=relativePath(id,key);auto path=resolve(relative);
    if(!path){if(error)*error="Invalid converted artifact path";return false;}
    std::error_code ec;std::filesystem::create_directories(path->parent_path(),ec);
    if(ec){if(error)*error=ec.message();return false;}
    const auto directoryReady=profile?Clock::now():started;
    const auto temporary=path->parent_path()/(Core::Uuid::generate().toString()+".tmp");
    {std::ofstream file(temporary,std::ios::binary|std::ios::trunc);file.write(text.data(),static_cast<std::streamsize>(text.size()));file.flush();
        if(!file){if(error)*error="Unable to write converted cache artifact";return false;}}
    const auto written=profile?Clock::now():started;
#if defined(_WIN32)
    if(!MoveFileExW(temporary.c_str(),path->c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){if(error)*error="Cannot publish converted cache artifact";return false;}
#else
    std::filesystem::rename(temporary,*path,ec);if(ec){if(error)*error=ec.message();return false;}
#endif
    if(profile)std::fprintf(stderr,"Model cache publication: directory-us=%lld write-us=%lld rename-us=%lld\n",
        static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(directoryReady-started).count()),
        static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(written-directoryReady).count()),
        static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-written).count()));
    output=relative;if(error)error->clear();return true;
}
}
