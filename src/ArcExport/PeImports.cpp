#include <Arc/Export/PeImports.h>
#include <algorithm>
#include <cstdint>
#include <cctype>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace Arc::Export
{
bool readPeImports(const std::filesystem::path& file, std::vector<std::string>& imports, std::string& error)
{
    try
    {
        const auto size = std::filesystem::file_size(file);
        if (size < 256 || size > 512 * 1024 * 1024) throw std::runtime_error("Invalid PE file size");
        std::vector<unsigned char> data(static_cast<std::size_t>(size));
        std::ifstream input(file, std::ios::binary);
        if (!input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
            throw std::runtime_error("Cannot read PE file");
        const auto u16 = [&](std::size_t at) -> std::uint16_t {
            if (at > data.size() - 2) throw std::runtime_error("Truncated PE header");
            return static_cast<std::uint16_t>(data[at] | (data[at+1] << 8));
        };
        const auto u32 = [&](std::size_t at) -> std::uint32_t {
            if (at > data.size() - 4) throw std::runtime_error("Truncated PE header");
            return static_cast<std::uint32_t>(data[at]) | (static_cast<std::uint32_t>(data[at+1]) << 8)
                | (static_cast<std::uint32_t>(data[at+2]) << 16) | (static_cast<std::uint32_t>(data[at+3]) << 24);
        };
        const auto pe = static_cast<std::size_t>(u32(60));
        if (u16(0) != 0x5a4d || u32(pe) != 0x4550 || u16(pe+4) != 0x8664)
            throw std::runtime_error("Expected a Windows x64 PE binary");
        const auto sections = u16(pe+6), optionalSize = u16(pe+20);
        const auto optional = pe + 24, sectionTable = optional + optionalSize;
        if (!sections || sections > 96 || optionalSize < 128 || u16(optional) != 0x20b)
            throw std::runtime_error("Invalid PE32+ section/optional header");
        const auto offset = [&](std::uint32_t rva, std::size_t count) -> std::size_t {
            const auto headersSize = u32(optional+60);
            if (rva < headersSize && static_cast<std::uint64_t>(rva) + count <= data.size()) return rva;
            for (std::size_t i=0; i<sections; ++i)
            {
                const auto section = sectionTable + i*40;
                const auto address = u32(section+12), rawSize = u32(section+16), raw = u32(section+20);
                if (rva >= address && static_cast<std::uint64_t>(rva) + count <= static_cast<std::uint64_t>(address) + rawSize)
                {
                    const auto at = static_cast<std::uint64_t>(raw) + rva - address;
                    if (at + count <= data.size()) return static_cast<std::size_t>(at);
                }
            }
            throw std::runtime_error("PE import RVA is outside file data");
        };
        std::vector<std::string> candidate;
        const auto directoryCount = u32(optional+108);
        const auto directory = [&](std::size_t index, bool delay) {
            if (index >= directoryCount || optionalSize < 112 + (index+1)*8) return;
            const auto rva = u32(optional+112+index*8), bytes = u32(optional+116+index*8);
            if (!rva) return;
            const std::size_t stride = delay ? 32 : 20;
            if (bytes < stride || bytes > 1024*1024) throw std::runtime_error("Invalid PE import directory size");
            bool terminated = false;
            for (std::size_t i=0; i<bytes/stride && i<4096; ++i)
            {
                const auto address = static_cast<std::uint64_t>(rva) + i*stride;
                if (address > std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("PE import overflow");
                const auto at = offset(static_cast<std::uint32_t>(address), stride);
                bool empty = true;
                for (std::size_t j=0; j<stride; ++j) empty = empty && data[at+j] == 0;
                if (empty) { terminated = true; break; }
                if (delay && !(u32(at) & 1)) throw std::runtime_error("Unsupported VA-based delay import");
                const auto name = offset(u32(at+(delay ? 4 : 12)), 1);
                std::string text;
                for (std::size_t j=0; j<260; ++j)
                {
                    if (name+j >= data.size()) throw std::runtime_error("Truncated PE import name");
                    const auto c = data[name+j];
                    if (!c) break;
                    if (c < 32 || c > 126 || c == '/' || c == '\\' || c == ':')
                        throw std::runtime_error("Invalid PE import name");
                    text.push_back(static_cast<char>(c));
                }
                if (text.size() < 5 || text.size() >= 260) throw std::runtime_error("Invalid PE DLL name");
                std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if ((!text.ends_with(".dll") && !text.ends_with(".drv")) || text.find("..") != std::string::npos)
                    throw std::runtime_error("PE imports must use DLL basenames");
                if (std::find(candidate.begin(),candidate.end(),text) == candidate.end()) candidate.push_back(std::move(text));
            }
            if (!terminated) throw std::runtime_error("Unterminated PE import directory");
        };
        directory(1,false); directory(13,true);
        imports = std::move(candidate); error.clear(); return true;
    }
    catch (const std::exception& exception) { error = file.generic_string() + ": " + exception.what(); return false; }
}
}
