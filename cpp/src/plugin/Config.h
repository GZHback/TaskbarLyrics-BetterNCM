#pragma once
#include <windows.h>
#include <dwrite.h>
#include <mutex>
#include <string>
#include <unordered_map>

inline std::wstring stringToWString(const std::string &str) {
    if (str.empty()) return L"";
    const int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.c_str(), -1, nullptr, 0);
    std::wstring result(len, 0);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.c_str(), -1, result.data(), len);
    return result;
}

enum TASKBAR_WINDOW_ALIGNMENT {
    TASKBAR_WINDOW_ALIGNMENT_AUTO,
    TASKBAR_WINDOW_ALIGNMENT_LEFT,
    TASKBAR_WINDOW_ALIGNMENT_CENTER,
    TASKBAR_WINDOW_ALIGNMENT_RIGHT
};

struct Config {
    // 歌词内容
    std::wstring lyric_primary = L" ";
    std::wstring lyric_secondary = L" ";
    // 通用设置
    std::wstring font_family = L"Microsoft YaHei UI";
    int margin_left = 0;
    int margin_right = 0;
    int line_spacing = 0;
    // 歌词高亮效果：0=无，2=渐变覆盖，3/4=描边逐字/覆盖，5/6=放大阴影逐字/覆盖（1 已废弃）
    int karaoke_effect = 2;
    // 当前唱到的字在 lyric_primary 中的位置（UTF-16 码元偏移与长度），-1 表示无
    int active_offset = -1;
    int active_length = 0;
    /** 当前字的演唱进度，0~1000；用于字与字之间的辉光连续过渡 */
    int active_progress = 0;
    TASKBAR_WINDOW_ALIGNMENT window_alignment = TASKBAR_WINDOW_ALIGNMENT::TASKBAR_WINDOW_ALIGNMENT_LEFT;
    // 主要歌词设置
    unsigned int color_primary = 0xFFFFFFFF;
    int size_primary = 18;
    bool underline_primary = false;
    bool strikethrough_primary = false;
    DWRITE_FONT_WEIGHT weight_primary = DWRITE_FONT_WEIGHT::DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_FONT_STYLE slope_primary = DWRITE_FONT_STYLE::DWRITE_FONT_STYLE_NORMAL;
    DWRITE_TEXT_ALIGNMENT align_primary = DWRITE_TEXT_ALIGNMENT::DWRITE_TEXT_ALIGNMENT_CENTER;
    // 次要歌词设置
    unsigned int color_secondary = 0xFFFFFFFF;
    int size_secondary = 14;
    bool underline_secondary = false;
    bool strikethrough_secondary = false;
    DWRITE_FONT_WEIGHT weight_secondary = DWRITE_FONT_WEIGHT::DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_FONT_STYLE slope_secondary = DWRITE_FONT_STYLE::DWRITE_FONT_STYLE_NORMAL;
    DWRITE_TEXT_ALIGNMENT align_secondary = DWRITE_TEXT_ALIGNMENT::DWRITE_TEXT_ALIGNMENT_CENTER;
};

inline Config config;
inline std::mutex configMutex;

inline Config getConfigSnapshot() {
    std::lock_guard<std::mutex> lock(configMutex);
    return config;
}

inline void setConfig(const std::string &key, const std::string &value) {
    static const auto setters = std::unordered_map<std::string, void(*)(const std::string &)>{
        // 歌词内容
        {"lyric_primary", [](const std::string &str) { config.lyric_primary = stringToWString(str); }},
        {"lyric_secondary", [](const std::string &str) { config.lyric_secondary = stringToWString(str); }},
        // 通用设置
        {"font_family", [](const std::string &str) { config.font_family = stringToWString(str); }},
        {"margin_left", [](const std::string &str) { config.margin_left = std::stoi(str); }},
        {"margin_right", [](const std::string &str) { config.margin_right = std::stoi(str); }},
        {"line_spacing", [](const std::string &str) { config.line_spacing = std::stoi(str); }},
        // 歌词高亮效果
        {"karaoke_effect", [](const std::string &str) { config.karaoke_effect = std::stoi(str); }},
        {"active_offset", [](const std::string &str) { config.active_offset = std::stoi(str); }},
        {"active_length", [](const std::string &str) { config.active_length = std::stoi(str); }},
        {"active_progress", [](const std::string &str) { config.active_progress = std::stoi(str); }},
        {"window_alignment", [](const std::string &str) { config.window_alignment = static_cast<TASKBAR_WINDOW_ALIGNMENT>(std::stoi(str)); }},
        // 主要歌词设置
        {"size_primary", [](const std::string &str) { config.size_primary = std::stoi(str); }},
        {"color_primary", [](const std::string &str) { config.color_primary = std::stoul(str, nullptr, 0); }},
        {"underline_primary", [](const std::string &str) { config.underline_primary = (str == "true"); }},
        {"strikethrough_primary", [](const std::string &str) { config.strikethrough_primary = (str == "true"); }},
        {"weight_primary", [](const std::string &str) { config.weight_primary = static_cast<DWRITE_FONT_WEIGHT>(std::stoi(str)); }},
        {"slope_primary", [](const std::string &str) { config.slope_primary = static_cast<DWRITE_FONT_STYLE>(std::stoi(str)); }},
        {"align_primary", [](const std::string &str) { config.align_primary = static_cast<DWRITE_TEXT_ALIGNMENT>(std::stoi(str)); }},
        // 次要歌词设置
        {"size_secondary", [](const std::string &str) { config.size_secondary = std::stoi(str); }},
        {"color_secondary", [](const std::string &str) { config.color_secondary = std::stoul(str, nullptr, 0); }},
        {"underline_secondary", [](const std::string &str) { config.underline_secondary = (str == "true"); }},
        {"strikethrough_secondary", [](const std::string &str) { config.strikethrough_secondary = (str == "true"); }},
        {"weight_secondary", [](const std::string &str) { config.weight_secondary = static_cast<DWRITE_FONT_WEIGHT>(std::stoi(str)); }},
        {"slope_secondary", [](const std::string &str) { config.slope_secondary = static_cast<DWRITE_FONT_STYLE>(std::stoi(str)); }},
        {"align_secondary", [](const std::string &str) { config.align_secondary = static_cast<DWRITE_TEXT_ALIGNMENT>(std::stoi(str)); }},
    };
    if (const auto it = setters.find(key); it != setters.end()) {
        try {
            std::lock_guard<std::mutex> lock(configMutex);
            it->second(value);
        } catch (...) {
            // 忽略来自配置输入的非法值，避免异常穿透 native API 边界
        }
    }
}
