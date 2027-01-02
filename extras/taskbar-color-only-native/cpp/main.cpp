// Native DirectWrite/Direct2D replacement for the WPF color-only overlay.
// It keeps the existing BetterNCM HTTP protocol (127.0.0.1:62335) so the
// TaskbarLyricsColorOnly plugin can switch between renderers unchanged.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <dwmapi.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT kStateMessage = WM_APP + 1;
constexpr UINT_PTR kGeometryTimer = 1;
constexpr UINT kGeometryIntervalMs = 200;
constexpr uint16_t kOverlayPort = 62335;
constexpr wchar_t kTaskbarClass[] = L"Shell_TrayWnd";
constexpr char kVersion[] = "2.0.0";
constexpr float kActiveScale = 1.08f;
constexpr float kLayoutMaxWidth = 8192.0f;
constexpr float kLayoutMaxHeight = 4096.0f;

std::wstring g_logPath;
std::mutex g_logMutex;

std::wstring Utf8ToWide(const std::string &text) {
    if (text.empty()) return {};
    int count = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring result(static_cast<size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), count);
    return result;
}

void WriteLog(const std::wstring &message) {
    if (g_logPath.empty()) return;
    std::lock_guard<std::mutex> lock(g_logMutex);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t prefix[64]{};
    swprintf_s(prefix, L"%04u-%02u-%02u %02u:%02u:%02u.%03u ", st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring line = prefix + message + L"\r\n";
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return;
    std::string utf8(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.data(), static_cast<int>(line.size()), utf8.data(), bytes, nullptr, nullptr);
    HANDLE file = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(file);
}

std::wstring LowerAscii(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) {
        return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
    });
    return value;
}

// ---------------------------------------------------------------------------
// Minimal JSON reader for the fixed /state payload.
// ---------------------------------------------------------------------------

struct JsonValue {
    enum Kind { Null, Bool, Number, String } kind = Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
};

using JsonObject = std::unordered_map<std::string, JsonValue>;

class JsonParser {
public:
    explicit JsonParser(const std::string &text) : s_(text) {}

    bool Parse(JsonObject &out) {
        SkipWs();
        if (!ParseObject(out)) return false;
        SkipWs();
        return pos_ == s_.size();
    }

private:
    const std::string &s_;
    size_t pos_ = 0;

    void SkipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool Consume(char expected) {
        if (pos_ < s_.size() && s_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    static int HexValue(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static void AppendUtf8(std::string &out, unsigned cp) {
        if (cp <= 0x7F) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ReadHex4(unsigned &value) {
        if (pos_ + 4 > s_.size()) return false;
        value = 0;
        for (int i = 0; i < 4; ++i) {
            int h = HexValue(s_[pos_++]);
            if (h < 0) return false;
            value = (value << 4) | static_cast<unsigned>(h);
        }
        return true;
    }

    bool ParseString(std::string &out) {
        if (!Consume('"')) return false;
        out.clear();
        while (pos_ < s_.size()) {
            unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= s_.size()) return false;
            char escape = s_[pos_++];
            switch (escape) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    unsigned cp = 0;
                    if (!ReadHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= s_.size() &&
                        s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        size_t save = pos_;
                        pos_ += 2;
                        unsigned low = 0;
                        if (ReadHex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        } else {
                            pos_ = save;
                        }
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool ParseNumber(JsonValue &out) {
        size_t start = pos_;
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        bool digits = false;
        while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            ++pos_;
            digits = true;
        }
        if (!digits) return false;
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            bool frac = false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
                frac = true;
            }
            if (!frac) return false;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            bool expDigits = false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
                ++pos_;
                expDigits = true;
            }
            if (!expDigits) return false;
        }
        char *end = nullptr;
        double value = std::strtod(s_.c_str() + start, &end);
        if (end != s_.c_str() + pos_) return false;
        out.kind = JsonValue::Number;
        out.number = value;
        return true;
    }

    bool ParseContainer(char open) {
        char close = (open == '{') ? '}' : ']';
        ++pos_;
        SkipWs();
        if (Consume(close)) return true;
        for (;;) {
            SkipWs();
            if (open == '{') {
                std::string key;
                if (!ParseString(key)) return false;
                SkipWs();
                if (!Consume(':')) return false;
                SkipWs();
            }
            JsonValue ignored;
            if (!ParseValue(ignored)) return false;
            SkipWs();
            if (Consume(',')) continue;
            return Consume(close);
        }
    }

    bool ParseValue(JsonValue &out) {
        SkipWs();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '"') {
            out.kind = JsonValue::String;
            return ParseString(out.string);
        }
        if (c == '{' || c == '[') {
            out.kind = JsonValue::Null;
            return ParseContainer(c);
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return ParseNumber(out);
        if (s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out.kind = JsonValue::Bool;
            out.boolean = true;
            return true;
        }
        if (s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out.kind = JsonValue::Bool;
            out.boolean = false;
            return true;
        }
        if (s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            out.kind = JsonValue::Null;
            return true;
        }
        return false;
    }

    bool ParseObject(JsonObject &out) {
        SkipWs();
        if (!Consume('{')) return false;
        SkipWs();
        if (Consume('}')) return true;
        for (;;) {
            SkipWs();
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (!Consume(':')) return false;
            SkipWs();
            JsonValue value;
            if (!ParseValue(value)) return false;
            out[key] = std::move(value);
            SkipWs();
            if (Consume(',')) continue;
            return Consume('}');
        }
    }
};

const JsonValue *FindJson(const JsonObject &object, const char *key) {
    auto it = object.find(key);
    return (it == object.end()) ? nullptr : &it->second;
}

// ---------------------------------------------------------------------------
// Shared lyric state.
// ---------------------------------------------------------------------------

struct LyricState {
    std::wstring primary = L" ";
    std::wstring secondary = L" ";
    int activeOffset = -1;
    int activeLength = 0;
    int activeProgress = 0;
    int effect = 0;
    uint32_t colorPrimary = 0xFFFFFFFFu;
    uint32_t colorSecondary = 0xFFFFFFFFu;
    std::wstring fontFamily = L"yyb";
    double sizePrimary = 18.0;
    double sizeSecondary = 14.0;
    int weightPrimary = 500;
    int weightSecondary = 400;
    int slopePrimary = 0;
    int slopeSecondary = 0;
    double lineSpacing = 0.0;
};

std::mutex g_stateMutex;
LyricState g_state;
std::atomic<HWND> g_hwnd{nullptr};
std::atomic<bool> g_statePending{false};
std::atomic<uint64_t> g_renderCount{0};
std::atomic<uint64_t> g_taskbarAttachCount{0};
std::atomic<bool> g_taskbarOwned{false};
std::atomic<ULONGLONG> g_lastClientActivity{0};
bool g_leaseMode = false;

void UpdateState(const JsonObject &object) {
    std::lock_guard<std::mutex> lock(g_stateMutex);
    const JsonValue *value = nullptr;
    if ((value = FindJson(object, "primary")) && value->kind == JsonValue::String)
        g_state.primary = Utf8ToWide(value->string);
    if ((value = FindJson(object, "secondary")) && value->kind == JsonValue::String)
        g_state.secondary = Utf8ToWide(value->string);
    if ((value = FindJson(object, "activeOffset")) && value->kind == JsonValue::Number)
        g_state.activeOffset = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "activeLength")) && value->kind == JsonValue::Number)
        g_state.activeLength = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "activeProgress")) && value->kind == JsonValue::Number)
        g_state.activeProgress = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "effect")) && value->kind == JsonValue::Number)
        g_state.effect = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "colorPrimary")) && value->kind == JsonValue::Number)
        g_state.colorPrimary = static_cast<uint32_t>(static_cast<uint64_t>(std::llround(value->number)));
    if ((value = FindJson(object, "colorSecondary")) && value->kind == JsonValue::Number)
        g_state.colorSecondary = static_cast<uint32_t>(static_cast<uint64_t>(std::llround(value->number)));
    if ((value = FindJson(object, "fontFamily")) && value->kind == JsonValue::String)
        g_state.fontFamily = Utf8ToWide(value->string);
    if ((value = FindJson(object, "sizePrimary")) && value->kind == JsonValue::Number)
        g_state.sizePrimary = value->number;
    if ((value = FindJson(object, "sizeSecondary")) && value->kind == JsonValue::Number)
        g_state.sizeSecondary = value->number;
    if ((value = FindJson(object, "weightPrimary")) && value->kind == JsonValue::Number)
        g_state.weightPrimary = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "weightSecondary")) && value->kind == JsonValue::Number)
        g_state.weightSecondary = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "slopePrimary")) && value->kind == JsonValue::Number)
        g_state.slopePrimary = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "slopeSecondary")) && value->kind == JsonValue::Number)
        g_state.slopeSecondary = static_cast<int>(std::llround(value->number));
    if ((value = FindJson(object, "lineSpacing")) && value->kind == JsonValue::Number)
        g_state.lineSpacing = value->number;
}

LyricState SnapshotState() {
    std::lock_guard<std::mutex> lock(g_stateMutex);
    return g_state;
}

// ---------------------------------------------------------------------------
// Native renderer: DirectWrite layout + WIC/Direct2D + layered window.
// ---------------------------------------------------------------------------

class Renderer {
public:
    bool Initialize() {
        D2D1_FACTORY_OPTIONS options{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory),
                                     &options, reinterpret_cast<void **>(d2dFactory_.GetAddressOf())))) {
            return false;
        }
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown **>(dwriteFactory_.GetAddressOf())))) {
            return false;
        }
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    __uuidof(IWICImagingFactory),
                                    reinterpret_cast<void **>(wicFactory_.GetAddressOf())))) {
            return false;
        }
        return true;
    }

    bool Render(const LyricState &state, int width, int height, float scale, int x, int y, HWND hwnd) {
        if (width <= 0 || height <= 0) return false;
        if (!EnsureSurface(width, height)) return false;

        const D2D1_COLOR_F clear = D2D1::ColorF(0.f, 0.f, 0.f, 0.f);
        renderTarget_->BeginDraw();
        renderTarget_->SetTransform(D2D1::Matrix3x2F::Identity());
        renderTarget_->Clear(clear);
        renderTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

        if (state.effect > 0 && !state.primary.empty()) {
            DrawLyrics(state, width, height, scale);
        }

        HRESULT result = renderTarget_->EndDraw();
        if (FAILED(result)) {
            WriteLog(L"EndDraw failed");
            return false;
        }
        if (!CopyBitmap()) return false;
        if (!Present(hwnd, x, y, width, height)) return false;
        ++g_renderCount;
        return true;
    }

private:
    struct BaseCache {
        bool valid = false;
        std::wstring primary;
        std::wstring secondary;
        std::wstring family;
        float primaryPx = 0.f;
        float secondaryPx = 0.f;
        int weightPrimary = 0;
        int weightSecondary = 0;
        int slopePrimary = 0;
        int slopeSecondary = 0;
        ComPtr<IDWriteTextFormat> primaryFormat;
        ComPtr<IDWriteTextFormat> secondaryFormat;
        ComPtr<IDWriteTextFormat> activeFormat;
        ComPtr<IDWriteTextLayout> primaryLayout;
        ComPtr<IDWriteTextLayout> secondaryLayout;
        DWRITE_TEXT_METRICS primaryMetrics{};
        DWRITE_TEXT_METRICS secondaryMetrics{};
        float primaryBaseline = 0.f;
        float primaryInkLeft = 0.f;
        float primaryInkRight = 0.f;
        float secondaryInkLeft = 0.f;
        float secondaryInkRight = 0.f;
    };

    struct ActiveCache {
        bool valid = false;
        std::wstring text;
        int offset = -1;
        int length = 0;
        ComPtr<IDWriteTextLayout> baseLayout;
        ComPtr<IDWriteTextLayout> layout;
        DWRITE_TEXT_METRICS baseMetrics{};
        DWRITE_TEXT_METRICS metrics{};
        float baseBaseline = 0.f;
        float baseline = 0.f;
        float baseLeft = 0.f;
        float baseRight = 0.f;
        float baseInkLeft = 0.f;
        float baseInkRight = 0.f;
        float inkLeft = 0.f;
        float inkRight = 0.f;
    };

    ComPtr<ID2D1Factory> d2dFactory_;
    ComPtr<IDWriteFactory> dwriteFactory_;
    ComPtr<IWICImagingFactory> wicFactory_;
    ComPtr<IWICBitmap> wicBitmap_;
    ComPtr<ID2D1RenderTarget> renderTarget_;
    ComPtr<ID2D1SolidColorBrush> primaryBrush_;
    ComPtr<ID2D1SolidColorBrush> dimBrush_;
    ComPtr<ID2D1SolidColorBrush> secondaryBrush_;
    ComPtr<ID2D1SolidColorBrush> activeBrush_;
    ComPtr<ID2D1SolidColorBrush> shadowBrush_;
    ComPtr<ID2D1SolidColorBrush> transparentBrush_;
    HDC memoryDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HBITMAP oldBitmap_ = nullptr;
    void *dibBits_ = nullptr;
    int surfaceWidth_ = 0;
    int surfaceHeight_ = 0;
    BaseCache base_;
    ActiveCache active_;

    static D2D1_COLOR_F ToColor(uint32_t argb) {
        return D2D1::ColorF(
            static_cast<float>((argb >> 16) & 0xFF) / 255.f,
            static_cast<float>((argb >> 8) & 0xFF) / 255.f,
            static_cast<float>(argb & 0xFF) / 255.f,
            static_cast<float>((argb >> 24) & 0xFF) / 255.f);
    }

    static D2D1_COLOR_F WithAlpha(uint32_t argb, uint8_t alpha) {
        return D2D1::ColorF(
            static_cast<float>((argb >> 16) & 0xFF) / 255.f,
            static_cast<float>((argb >> 8) & 0xFF) / 255.f,
            static_cast<float>(argb & 0xFF) / 255.f,
            static_cast<float>(alpha) / 255.f);
    }

    bool EnsureSurface(int width, int height) {
        if (renderTarget_ && wicBitmap_ && surfaceWidth_ == width && surfaceHeight_ == height) return true;

        wicBitmap_.Reset();
        renderTarget_.Reset();
        primaryBrush_.Reset();
        dimBrush_.Reset();
        secondaryBrush_.Reset();
        activeBrush_.Reset();
        shadowBrush_.Reset();
        transparentBrush_.Reset();

        if (FAILED(wicFactory_->CreateBitmap(width, height, GUID_WICPixelFormat32bppPBGRA,
                                             WICBitmapCacheOnLoad, &wicBitmap_))) {
            return false;
        }
        D2D1_RENDER_TARGET_PROPERTIES props{};
        props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
        props.pixelFormat = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
        props.dpiX = 96.f;
        props.dpiY = 96.f;
        props.usage = D2D1_RENDER_TARGET_USAGE_NONE;
        props.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;
        if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicBitmap_.Get(), props, &renderTarget_))) {
            return false;
        }
        const D2D1_COLOR_F transparent = D2D1::ColorF(0.f, 0.f, 0.f, 0.f);
        if (FAILED(renderTarget_->CreateSolidColorBrush(transparent, &primaryBrush_)) ||
            FAILED(renderTarget_->CreateSolidColorBrush(transparent, &dimBrush_)) ||
            FAILED(renderTarget_->CreateSolidColorBrush(transparent, &secondaryBrush_)) ||
            FAILED(renderTarget_->CreateSolidColorBrush(transparent, &activeBrush_)) ||
            FAILED(renderTarget_->CreateSolidColorBrush(transparent, &shadowBrush_)) ||
            FAILED(renderTarget_->CreateSolidColorBrush(transparent, &transparentBrush_))) {
            return false;
        }

        if (!EnsureDib(width, height)) return false;
        surfaceWidth_ = width;
        surfaceHeight_ = height;
        return true;
    }

    bool EnsureDib(int width, int height) {
        if (!memoryDc_) memoryDc_ = CreateCompatibleDC(nullptr);
        if (!memoryDc_) return false;
        if (dib_) {
            if (oldBitmap_) SelectObject(memoryDc_, oldBitmap_);
            DeleteObject(dib_);
            dib_ = nullptr;
            oldBitmap_ = nullptr;
            dibBits_ = nullptr;
        }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        dib_ = CreateDIBSection(memoryDc_, &info, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
        if (!dib_ || !dibBits_) return false;
        oldBitmap_ = static_cast<HBITMAP>(SelectObject(memoryDc_, dib_));
        return true;
    }

    bool CopyBitmap() {
        WICRect rect{0, 0, surfaceWidth_, surfaceHeight_};
        ComPtr<IWICBitmapLock> lock;
        if (FAILED(wicBitmap_->Lock(&rect, WICBitmapLockRead, &lock)) || !lock) return false;
        UINT stride = 0;
        UINT size = 0;
        BYTE *source = nullptr;
        if (FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&size, &source)) || !source) return false;
        BYTE *destination = static_cast<BYTE *>(dibBits_);
        const int rowBytes = surfaceWidth_ * 4;
        for (int y = 0; y < surfaceHeight_; ++y) {
            std::memcpy(destination + y * rowBytes, source + y * stride, rowBytes);
        }
        return true;
    }

    bool Present(HWND hwnd, int x, int y, int width, int height) {
        POINT destination{x, y};
        SIZE size{width, height};
        POINT source{0, 0};
        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.BlendFlags = 0;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;
        return UpdateLayeredWindow(hwnd, nullptr, &destination, &size, memoryDc_, &source, 0, &blend, ULW_ALPHA) != FALSE;
    }

    bool CreateTextFormat(const std::wstring &family, float sizePx, int weight, int slope,
                          IDWriteTextFormat **out) {
        DWRITE_FONT_WEIGHT dwWeight = static_cast<DWRITE_FONT_WEIGHT>(std::max(1, std::min(999, weight)));
        DWRITE_FONT_STYLE dwStyle = static_cast<DWRITE_FONT_STYLE>(std::max(0, std::min(2, slope)));
        HRESULT hr = dwriteFactory_->CreateTextFormat(family.c_str(), nullptr, dwWeight, dwStyle,
                                                      DWRITE_FONT_STRETCH_NORMAL, sizePx, L"zh-CN", out);
        if (FAILED(hr)) {
            hr = dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, dwWeight, dwStyle,
                                                  DWRITE_FONT_STRETCH_NORMAL, sizePx, L"zh-CN", out);
        }
        return SUCCEEDED(hr) && *out != nullptr;
    }

    static bool GetFirstLineMetrics(IDWriteTextLayout *layout, DWRITE_TEXT_METRICS &metrics, float &baseline) {
        if (!layout || FAILED(layout->GetMetrics(&metrics)) || metrics.lineCount == 0) return false;
        std::vector<DWRITE_LINE_METRICS> lines(metrics.lineCount);
        UINT32 count = 0;
        if (FAILED(layout->GetLineMetrics(lines.data(), metrics.lineCount, &count)) || count == 0) return false;
        baseline = lines[0].baseline;
        return true;
    }

    bool CreateLayout(IDWriteTextFormat *format, const std::wstring &text, IDWriteTextLayout **out,
                      DWRITE_TEXT_METRICS &metrics, float &baseline) {
        if (!format || FAILED(dwriteFactory_->CreateTextLayout(
                                  text.c_str(), static_cast<UINT32>(text.size()), format,
                                  kLayoutMaxWidth, kLayoutMaxHeight, out)) ||
            !*out) {
            return false;
        }
        (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        (*out)->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        return GetFirstLineMetrics(*out, metrics, baseline);
    }

    static void GetInkBounds(IDWriteTextLayout *layout, float fallbackWidth, float &left, float &right) {
        left = 0.f;
        right = fallbackWidth;
        DWRITE_OVERHANG_METRICS overhang{};
        if (layout && SUCCEEDED(layout->GetOverhangMetrics(&overhang))) {
            DWRITE_TEXT_METRICS metrics{};
            const float layoutWidth = SUCCEEDED(layout->GetMetrics(&metrics)) && metrics.layoutWidth > 0.f
                ? metrics.layoutWidth : kLayoutMaxWidth;
            left = -overhang.left;
            right = layoutWidth + overhang.right;
            if (!(right > left)) {
                left = 0.f;
                right = fallbackWidth;
            }
        }
    }

    bool EnsureBase(const LyricState &state, float scale) {
        const float primaryPx = static_cast<float>(state.sizePrimary) * scale;
        const float secondaryPx = static_cast<float>(state.sizeSecondary) * scale;
        const std::wstring &family = state.fontFamily;
        if (base_.valid && base_.primary == state.primary && base_.secondary == state.secondary &&
            base_.family == family && base_.primaryPx == primaryPx && base_.secondaryPx == secondaryPx &&
            base_.weightPrimary == state.weightPrimary && base_.weightSecondary == state.weightSecondary &&
            base_.slopePrimary == state.slopePrimary && base_.slopeSecondary == state.slopeSecondary) {
            return true;
        }
        base_ = BaseCache{};
        active_ = ActiveCache{};
        base_.primary = state.primary;
        base_.secondary = state.secondary;
        base_.family = family;
        base_.primaryPx = primaryPx;
        base_.secondaryPx = secondaryPx;
        base_.weightPrimary = state.weightPrimary;
        base_.weightSecondary = state.weightSecondary;
        base_.slopePrimary = state.slopePrimary;
        base_.slopeSecondary = state.slopeSecondary;

        if (!CreateTextFormat(family, primaryPx, state.weightPrimary, state.slopePrimary,
                              &base_.primaryFormat) ||
            !CreateTextFormat(family, secondaryPx, state.weightSecondary, state.slopeSecondary,
                              &base_.secondaryFormat) ||
            !CreateTextFormat(family, primaryPx * kActiveScale, state.weightPrimary, state.slopePrimary,
                              &base_.activeFormat)) {
            return false;
        }
        const std::wstring secondaryText = state.secondary.empty() ? L" " : state.secondary;
        if (!CreateLayout(base_.primaryFormat.Get(), state.primary, &base_.primaryLayout,
                          base_.primaryMetrics, base_.primaryBaseline)) {
            return false;
        }
        GetInkBounds(base_.primaryLayout.Get(), base_.primaryMetrics.width,
                     base_.primaryInkLeft, base_.primaryInkRight);
        float secondaryBaseline = 0.f;
        if (!CreateLayout(base_.secondaryFormat.Get(), secondaryText, &base_.secondaryLayout,
                          base_.secondaryMetrics, secondaryBaseline)) {
            return false;
        }
        GetInkBounds(base_.secondaryLayout.Get(), base_.secondaryMetrics.width,
                     base_.secondaryInkLeft, base_.secondaryInkRight);
        base_.valid = true;
        return true;
    }

    bool EnsureActive(const LyricState &state, float scale) {
        if (state.effect <= 0 || state.activeOffset < 0 || state.activeLength <= 0 ||
            state.activeOffset + state.activeLength > static_cast<int>(state.primary.size())) {
            return false;
        }
        const std::wstring text = state.primary.substr(state.activeOffset, state.activeLength);
        if (active_.valid && active_.text == text && active_.offset == state.activeOffset &&
            active_.length == state.activeLength) {
            return true;
        }
        active_ = ActiveCache{};
        active_.text = text;
        active_.offset = state.activeOffset;
        active_.length = state.activeLength;
        if (!CreateLayout(base_.primaryFormat.Get(), text, &active_.baseLayout,
                          active_.baseMetrics, active_.baseBaseline)) {
            active_.valid = false;
            return false;
        }
        GetInkBounds(active_.baseLayout.Get(), active_.baseMetrics.width,
                     active_.baseInkLeft, active_.baseInkRight);
        if (!CreateLayout(base_.activeFormat.Get(), text, &active_.layout, active_.metrics, active_.baseline)) {
            active_.valid = false;
            return false;
        }
        GetInkBounds(active_.layout.Get(), active_.metrics.width, active_.inkLeft, active_.inkRight);

        UINT32 count = 0;
        HRESULT hr = base_.primaryLayout->HitTestTextRange(
            static_cast<UINT32>(state.activeOffset), static_cast<UINT32>(state.activeLength),
            0.f, 0.f, nullptr, 0, &count);
        if (hr != E_NOT_SUFFICIENT_BUFFER || count == 0) {
            active_.valid = false;
            return false;
        }
        std::vector<DWRITE_HIT_TEST_METRICS> ranges(count);
        UINT32 actual = 0;
        hr = base_.primaryLayout->HitTestTextRange(
            static_cast<UINT32>(state.activeOffset), static_cast<UINT32>(state.activeLength),
            0.f, 0.f, ranges.data(), count, &actual);
        if (FAILED(hr) || actual == 0) {
            active_.valid = false;
            return false;
        }
        float left = ranges[0].left;
        float right = ranges[0].left + ranges[0].width;
        for (UINT32 i = 1; i < actual; ++i) {
            left = std::min(left, ranges[i].left);
            right = std::max(right, ranges[i].left + ranges[i].width);
        }
        active_.baseLeft = left;
        active_.baseRight = right;
        active_.valid = true;
        (void)scale;
        return true;
    }

    void DrawLyrics(const LyricState &state, int width, int height, float scale) {
        if (!EnsureBase(state, scale)) return;
        const float spacingPx = static_cast<float>(state.lineSpacing) * scale;
        float margin = (static_cast<float>(height) - base_.primaryMetrics.height -
                        base_.secondaryMetrics.height - spacingPx) / 2.f;
        if (margin < 0.f) margin = 0.f;
        const float primaryX = (static_cast<float>(width) - base_.primaryMetrics.width) / 2.f;
        const float primaryInkCenter = primaryX + (base_.primaryInkLeft + base_.primaryInkRight) / 2.f;
        const float secondaryInkCenter = (base_.secondaryInkLeft + base_.secondaryInkRight) / 2.f;
        const float secondaryX = primaryInkCenter - secondaryInkCenter;
        const bool active = EnsureActive(state, scale);

        const uint8_t baseAlpha = static_cast<uint8_t>((state.colorPrimary >> 24) & 0xFF);
        const uint8_t dimmedAlpha = active ? static_cast<uint8_t>(std::min<int>(baseAlpha, 128)) : baseAlpha;
        dimBrush_->SetColor(WithAlpha(state.colorPrimary, dimmedAlpha));
        primaryBrush_->SetColor(ToColor(state.colorPrimary));
        activeBrush_->SetColor(ToColor(state.colorPrimary));
        secondaryBrush_->SetColor(ToColor(state.colorSecondary));
        shadowBrush_->SetColor(D2D1::ColorF(0.f, 0.f, 0.f, 20.f / 255.f));
        transparentBrush_->SetColor(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));

        const D2D1_POINT_2F primaryOrigin{primaryX, margin};
        const D2D1_POINT_2F secondaryOrigin{secondaryX, margin + base_.primaryMetrics.height + spacingPx};
        const D2D1_DRAW_TEXT_OPTIONS options = static_cast<D2D1_DRAW_TEXT_OPTIONS>(
            D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);

        if (active) {
            const DWRITE_TEXT_RANGE range{
                static_cast<UINT32>(state.activeOffset), static_cast<UINT32>(state.activeLength)};
            base_.primaryLayout->SetDrawingEffect(transparentBrush_.Get(), range);
            renderTarget_->DrawTextLayout(primaryOrigin, base_.primaryLayout.Get(), dimBrush_.Get(), options);
            base_.primaryLayout->SetDrawingEffect(nullptr, range);
        } else {
            renderTarget_->DrawTextLayout(primaryOrigin, base_.primaryLayout.Get(), primaryBrush_.Get(), options);
        }
        renderTarget_->DrawTextLayout(secondaryOrigin, base_.secondaryLayout.Get(), secondaryBrush_.Get(), options);

        if (active) {
            // The old WPF implementation centres the enlarged word on the
            // actual ink bounds of the range in the normal-size layout. Hit
            // test metrics describe glyph advance boxes, which differ from
            // ink (most visibly on italics and asymmetric glyphs).
            const float rangeInkCenter = active_.baseLeft +
                (active_.baseInkLeft + active_.baseInkRight) / 2.f;
            const float center = primaryX + rangeInkCenter;
            const float activeX = center - (active_.inkLeft + active_.inkRight) / 2.f;
            const float activeY = margin + base_.primaryBaseline - active_.baseline;
            renderTarget_->DrawTextLayout({activeX, activeY + scale}, active_.layout.Get(), shadowBrush_.Get(), options);
            renderTarget_->DrawTextLayout({activeX, activeY}, active_.layout.Get(), activeBrush_.Get(), options);
        }
    }
};

// ---------------------------------------------------------------------------
// HTTP state server. Supports only the endpoints used by the existing plugin.
// ---------------------------------------------------------------------------

bool SendAll(SOCKET socket, const char *data, size_t length) {
    size_t sent = 0;
    while (sent < length) {
        int n = send(socket, data + sent, static_cast<int>(length - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

std::string LowerAsciiCopy(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

class StateServer {
public:
    bool Start() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
        listenSocket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listenSocket_ == INVALID_SOCKET) return false;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(kOverlayPort);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(listenSocket_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == SOCKET_ERROR) {
            closesocket(listenSocket_);
            listenSocket_ = INVALID_SOCKET;
            return false;
        }
        if (listen(listenSocket_, SOMAXCONN) == SOCKET_ERROR) {
            closesocket(listenSocket_);
            listenSocket_ = INVALID_SOCKET;
            return false;
        }
        std::thread([this] { AcceptLoop(); }).detach();
        return true;
    }

private:
    SOCKET listenSocket_ = INVALID_SOCKET;

    void AcceptLoop() {
        for (;;) {
            SOCKET client = accept(listenSocket_, nullptr, nullptr);
            if (client == INVALID_SOCKET) break;
            std::thread([client] { ServeClient(client); }).detach();
        }
    }

    static bool ReceiveMore(SOCKET socket, std::string &buffer) {
        char chunk[4096];
        int n = recv(socket, chunk, sizeof(chunk), 0);
        if (n <= 0) return false;
        buffer.append(chunk, static_cast<size_t>(n));
        return buffer.size() <= 1024 * 1024;
    }

    static void ServeClient(SOCKET socket) {
        DWORD timeout = 60000;
        setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout), sizeof(timeout));
        std::string buffer;
        for (;;) {
            size_t headerEnd = std::string::npos;
            while ((headerEnd = buffer.find("\r\n\r\n")) == std::string::npos) {
                if (!ReceiveMore(socket, buffer)) {
                    closesocket(socket);
                    return;
                }
                if (buffer.size() > 64 * 1024) {
                    closesocket(socket);
                    return;
                }
            }
            const size_t bodyStart = headerEnd + 4;
            const std::string headers = buffer.substr(0, headerEnd);
            const std::string lowerHeaders = LowerAsciiCopy(headers);
            size_t contentLength = 0;
            const std::string lengthKey = "content-length:";
            size_t lengthPos = lowerHeaders.find(lengthKey);
            if (lengthPos != std::string::npos) {
                size_t lineEnd = lowerHeaders.find("\r\n", lengthPos);
                std::string line = lowerHeaders.substr(lengthPos + lengthKey.size(),
                    (lineEnd == std::string::npos ? lowerHeaders.size() : lineEnd) - lengthPos - lengthKey.size());
                try { contentLength = static_cast<size_t>(std::stoull(line)); } catch (...) { contentLength = 0; }
            }
            if (contentLength > 1024 * 1024) {
                closesocket(socket);
                return;
            }
            while (buffer.size() < bodyStart + contentLength) {
                if (!ReceiveMore(socket, buffer)) {
                    closesocket(socket);
                    return;
                }
            }
            const std::string body = buffer.substr(bodyStart, contentLength);
            buffer.erase(0, bodyStart + contentLength);

            size_t firstLineEnd = headers.find("\r\n");
            std::string firstLine = headers.substr(0, firstLineEnd);
            size_t s1 = firstLine.find(' ');
            size_t s2 = (s1 == std::string::npos) ? std::string::npos : firstLine.find(' ', s1 + 1);
            std::string method = (s1 == std::string::npos) ? "" : firstLine.substr(0, s1);
            std::string path = (s1 == std::string::npos || s2 == std::string::npos)
                ? "" : firstLine.substr(s1 + 1, s2 - s1 - 1);
            size_t query = path.find('?');
            if (query != std::string::npos) path.resize(query);

            int status = 404;
            std::string responseBody = "{\"error\":\"not found\"}";
            if (method == "OPTIONS") {
                status = 204;
                responseBody.clear();
            } else if (method == "POST" && path == "/state") {
                JsonObject object;
                JsonParser parser(body);
                if (parser.Parse(object)) {
                    UpdateState(object);
                    g_lastClientActivity.store(GetTickCount64());
                    HWND hwnd = g_hwnd.load();
                    if (hwnd) {
                        g_statePending.store(true);
                        PostMessageW(hwnd, kStateMessage, 0, 0);
                    }
                    status = 200;
                    responseBody = "{\"ok\":true}";
                } else {
                    status = 400;
                    responseBody = "{\"error\":\"bad json\"}";
                }
            } else if (method == "GET" && path == "/health") {
                g_lastClientActivity.store(GetTickCount64());
                status = 200;
                responseBody = "{\"ok\":true,\"service\":\"TaskbarLyricsColorOnly\",\"pid\":" +
                    std::to_string(GetCurrentProcessId()) + ",\"renders\":" +
                    std::to_string(g_renderCount.load()) + ",\"taskbarOwned\":" +
                    (g_taskbarOwned.load() ? "true" : "false") + ",\"taskbarAttachCount\":" +
                    std::to_string(g_taskbarAttachCount.load()) + ",\"version\":\"" +
                    std::string(kVersion) + "\",\"lease\":" +
                    (g_leaseMode ? "true" : "false") + "}";
            } else if (method == "POST" && path != "/state") {
                status = 404;
            } else if (method == "GET" && path != "/health") {
                status = 404;
            } else if (method != "POST" && method != "GET" && method != "OPTIONS") {
                status = 405;
                responseBody = "{\"error\":\"method not allowed\"}";
            }

            const char *reason = status == 200 ? "OK" : status == 204 ? "No Content" :
                status == 400 ? "Bad Request" : status == 405 ? "Method Not Allowed" : "Not Found";
            const bool close = lowerHeaders.find("connection: close") != std::string::npos;
            std::string response = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n" +
                "Content-Type: application/json; charset=utf-8\r\n" +
                "Content-Length: " + std::to_string(responseBody.size()) + "\r\n" +
                "Access-Control-Allow-Origin: *\r\n" +
                "Access-Control-Allow-Headers: *\r\n" +
                "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n" +
                "Cache-Control: no-store\r\n" +
                "Connection: " + (close ? "close" : "keep-alive") + "\r\n\r\n" + responseBody;
            if (!SendAll(socket, response.data(), response.size()) || close) {
                closesocket(socket);
                return;
            }
        }
    }
};

// ---------------------------------------------------------------------------
// Overlay window and fullscreen detection.
// ---------------------------------------------------------------------------

RECT g_lastTargetRect{};
bool g_hasLastTargetRect = false;
RECT g_appliedRect{};
bool g_hasAppliedRect = false;
bool g_overlayShown = false;
ULONGLONG g_lastTopmostAt = 0;
UINT g_taskbarCreatedMessage = 0;
HWND g_observedOwner = nullptr;
int g_reattachFailures = 0;
bool g_shutdownRequested = false;

std::wstring ProcessNameForWindow(HWND hwnd) {
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    if (processId == 0) return {};
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) return {};
    wchar_t path[32768]{};
    DWORD length = static_cast<DWORD>(std::size(path));
    std::wstring name;
    if (QueryFullProcessImageNameW(process, 0, path, &length)) {
        std::wstring full(path, length);
        size_t slash = full.find_last_of(L"\\/");
        name = (slash == std::wstring::npos) ? full : full.substr(slash + 1);
        name = LowerAscii(name);
    }
    CloseHandle(process);
    return name;
}

bool IsShellProcess(const std::wstring &name) {
    return name == L"explorer.exe" ||
        name == L"startmenuexperiencehost.exe" ||
        name == L"searchhost.exe" ||
        name == L"searchapp.exe" ||
        name == L"shellexperiencehost.exe" ||
        name == L"textinputhost.exe";
}

bool IsForegroundFullscreen() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    const std::wstring processName = ProcessNameForWindow(foreground);
    if (processName.empty()) return false;
    if (IsShellProcess(processName)) return false;

    RECT windowRect{};
    if (!GetWindowRect(foreground, &windowRect)) return false;
    RECT effective = windowRect;
    bool usedDwm = false;
    RECT extended{};
    if (SUCCEEDED(DwmGetWindowAttribute(foreground, DWMWA_EXTENDED_FRAME_BOUNDS, &extended, sizeof(extended))) &&
        extended.right > extended.left && extended.bottom > extended.top) {
        effective = extended;
        usedDwm = true;
    }
    if (!usedDwm) {
        LONG_PTR style = GetWindowLongPtrW(foreground, GWL_STYLE);
        const bool hasCaption = (style & WS_CAPTION) == WS_CAPTION;
        const bool hasThickFrame = (style & WS_THICKFRAME) == WS_THICKFRAME;
        if (hasCaption && hasThickFrame) return false;
    }
    HMONITOR monitor = MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
    if (!monitor) return false;
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return false;
    constexpr LONG tolerance = 2;
    return effective.left <= info.rcMonitor.left + tolerance &&
        effective.top <= info.rcMonitor.top + tolerance &&
        effective.right >= info.rcMonitor.right - tolerance &&
        effective.bottom >= info.rcMonitor.bottom - tolerance;
}

bool SameRect(const RECT &a, const RECT &b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

void EnsureTaskbarAttachment(HWND hwnd) {
    HWND taskbar = FindWindowW(kTaskbarClass, nullptr);
    if (!taskbar || !IsWindow(taskbar)) {
        g_taskbarOwned.store(false);
        g_reattachFailures = 0;
        return;
    }
    HWND owner = GetWindow(hwnd, GW_OWNER);
    if (owner == taskbar) {
        g_reattachFailures = 0;
        if (!g_taskbarOwned.exchange(true)) {
            g_taskbarAttachCount.fetch_add(1);
            if (g_observedOwner != taskbar) {
                g_observedOwner = taskbar;
                WriteLog(L"Overlay attached to taskbar");
            }
        }
        return;
    }

    SetLastError(ERROR_SUCCESS);
    SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(taskbar));
    const DWORD error = GetLastError();
    const HWND newOwner = GetWindow(hwnd, GW_OWNER);
    const bool attached = newOwner == taskbar;
    g_taskbarOwned.store(attached);
    if (attached) {
        g_reattachFailures = 0;
        g_taskbarAttachCount.fetch_add(1);
        if (g_observedOwner != taskbar) {
            g_observedOwner = taskbar;
            WriteLog(L"Overlay attached to taskbar");
        }
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    } else {
        ++g_reattachFailures;
        if (g_reattachFailures == 1 && error != ERROR_SUCCESS) {
            WriteLog(L"SetWindowLongPtr GWLP_HWNDPARENT failed, win32=" + std::to_wstring(error));
        }
    }
}

using GetDpiForWindowFn = UINT(WINAPI *)(HWND);
GetDpiForWindowFn g_getDpiForWindow = nullptr;

UINT WindowDpi(HWND hwnd) {
    if (g_getDpiForWindow && hwnd) {
        UINT dpi = g_getDpiForWindow(hwnd);
        if (dpi > 0) return dpi;
    }
    return 96;
}

LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    static Renderer *renderer = nullptr;
    if (g_taskbarCreatedMessage != 0 && message == g_taskbarCreatedMessage) {
        EnsureTaskbarAttachment(hwnd);
        return 0;
    }
    switch (message) {
        case WM_CREATE: {
            auto *create = reinterpret_cast<LPCREATESTRUCTW>(lParam);
            renderer = static_cast<Renderer *>(create->lpCreateParams);
            g_hwnd.store(hwnd);
            EnsureTaskbarAttachment(hwnd);
            SetTimer(hwnd, kGeometryTimer, kGeometryIntervalMs, nullptr);
            return 0;
        }
        case kStateMessage: {
            if (g_overlayShown && g_hasAppliedRect) {
                RECT rect = g_appliedRect;
                HWND target = FindWindowW(L"taskbar_lyrics", nullptr);
                const float scale = static_cast<float>(WindowDpi(target ? target : hwnd)) / 96.f;
                const int width = rect.right - rect.left;
                const int height = rect.bottom - rect.top;
                if (width > 0 && height > 0) {
                    const LyricState state = SnapshotState();
                    if (renderer && renderer->Render(state, width, height, scale,
                                                     rect.left, rect.top, hwnd)) {
                        g_statePending.store(false);
                        g_lastTopmostAt = GetTickCount64();
                    }
                }
            }
            return 0;
        }
        case WM_TIMER: {
            if (wParam != kGeometryTimer || !renderer) return 0;
            if (g_leaseMode &&
                GetTickCount64() - g_lastClientActivity.load() > 10000) {
                WriteLog(L"Client lease expired");
                g_shutdownRequested = true;
                DestroyWindow(hwnd);
                return 0;
            }
            EnsureTaskbarAttachment(hwnd);
            if (!g_taskbarOwned.load() && g_reattachFailures >= 5) {
                // The window can lose its owner if the shell tears down its
                // taskbar window, and SetWindowLongPtr may refuse to restore
                // it on a window that has already been reparented by the
                // system. Recreate the top-level window with Shell_TrayWnd
                // as the creation-time owner so it becomes attached again.
                WriteLog(L"Recreating overlay window to restore taskbar ownership");
                DestroyWindow(hwnd);
                return 0;
            }
            HWND target = FindWindowW(L"taskbar_lyrics", nullptr);
            if (!target || IsForegroundFullscreen()) {
                if (g_overlayShown) {
                    ShowWindow(hwnd, SW_HIDE);
                    g_overlayShown = false;
                }
                return 0;
            }
            RECT rect{};
            if (IsWindowVisible(target) && GetWindowRect(target, &rect)) {
                g_lastTargetRect = rect;
                g_hasLastTargetRect = true;
            } else if (g_hasLastTargetRect) {
                rect = g_lastTargetRect;
            } else {
                return 0;
            }
            const int width = rect.right - rect.left;
            const int height = rect.bottom - rect.top;
            if (width <= 0 || height <= 0) return 0;

            bool needRender = !g_overlayShown || g_statePending.exchange(false);
            if (!g_hasAppliedRect || !SameRect(rect, g_appliedRect)) {
                g_appliedRect = rect;
                g_hasAppliedRect = true;
                needRender = true;
            }
            if (!g_overlayShown) needRender = true;

            if (needRender) {
                const float scale = static_cast<float>(WindowDpi(target)) / 96.f;
                const LyricState state = SnapshotState();
                if (renderer->Render(state, width, height, scale, rect.left, rect.top, hwnd)) {
                    if (!g_overlayShown) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                    g_overlayShown = true;
                    g_lastTopmostAt = GetTickCount64();
                }
            } else {
                const ULONGLONG now = GetTickCount64();
                if (now - g_lastTopmostAt >= 1500) {
                    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                    g_lastTopmostAt = now;
                }
            }
            return 0;
        }
        case WM_DESTROY:
            KillTimer(hwnd, kGeometryTimer);
            g_hwnd.store(nullptr);
            g_taskbarOwned.store(false);
            g_overlayShown = false;
            g_hasAppliedRect = false;
            g_reattachFailures = 0;
            PostQuitMessage(0);
            return 0;
        case WM_GETOBJECT:
            // Do not expose an accessibility provider. Explorer walks the
            // taskbar's UIA tree; a synchronous cross-process query into this
            // renderer could deadlock the taskbar and make Explorer hang.
            return 0;
        case WM_NCHITTEST:
            return HTTRANSPARENT;
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        default:
            return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

bool EnablePerMonitorDpi() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using Fn = BOOL(WINAPI *)(HANDLE);
        auto setContext = reinterpret_cast<Fn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (setContext && setContext(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)))) return true;
    }
    using SetDpiAware = BOOL(WINAPI *)();
    auto setAware = reinterpret_cast<SetDpiAware>(GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                                "SetProcessDPIAware"));
    if (setAware) return setAware() != FALSE;
    return false;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    (void)showCommand;
    wchar_t modulePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, modulePath, MAX_PATH);
    std::wstring path(modulePath);
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) path.resize(slash + 1);
    g_logPath = path + L"overlay-native.log";

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"TaskbarLyricsColorOnlyOverlay_Mutex");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    const std::wstring commandLine = GetCommandLineW();
    g_leaseMode = commandLine.find(L"--lease") != std::wstring::npos;
    g_lastClientActivity.store(GetTickCount64());
    EnablePerMonitorDpi();
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        WriteLog(L"CoInitializeEx failed");
        return 1;
    }

    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        g_getDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(GetProcAddress(user32, "GetDpiForWindow"));
    }

    Renderer renderer;
    if (!renderer.Initialize()) {
        WriteLog(L"Renderer initialization failed");
        CoUninitialize();
        return 1;
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = OverlayWndProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"TaskbarLyricsNativeOverlay";
    if (!RegisterClassExW(&windowClass)) {
        WriteLog(L"RegisterClassExW failed");
        CoUninitialize();
        return 1;
    }
    g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
    const auto createOverlayWindow = [&]() -> HWND {
        HWND taskbar = FindWindowW(kTaskbarClass, nullptr);
        return CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
            windowClass.lpszClassName, L"TaskbarLyricsColorOverlay", WS_POPUP,
            0, 0, 1, 1, taskbar, nullptr, instance, &renderer);
    };
    HWND hwnd = createOverlayWindow();
    if (!hwnd) {
        WriteLog(L"CreateWindowExW failed, win32=" + std::to_wstring(GetLastError()));
        CoUninitialize();
        return 1;
    }
    StateServer server;
    if (!server.Start()) WriteLog(L"State server failed to bind port 62335");
    WriteLog(L"Native overlay loaded");

    for (;;) {
        MSG message{};
        const BOOL result = GetMessageW(&message, nullptr, 0, 0);
        if (result == 0) {
            if (g_shutdownRequested) break;
            // The shell may destroy the taskbar owner, taking our window with
            // it. Keep the process and HTTP server alive and recreate the
            // window with the new Shell_TrayWnd as its creation-time owner.
            WriteLog(L"Overlay window destroyed unexpectedly; recreating");
            while (!g_shutdownRequested) {
                if (createOverlayWindow()) break;
                WriteLog(L"CreateWindowExW retry failed, win32=" + std::to_wstring(GetLastError()));
                Sleep(250);
            }
            if (g_shutdownRequested) break;
            continue;
        }
        if (result == -1) break;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    CoUninitialize();
    return 0;
}
