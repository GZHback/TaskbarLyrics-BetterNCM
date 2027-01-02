#pragma once
#include <d3d11.h>
#include <d2d1.h>
#include <d2d1effects.h>
#include <dwrite.h>
#include <dcomp.h>
#include <dxgi.h>
#include <wrl/client.h>
#include <chrono>
#include <string>
#include "Config.h"
#include "Lyrics.h"

class Renderer {
private:
    struct LyricGroup {
        std::wstring primary{L" "};
        std::wstring secondary{L" "};

        bool operator==(const LyricGroup &) const = default;
    };

    Microsoft::WRL::ComPtr<ID3D11Device> d3dDevice{};
    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory{};
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice{};
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dRenderTarget{};
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> d2dBitmap{};
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory{};
    Microsoft::WRL::ComPtr<IDXGIFactory2> dxgiFactory{};
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice{};
    Microsoft::WRL::ComPtr<IDXGISwapChain1> dxgiSwapChain{};
    Microsoft::WRL::ComPtr<IDXGISurface1> dxgiSurface{};
    Microsoft::WRL::ComPtr<IDCompositionDevice> dcompDevice{};
    Microsoft::WRL::ComPtr<IDCompositionTarget> dcompTarget{};
    Microsoft::WRL::ComPtr<IDCompositionVisual> dcompVisual{};
    LyricGroup previousLyrics{};
    LyricGroup currentLyrics{};
    // 持久化歌词渲染器：复用 glow 位图、D2D 设备上下文、模糊效果与文本格式，
    // 避免每帧重建造成的 D3D/D2D 资源抖动和内存占用上升。
    Lyrics lyrics{};
    std::chrono::steady_clock::time_point transitionStart{};
    bool lyricsInitialized = false;
    bool animating = false;
    float direction = 1.f;
    HWND window = nullptr;
    UINT renderWidth = 0;
    UINT renderHeight = 0;
    UINT renderDpi = 96;
    ULONGLONG lastRecoverAt = 0;

    static constexpr auto transitionDuration = std::chrono::milliseconds(260);
    static constexpr auto transitionDistance = 10.f;

    void initializeDirectX() {
        D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,
            0,
            D3D11_SDK_VERSION,
            &this->d3dDevice,
            nullptr,
            nullptr
        );
        this->d3dDevice.As(&this->dxgiDevice);
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&this->d2dFactory));
        if (this->d2dFactory && this->dxgiDevice) {
            this->d2dFactory->CreateDevice(this->dxgiDevice.Get(), &this->d2dDevice);
        }
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(this->dwriteFactory), &this->dwriteFactory);
    }

    void initializeSwapChain() {
        constexpr auto desc = DXGI_SWAP_CHAIN_DESC1{
            .Width = 1,
            .Height = 1,
            .Format = DXGI_FORMAT_B8G8R8A8_UNORM,
            .SampleDesc{.Count = 1},
            .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
            .BufferCount = 2,
            .SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL,
            .AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED,
        };
        CreateDXGIFactory(IID_PPV_ARGS(&this->dxgiFactory));
        this->dxgiFactory->CreateSwapChainForComposition(this->dxgiDevice.Get(), &desc, nullptr, &this->dxgiSwapChain);
    }

    void initializeComposition(const HWND hwnd) {
        DCompositionCreateDevice(this->dxgiDevice.Get(), IID_PPV_ARGS(&this->dcompDevice));
        this->dcompDevice->CreateTargetForHwnd(hwnd, false, &this->dcompTarget);
        this->dcompDevice->CreateVisual(&this->dcompVisual);
        this->dcompVisual->SetContent(this->dxgiSwapChain.Get());
        this->dcompTarget->SetRoot(this->dcompVisual.Get());
    }

    bool createRenderTarget() {
        this->lyrics.resetCache();
        this->dxgiSurface.Reset();
        this->d2dBitmap.Reset();
        this->d2dRenderTarget.Reset();
        if (!this->dxgiSwapChain || !this->d2dDevice || this->renderWidth == 0 || this->renderHeight == 0) {
            return false;
        }
        if (FAILED(this->dxgiSwapChain->GetBuffer(0, IID_PPV_ARGS(&this->dxgiSurface))) || !this->dxgiSurface) {
            return false;
        }
        Microsoft::WRL::ComPtr<ID2D1DeviceContext> context{};
        if (FAILED(this->d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &context)) || !context) {
            return false;
        }
        const auto props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            (float)this->renderDpi,
            (float)this->renderDpi
        );
        if (FAILED(context->CreateBitmapFromDxgiSurface(this->dxgiSurface.Get(), &props, &this->d2dBitmap)) || !this->d2dBitmap) {
            return false;
        }
        context->SetTarget(this->d2dBitmap.Get());
        this->d2dRenderTarget = context;
        return true;
    }

public:
    void onCreate(const HWND hwnd) {
        this->window = hwnd;
        this->initializeDirectX();
        this->initializeSwapChain();
        this->initializeComposition(hwnd);
        // 提前绑定 DWrite 工厂，供首次布局前测量文字宽度
        this->lyrics.bind(nullptr, this->d2dDevice.Get(), this->dwriteFactory.Get());
    }

    void onSize(const UINT width, const UINT height, const UINT dpi) {
        if (width == 0 || height == 0 || !this->dxgiSwapChain || !this->d2dDevice) {
            return;
        }
        this->renderWidth = width;
        this->renderHeight = height;
        this->renderDpi = dpi;
        this->lyrics.resetCache();
        this->dxgiSurface.Reset();
        this->d2dBitmap.Reset();
        this->d2dRenderTarget.Reset();
        if (SUCCEEDED(this->dxgiSwapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0))) {
            this->createRenderTarget();
        }
    }

    bool startTransition() {
        const auto snapshot = getConfigSnapshot();
        const auto nextLyrics = LyricGroup{
            .primary = snapshot.lyric_primary,
            .secondary = snapshot.lyric_secondary
        };

        if (!this->lyricsInitialized) {
            this->currentLyrics = nextLyrics;
            this->lyricsInitialized = true;
            return false;
        }
        if (nextLyrics == this->currentLyrics) {
            return false;
        }

        this->previousLyrics = this->currentLyrics;
        this->currentLyrics = nextLyrics;
        this->direction = -this->direction;
        this->transitionStart = std::chrono::steady_clock::now();
        this->animating = true;
        return true;
    }

    bool isAnimating() const {
        return this->animating;
    }

    struct LyricsWidths {
        float primary = 0.f;
        float secondary = 0.f;
        float previousPrimary = 0.f;
        float previousSecondary = 0.f;
        bool hasPrevious = false;
    };

    /** 当前行（含过渡中的上一行）主 / 副歌词实际内容宽度，单位 DIP */
    LyricsWidths measureLyricsWidthsDip() {
        const auto snapshot = getConfigSnapshot();
        LyricsWidths widths{};
        this->lyrics.measureWidths(
            snapshot.lyric_primary,
            snapshot.lyric_secondary,
            widths.primary,
            widths.secondary
        );
        if (this->animating) {
            widths.hasPrevious = true;
            this->lyrics.measureWidths(
                this->previousLyrics.primary,
                this->previousLyrics.secondary,
                widths.previousPrimary,
                widths.previousSecondary
            );
        }
        return widths;
    }

    void onPaint() {
        if ((!this->d2dRenderTarget && !this->createRenderTarget()) || !this->dxgiSwapChain || !this->dcompDevice) {
            this->animating = false;
            return;
        }
        if (!this->lyricsInitialized) {
            const auto snapshot = getConfigSnapshot();
            this->currentLyrics = {
                .primary = snapshot.lyric_primary,
                .secondary = snapshot.lyric_secondary
            };
            this->lyricsInitialized = true;
        }

        this->lyrics.bind(
            this->d2dRenderTarget.Get(),
            this->d2dDevice.Get(),
            this->dwriteFactory.Get()
        );
        this->d2dRenderTarget->BeginDraw();
        this->d2dRenderTarget->Clear();

        if (this->animating) {
            const auto elapsed = std::chrono::steady_clock::now() - this->transitionStart;
            auto progress = std::chrono::duration<float>(elapsed).count() /
                std::chrono::duration<float>(transitionDuration).count();
            if (progress >= 1.f) {
                progress = 1.f;
                this->animating = false;
            }

            const auto remaining = 1.f - progress;
            const auto eased = 1.f - remaining * remaining * remaining;
            this->lyrics.onDraw(
                this->previousLyrics.primary,
                this->previousLyrics.secondary,
                1.f - eased,
                -this->direction * transitionDistance * eased,
                -2.f * eased
            );
            this->lyrics.onDraw(
                this->currentLyrics.primary,
                this->currentLyrics.secondary,
                eased,
                this->direction * transitionDistance * (1.f - eased),
                2.f * (1.f - eased)
            );
        } else {
            this->lyrics.onDraw(this->currentLyrics.primary, this->currentLyrics.secondary);
        }

        const auto drawResult = this->d2dRenderTarget->EndDraw();
        if (FAILED(drawResult)) {
            this->animating = false;
            // 限制失败恢复频率，避免 EndDraw 持续失败时陷入
            // createRenderTarget + InvalidateRect 的高频死循环拖死桌面
            const auto now = GetTickCount64();
            if (now - this->lastRecoverAt >= 1000) {
                this->lastRecoverAt = now;
                if (this->createRenderTarget() && this->window != nullptr) {
                    InvalidateRect(this->window, nullptr, false);
                }
            }
            return;
        }
        this->dxgiSwapChain->Present(1, 0);
        this->dcompDevice->Commit();
    }
};
