#include "JsonUtil.h"
#include <cstdio>
#include <fstream>
#include <random>

namespace JsonUtil {

std::string PathToUtf8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path Utf8ToPath(const std::string& utf8) {
    const std::u8string u8(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size());
    return std::filesystem::path(u8);
}

std::string GenerateGuid() {
    static thread_local std::mt19937_64 rng(std::random_device{}());
    std::uniform_int_distribution<uint64_t> dist;
    const uint64_t a = dist(rng);
    const uint64_t b = dist(rng);

    const uint32_t d1 = static_cast<uint32_t>(a >> 32);
    const uint16_t d2 = static_cast<uint16_t>((a >> 16) & 0xFFFFu);
    const uint16_t d3 = static_cast<uint16_t>((a & 0x0FFFu) | 0x4000u); // version 4
    const uint16_t d4 = static_cast<uint16_t>(((b >> 48) & 0x3FFFu) | 0x8000u); // variant 1
    const uint64_t d5 = b & 0x0000FFFFFFFFFFFFull;

    char buf[40]{};
    std::snprintf(
        buf,
        sizeof(buf),
        "%08x-%04x-%04x-%04x-%012llx",
        d1, d2, d3, d4, static_cast<unsigned long long>(d5)
    );
    return std::string(buf);
}

bool SaveToFile(const std::filesystem::path& filePath, const nlohmann::json& j) {
    std::error_code ec;
    if (filePath.has_parent_path()) {
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    const std::string text = j.dump(2);
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    return ofs.good();
}

bool LoadFromFile(const std::filesystem::path& filePath, nlohmann::json& outJson) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    try {
        ifs >> outJson;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace JsonUtil
