#pragma once
#include <algorithm>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <string>
#include "Config.h"

// CLSID_D2D1GaussianBlur，避免依赖 initguid.h 的单一定义位置。
static const GUID CLSID_D2D1GaussianBlurLocal = {
    0x3f29c917, 0x2d1, 0x4f8b, {0xa7, 0xd3, 0x66, 0xc6, 0x2c, 0x3f, 0x0e, 0x1b}
};

class Lyrics {
private:
    ID2D1DeviceContext *render = nullptr;
    ID2D1Device *device = nullptr;
    IDWriteFactory *dwrite = nullptr;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> glowContext{};
    Microsoft::WRL::ComPtr<ID2D1Bitmap> glowBitmap{};
    Microsoft::WRL::ComPtr<ID2D1Effect> glowBlurSoft{};
    Microsoft::WRL::ComPtr<ID2D1Effect> glowBlurTight{};
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format1{};
    Microsoft::WRL::ComPtr<IDWriteTextFormat> format2{};
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout1{};
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout2{};
    DWRITE_TEXT_METRICS metrics1{};
    DWRITE_TEXT_METRICS metrics2{};
    std::wstring formatKey{};

    std::wstring formatKeyFor(const Config &snapshot, const std::wstring &fontFamily) const {
        return fontFamily
            + L"|" + std::to_wstring(snapshot.weight_primary)
            + L"|" + std::to_wstring((int)snapshot.slope_primary)
            + L"|" + std::to_wstring(snapshot.size_primary)
            + L"|" + std::to_wstring(snapshot.weight_secondary)
            + L"|" + std::to_wstring((int)snapshot.slope_secondary)
            + L"|" + std::to_wstring(snapshot.size_secondary);
    }

    bool createFormats(const Config &snapshot, const std::wstring &fontFamily) {
        this->format1.Reset();
        this->format2.Reset();
        const auto ok = SUCCEEDED(this->dwrite->CreateTextFormat(
            fontFamily.data(),
            nullptr,
            snapshot.weight_primary,
            snapshot.slope_primary,
            DWRITE_FONT_STRETCH_NORMAL,
            (float)snapshot.size_primary,
            L"zh-CN",
            &this->format1
        )) && SUCCEEDED(this->dwrite->CreateTextFormat(
            fontFamily.data(),
            nullptr,
            snapshot.weight_secondary,
            snapshot.slope_secondary,
            DWRITE_FONT_STRETCH_NORMAL,
            (float)snapshot.size_secondary,
            L"zh-CN",
            &this->format2
        )) && this->format1 && this->format2;
        if (ok) {
            this->formatKey = this->formatKeyFor(snapshot, fontFamily);
        }
        return ok;
    }

    /** 字体配置未变化时复用 TextFormat；配置变化时再重建。 */
    bool ensureFormats(const Config &snapshot) {
        const auto desiredKey = this->formatKeyFor(snapshot, snapshot.font_family);
        if (desiredKey == this->formatKey && this->format1 && this->format2) {
            return true;
        }
        if (this->createFormats(snapshot, snapshot.font_family)) {
            return true;
        }
        return this->createFormats(snapshot, L"Microsoft YaHei UI");
    }

public:
    Lyrics() = default;

    Lyrics(ID2D1DeviceContext *render, ID2D1Device *device, IDWriteFactory *dwrite) {
        this->bind(render, device, dwrite);
    }

    /** 绑定当前渲染目标与设备，供持久实例跨帧复用。 */
    void bind(ID2D1DeviceContext *render, ID2D1Device *device, IDWriteFactory *dwrite) {
        if (this->device != device || this->render != render) {
            // 设备或渲染目标上下文变化时，旧的 D2D 资源缓存全部失效。
            // 模糊 Effect 挂创建它的设备上下文，上下文重建后继续复用会导致
            // EndDraw 失败并陷入反复重建渲染目标的死循环。
            this->resetCache();
        }
        this->render = render;
        this->device = device;
        this->dwrite = dwrite;
    }

    /** 释放所有与设备/上下文绑定的缓存资源。 */
    void resetCache() {
        this->glowContext.Reset();
        this->glowBitmap.Reset();
        this->glowBlurSoft.Reset();
        this->glowBlurTight.Reset();
        this->format1.Reset();
        this->format2.Reset();
        this->formatKey.clear();
        this->layout1.Reset();
        this->layout2.Reset();
    }

    /** 测量单行歌词实际内容宽度（DIP），供窗口区域按内容宽度裁剪。 */
    float measureLineWidth(const std::wstring &text, IDWriteTextFormat *format) {
        if (this->dwrite == nullptr || format == nullptr) {
            return 0.f;
        }
        const auto safeText = text.empty() ? std::wstring(L" ") : text;
        constexpr float maxWidth = 8192.f;
        constexpr float maxHeight = 256.f;
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout{};
        if (FAILED(this->dwrite->CreateTextLayout(
                safeText.data(), (UINT32)safeText.size(), format,
                maxWidth, maxHeight, &layout)) ||
            !layout) {
            return 0.f;
        }
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        layout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        DWRITE_TEXT_METRICS m{};
        if (FAILED(layout->GetMetrics(&m))) {
            return 0.f;
        }
        return m.widthIncludingTrailingWhitespace;
    }

    /** 分别测量主 / 副歌词的实际内容宽度（DIP）。 */
    void measureWidths(
        const std::wstring &primary,
        const std::wstring &secondary,
        float &primaryWidth,
        float &secondaryWidth
    ) {
        primaryWidth = 0.f;
        secondaryWidth = 0.f;
        if (this->dwrite == nullptr) {
            return;
        }
        const auto snapshot = getConfigSnapshot();
        if (!this->ensureFormats(snapshot)) {
            return;
        }
        primaryWidth = this->measureLineWidth(primary, this->format1.Get());
        secondaryWidth = this->measureLineWidth(secondary, this->format2.Get());
    }

    void onDraw(
        const std::wstring &primary,
        const std::wstring &secondary,
        const float opacity = 1.f,
        const float offsetX = 0.f,
        const float offsetY = 0.f
    ) {
        if (this->render == nullptr || this->dwrite == nullptr || opacity <= 0.f) {
            return;
        }

        this->layout1.Reset();
        this->layout2.Reset();

        const auto [width, height] = this->render->GetSize();
        const auto snapshot = getConfigSnapshot();
        const auto primaryText = primary.empty() ? std::wstring(L" ") : primary;
        const auto secondaryText = secondary.empty() ? std::wstring(L" ") : secondary;

        if (!this->ensureFormats(snapshot)) {
            return;
        }

        if (FAILED(this->dwrite->CreateTextLayout(primaryText.data(), (UINT32)primaryText.size(), this->format1.Get(), width, height, &this->layout1)) ||
            FAILED(this->dwrite->CreateTextLayout(secondaryText.data(), (UINT32)secondaryText.size(), this->format2.Get(), width, height, &this->layout2)) ||
            !this->layout1 || !this->layout2) {
            return;
        }
        this->layout1->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        this->layout2->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        this->layout1->SetTextAlignment(snapshot.align_primary);
        this->layout2->SetTextAlignment(snapshot.align_secondary);
        this->layout1->SetUnderline(snapshot.underline_primary, DWRITE_TEXT_RANGE(0, (UINT32)primaryText.size()));
        this->layout2->SetUnderline(snapshot.underline_secondary, DWRITE_TEXT_RANGE(0, (UINT32)secondaryText.size()));
        this->layout1->SetStrikethrough(snapshot.strikethrough_primary, DWRITE_TEXT_RANGE(0, (UINT32)primaryText.size()));
        this->layout2->SetStrikethrough(snapshot.strikethrough_secondary, DWRITE_TEXT_RANGE(0, (UINT32)secondaryText.size()));
        this->layout1->GetMetrics(&metrics1);
        this->layout2->GetMetrics(&metrics2);

        // 固定堆叠布局 + 用户可调行间距：副歌词行盒顶部 = 主歌词行盒底部 + line_spacing
        // （负值更紧凑，正值拉开间距；行间距一并计入垂直居中）
        const auto spacing = static_cast<float>(snapshot.line_spacing);
        auto margin = (height - this->metrics1.height - this->metrics2.height - spacing) / 2;
        if (margin < 0.f) {
            margin = 0.f;
        }
        // 水平方向使用完整窗口宽度；垂直方向仍按两行内容居中，避免窗口按文字宽度
        // 收缩后又被垂直 margin 裁掉左右文字。
        const auto rect1 = D2D1::RectF(
            offsetX,
            margin + offsetY,
            width + offsetX,
            margin + this->metrics1.height + offsetY
        );
        const auto rect2 = D2D1::RectF(rect1.left, rect1.bottom + spacing, rect1.right, rect1.bottom + spacing + this->metrics2.height);

        const auto textLength = static_cast<UINT32>(primaryText.size());
        const bool hasActiveHighlight = snapshot.karaoke_effect > 0 &&
            snapshot.active_offset >= 0 && snapshot.active_length > 0 &&
            static_cast<UINT32>(snapshot.active_offset + snapshot.active_length) <= textLength;
        if (!hasActiveHighlight) {
            this->drawText(rect1, this->layout1.Get(), snapshot.color_primary, opacity);
        }
        this->drawActiveGlow(rect1, this->layout1.Get(), textLength, snapshot, opacity);
        this->drawText(rect2, this->layout2.Get(), snapshot.color_secondary, opacity);
    }

    void drawText(
        const D2D1_RECT_F &rect,
        IDWriteTextLayout *layout,
        const unsigned int color,
        const float opacity
    ) {
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush{};
        const auto alpha = (color >> 24 & 0xFF) / 255.f * opacity;
        this->render->CreateSolidColorBrush(D2D1::ColorF(color, alpha), &brush);
        this->render->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
        this->render->DrawTextLayout(
            D2D1::Point2F(rect.left, rect.top),
            layout,
            brush.Get(),
            D2D1_DRAW_TEXT_OPTIONS_NO_SNAP | D2D1_DRAW_TEXT_OPTIONS_DISABLE_COLOR_BITMAP_SNAPPING | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT
        );
        this->render->PopAxisAlignedClip();
    }

    bool ensureGlowBitmap() {
        if (!this->glowContext && this->device != nullptr) {
            this->device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &this->glowContext);
        }
        if (!this->glowContext) {
            return false;
        }
        const auto size = this->render->GetPixelSize();
        if (this->glowBitmap &&
            this->glowBitmap->GetPixelSize().width == size.width &&
            this->glowBitmap->GetPixelSize().height == size.height) {
            return true;
        }
        // 先解除旧目标，避免设备上下文继续持有旧位图引用
        this->glowContext->SetTarget(nullptr);
        this->glowBitmap.Reset();
        float dpiX = 96.f;
        float dpiY = 96.f;
        this->render->GetDpi(&dpiX, &dpiY);
        const auto props = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            dpiX,
            dpiY
        );
        if (FAILED(this->glowContext->CreateBitmap(size, props, &this->glowBitmap)) || !this->glowBitmap) {
            return false;
        }
        this->glowContext->SetTarget(this->glowBitmap.Get());
        return true;
    }

    /** BetterLyrics 同款：裁出正在唱的字形，模糊后叠在清晰文字下面。 */
    void drawGlyphGlow(
        IDWriteTextLayout *layout,
        const D2D1_RECT_F &clip,
        const D2D1_POINT_2F &origin,
        ID2D1Brush *brush,
        const D2D1_DRAW_TEXT_OPTIONS options,
        const float blurAmount
    ) {
        if (blurAmount <= 0.f || !ensureGlowBitmap()) {
            return;
        }
        this->glowContext->BeginDraw();
        this->glowContext->Clear();
        this->glowContext->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
        this->glowContext->DrawTextLayout(origin, layout, brush, options);
        this->glowContext->PopAxisAlignedClip();
        if (FAILED(this->glowContext->EndDraw())) {
            return;
        }
        const auto applyBlur = [&](Microsoft::WRL::ComPtr<ID2D1Effect> &effect, const float radius) {
            if (!effect) {
                if (FAILED(this->render->CreateEffect(CLSID_D2D1GaussianBlurLocal, &effect))) {
                    return;
                }
                effect->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_SOFT);
                effect->SetValue(D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION, D2D1_GAUSSIANBLUR_OPTIMIZATION_QUALITY);
            }
            effect->SetInput(0, this->glowBitmap.Get());
            effect->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, radius);
            this->render->DrawImage(effect.Get(), D2D1::Point2F());
        };

        // 外层柔光 + 内层近光，比单层模糊更接近 BetterLyrics 的层次感。
        applyBlur(this->glowBlurSoft, blurAmount * 2.0f);
        applyBlur(this->glowBlurTight, blurAmount * 0.7f);
    }

    void drawOffsetOutline(
        IDWriteTextLayout *layout,
        const D2D1_RECT_F &clip,
        const D2D1_POINT_2F &origin,
        ID2D1Brush *baseBrush,
        const D2D1_DRAW_TEXT_OPTIONS options
    ) {
        static constexpr float offsets[4][2] = {{-1.f, 0.f}, {1.f, 0.f}, {0.f, -1.f}, {0.f, 1.f}};
        for (const auto &offset : offsets) {
            D2D1_MATRIX_3X2_F previous{};
            this->render->GetTransform(&previous);
            this->render->SetTransform(D2D1::Matrix3x2F::Translation(offset[0], offset[1]));
            this->render->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
            this->render->DrawTextLayout(origin, layout, baseBrush, options);
            this->render->PopAxisAlignedClip();
            this->render->SetTransform(previous);
        }
    }

    void drawScaledRange(
        IDWriteTextLayout *layout,
        const D2D1_RECT_F &rect,
        const DWRITE_HIT_TEST_METRICS &hit,
        const D2D1_POINT_2F &origin,
        ID2D1Brush *baseBrush,
        const D2D1_DRAW_TEXT_OPTIONS options,
        const float scale
    ) {
        const auto cx = rect.left + hit.left + hit.width * 0.5f;
        const auto cy = rect.top + hit.top + hit.height * 0.5f;
        D2D1_MATRIX_3X2_F transform{};
        transform._11 = scale;
        transform._22 = scale;
        transform._31 = cx * (1.f - scale);
        transform._32 = cy * (1.f - scale);

        D2D1_MATRIX_3X2_F previous{};
        this->render->GetTransform(&previous);
        this->render->SetTransform(transform);
        const auto clip = D2D1::RectF(
            rect.left + hit.left - 4.f,
            rect.top + hit.top - 4.f,
            rect.left + hit.left + hit.width + 4.f,
            rect.top + hit.top + hit.height + 4.f
        );
        this->render->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
        this->render->DrawTextLayout(origin, layout, baseBrush, options);
        this->render->PopAxisAlignedClip();
        this->render->SetTransform(previous);
    }

    /**
     * 歌词高亮：karaoke_effect 同时决定范围和表现方式。
     */
    void drawActiveGlow(
        const D2D1_RECT_F &rect,
        IDWriteTextLayout *layout,
        const UINT32 textLength,
        const Config &snapshot,
        const float opacity
    ) {
        if (snapshot.karaoke_effect <= 0 || snapshot.active_offset < 0 || snapshot.active_length <= 0) {
            return;
        }
        const auto offset = static_cast<UINT32>(snapshot.active_offset);
        const auto length = static_cast<UINT32>(snapshot.active_length);
        if (offset >= textLength || offset + length > textLength) {
            return;
        }

        DWRITE_HIT_TEST_METRICS hit{};
        UINT32 hitCount = 0;
        if (FAILED(layout->HitTestTextRange(offset, length, rect.left, rect.top, &hit, 1, &hitCount)) || hitCount == 0) {
            return;
        }

        auto progress = snapshot.active_progress <= 0 ? 0.f : snapshot.active_progress / 1000.f;
        if (progress > 1.f) {
            progress = 1.f;
        }

        const auto r = (snapshot.color_primary >> 16) & 0xFF;
        const auto g = (snapshot.color_primary >> 8) & 0xFF;
        const auto b = snapshot.color_primary & 0xFF;
        const auto rf = r / 255.f;
        const auto gf = g / 255.f;
        const auto bf = b / 255.f;
        const auto effect = snapshot.karaoke_effect;
        auto boost = 0.08f;
        if (effect == 3 || effect == 4) {
            boost = 0.14f;
        } else if (effect == 5 || effect == 6) {
            boost = 0.12f;
        }
        const auto tint = [&](const float amount, const float alpha) {
            return D2D1::ColorF(
                rf + (1.f - rf) * amount,
                gf + (1.f - gf) * amount,
                bf + (1.f - bf) * amount,
                alpha
            );
        };
        const auto options =
            D2D1_DRAW_TEXT_OPTIONS_NO_SNAP |
            D2D1_DRAW_TEXT_OPTIONS_DISABLE_COLOR_BITMAP_SNAPPING |
            D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT;
        const auto origin = D2D1::Point2F(rect.left, rect.top);
        const DWRITE_TEXT_RANGE range{offset, length};

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> highlightBrush{};
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> transparentBrush{};
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> dimBrush{};
        if (FAILED(this->render->CreateSolidColorBrush(tint(boost, opacity), &highlightBrush)) ||
            FAILED(this->render->CreateSolidColorBrush(D2D1::ColorF(0.f, 0.f, 0.f, 0.f), &transparentBrush)) ||
            FAILED(this->render->CreateSolidColorBrush(tint(0.f, opacity * 0.28f), &dimBrush))) {
            return;
        }

        // 未唱部分整体压暗，已唱部分再按效果高亮，对比更明显。
        // 放大阴影效果（5/6）中当前词会单独放大重绘，绘制暗色整行时先把当前词
        // 范围设为透明，避免原字号字形留在底层与放大后的字形叠出重影。
        const bool skipActiveInBase = effect == 5 || effect == 6;
        if (skipActiveInBase) {
            layout->SetDrawingEffect(transparentBrush.Get(), range);
        }
        this->render->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
        this->render->DrawTextLayout(origin, layout, dimBrush.Get(), options);
        this->render->PopAxisAlignedClip();
        if (skipActiveInBase) {
            layout->SetDrawingEffect(nullptr, range);
        }

        const auto boundaryX = rect.left + hit.left + hit.width * progress;
        const auto charClip = D2D1::RectF(
            rect.left + hit.left - 2.f,
            rect.top + hit.top - 2.f,
            rect.left + hit.left + hit.width + 2.f,
            rect.top + hit.top + hit.height + 2.f
        );
        const auto playedRect = D2D1::RectF(rect.left, rect.top, boundaryX, rect.bottom);
        const auto fadeWidth = hit.width > 1.f ? hit.width * 0.8f : 8.f;

        const auto makeGradient = [&](const float x0, const float x1, const float fadeWidth)
            -> Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> {
            Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> brush{};
            const auto span = x1 - x0;
            if (span <= 1.f) {
                return brush;
            }
            auto fadeStart = (x1 - fadeWidth - x0) / span;
            if (fadeStart < 0.f) {
                fadeStart = 0.f;
            }
            D2D1_GRADIENT_STOP stops[3] = {
                {0.f, tint(boost, opacity)},
                {fadeStart, tint(boost, opacity)},
                {1.f, tint(boost, 0.f)},
            };
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stopsCollection{};
            if (FAILED(this->render->CreateGradientStopCollection(stops, 3, &stopsCollection))) {
                return brush;
            }
            const auto props = D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(x0, rect.top), D2D1::Point2F(x1, rect.top)
            );
            if (FAILED(this->render->CreateLinearGradientBrush(props, stopsCollection.Get(), &brush))) {
                brush.Reset();
            }
            return brush;
        };

        // 2 渐变覆盖：无光晕，只用渐变填充。
        if (effect == 2) {
            ID2D1Brush *brush = highlightBrush.Get();
            const auto gradient = makeGradient(rect.left, boundaryX, fadeWidth);
            if (gradient) {
                brush = gradient.Get();
            }
            this->render->PushAxisAlignedClip(playedRect, D2D1_ANTIALIAS_MODE_ALIASED);
            this->render->DrawTextLayout(origin, layout, brush, options);
            this->render->PopAxisAlignedClip();
            return;
        }

        // 3 描边高亮（逐字式）。
        if (effect == 3) {
            layout->SetDrawingEffect(highlightBrush.Get(), range);
            drawOffsetOutline(layout, charClip, origin, transparentBrush.Get(), options);
            this->render->DrawTextLayout(origin, layout, transparentBrush.Get(), options);
            layout->SetDrawingEffect(nullptr, range);
            return;
        }

        // 4 描边高亮（覆盖式）：已唱部分整体描边并提亮。
        if (effect == 4) {
            drawOffsetOutline(layout, playedRect, origin, highlightBrush.Get(), options);
            this->render->PushAxisAlignedClip(playedRect, D2D1_ANTIALIAS_MODE_ALIASED);
            this->render->DrawTextLayout(origin, layout, highlightBrush.Get(), options);
            this->render->PopAxisAlignedClip();
            return;
        }

        // 5/6 放大阴影：当前字放大 + 柔和阴影，覆盖式额外填充已唱部分。
        if (effect == 5 || effect == 6) {
            if (effect == 6) {
                ID2D1Brush *brush = highlightBrush.Get();
                const auto gradient = makeGradient(rect.left, boundaryX, fadeWidth);
                if (gradient) {
                    brush = gradient.Get();
                }
                // 已唱渐变填充同样跳过原字号当前词，避免底层字形透出
                layout->SetDrawingEffect(transparentBrush.Get(), range);
                this->render->PushAxisAlignedClip(playedRect, D2D1_ANTIALIAS_MODE_ALIASED);
                this->render->DrawTextLayout(origin, layout, brush, options);
                this->render->PopAxisAlignedClip();
                layout->SetDrawingEffect(nullptr, range);
            }
            const auto shadowClip = effect == 5 ? charClip : playedRect;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> shadowBrush{};
            if (SUCCEEDED(this->render->CreateSolidColorBrush(
                D2D1::ColorF(0.f, 0.f, 0.f, opacity * 0.30f), &shadowBrush
            ))) {
                D2D1_MATRIX_3X2_F previous{};
                this->render->GetTransform(&previous);
                this->render->SetTransform(D2D1::Matrix3x2F::Translation(0.f, 1.f));
                drawGlyphGlow(layout, shadowClip, origin, shadowBrush.Get(), options, 3.5f);
                this->render->SetTransform(previous);
            }
            layout->SetDrawingEffect(highlightBrush.Get(), range);
            drawScaledRange(layout, rect, hit, origin, transparentBrush.Get(), options, 1.08f);
            layout->SetDrawingEffect(nullptr, range);
            return;
        }
    }
};
