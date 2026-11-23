#pragma once

#include <DirectXMath.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <string>

namespace DirectX {

inline void to_json(nlohmann::json& j, const XMFLOAT2& v) {
    j = nlohmann::json::array({ v.x, v.y });
}

inline void from_json(const nlohmann::json& j, XMFLOAT2& v) {
    if (j.is_array() && j.size() >= 2) {
        v.x = j[0].get<float>();
        v.y = j[1].get<float>();
    }
}

inline void to_json(nlohmann::json& j, const XMFLOAT3& v) {
    j = nlohmann::json::array({ v.x, v.y, v.z });
}

inline void from_json(const nlohmann::json& j, XMFLOAT3& v) {
    if (j.is_array() && j.size() >= 3) {
        v.x = j[0].get<float>();
        v.y = j[1].get<float>();
        v.z = j[2].get<float>();
    }
}

inline void to_json(nlohmann::json& j, const XMFLOAT4& v) {
    j = nlohmann::json::array({ v.x, v.y, v.z, v.w });
}

inline void from_json(const nlohmann::json& j, XMFLOAT4& v) {
    if (j.is_array() && j.size() >= 4) {
        v.x = j[0].get<float>();
        v.y = j[1].get<float>();
        v.z = j[2].get<float>();
        v.w = j[3].get<float>();
    }
}

} // namespace DirectX

namespace JsonUtil {

    /// std::filesystem::path を UTF-8 文字列へ変換する。
    std::string PathToUtf8(const std::filesystem::path& path);

    /// UTF-8 文字列を std::filesystem::path へ変換する。
    std::filesystem::path Utf8ToPath(const std::string& utf8);

    /// 128-bit UUID v4 形式の GUID 文字列を生成する。
    std::string GenerateGuid();

    /// JSON ファイルを整形保存する。
    bool SaveToFile(const std::filesystem::path& filePath, const nlohmann::json& j);

    /// JSON ファイルを読み込む。
    bool LoadFromFile(const std::filesystem::path& filePath, nlohmann::json& outJson);

    /// キーが存在しない場合に既定値を返す安全ゲッター。
    template <typename T>
    T GetOr(const nlohmann::json& j, const char* key, const T& defaultVal) {
        if (!j.is_object()) {
            return defaultVal;
        }
        auto it = j.find(key);
        if (it == j.end() || it->is_null()) {
            return defaultVal;
        }
        try {
            return it->get<T>();
        } catch (...) {
            return defaultVal;
        }
    }

} // namespace JsonUtil
