#pragma once
#include <windows.h>
#include <atomic>
#include "Config.h"
#include "Taskbar.h"
#include "Registry.h"
#include "Renderer.h"

class Window {
private:
    std::atomic<HWND> hwnd{nullptr};
    std::atomic<bool> layoutPending{false};
    std::atomic<bool> redrawPending{false};
    std::atomic<bool> layoutDirty{true};
    std::atomic<ULONGLONG> lastTopmostAt{0};
    UINT taskbarCreatedMessage = 0;
    static constexpr auto LAYOUT_MESSAGE = WM_APP + 1;
    static constexpr auto REDRAW_MESSAGE = WM_APP + 2;
    static constexpr auto ANIMATION_TIMER = 1;

    struct TaskbarGeometry {
        RECT taskbarFrame{};
        RECT trayFrame{};
        RECT widgetsButton{};
        RECT taskList{};
    };
    TaskbarGeometry cachedGeometry{};
    bool hasCachedGeometry = false;
    RECT appliedWindowRect{};
    bool hasAppliedWindowRect = false;

    static void reassertTopmost(const HWND hwnd) {
        SetWindowPos(
            hwnd,
            HWND_TOPMOST,
            0,
            0,
            0,
            0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER
        );
    }

    /** 重绘时不再每次都 SetWindowPos，按时间节流，避免高频重绘拖慢网易云 */
    void maybeReassertTopmost(const HWND hwnd) {
        const auto now = GetTickCount64();
        const auto last = this->lastTopmostAt.load(std::memory_order_relaxed);
        if (now - last < 1500) {
            return;
        }
        this->lastTopmostAt.store(now, std::memory_order_relaxed);
        reassertTopmost(hwnd);
    }

    static LRESULT CALLBACK WindowProc(const HWND hwnd, const UINT message, const WPARAM wParam, const LPARAM lParam) {
        if (message == WM_CREATE) {
            const auto create = reinterpret_cast<LPCREATESTRUCT>(lParam);
            const auto window = static_cast<Window *>(create->lpCreateParams);
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
        }
        if (const auto that = reinterpret_cast<Window *>(GetWindowLongPtr(hwnd, GWLP_USERDATA))) {
            return that->handleMessage(hwnd, message, wParam, lParam);
        }
        return DefWindowProc(hwnd, message, wParam, lParam);
    }

    LRESULT handleMessage(const HWND hwnd, const UINT message, const WPARAM wParam, const LPARAM lParam) {
        if (this->taskbarCreatedMessage != 0 && message == this->taskbarCreatedMessage) {
            this->invalidateLayout();
            return 0;
        }
        switch (message) {
            case WM_GETOBJECT: {
                // 不向系统暴露无障碍对象：资源管理器遍历任务栏 UIA 树时会向本窗口
                // 发送同步 WM_GETOBJECT，默认处理会等待本进程响应；与本进程对任务栏
                // 的 UIA 查询互相等待时会死锁，Windows 会判定任务栏无响应并重启资源管理器。
                // 返回 0 让 UIA 直接跳过本窗口。
                return 0;
            }
            case WM_CREATE: {
                this->hwnd.store(hwnd, std::memory_order_release);
                this->renderer.onCreate(hwnd);
                this->taskbar.initialize();
                this->taskbar.setListener([this]() { this->invalidateLayout(); });
                if (this->layoutPending.exchange(false, std::memory_order_acq_rel)) {
                    PostMessage(hwnd, LAYOUT_MESSAGE, 0, 0);
                } else {
                    this->updateLayout();
                }
                break;
            }
            case WM_SIZE: {
                const auto width = LOWORD(lParam);
                const auto height = HIWORD(lParam);
                const auto dpi = GetDpiForWindow(hwnd);
                this->renderer.onSize(width, height, dpi);
                break;
            }
            case WM_DPICHANGED: {
                // 跨显示器拖动 / 系统缩放变化时按系统建议矩形调整窗口，
                // 随后的 WM_SIZE 会以新 DPI 重建渲染目标，保证文字清晰
                const auto suggested = reinterpret_cast<LPRECT>(lParam);
                if (suggested != nullptr) {
                    SetWindowPos(
                        hwnd,
                        nullptr,
                        suggested->left,
                        suggested->top,
                        suggested->right - suggested->left,
                        suggested->bottom - suggested->top,
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER
                    );
                }
                this->invalidateLayout();
                break;
            }
            case WM_DISPLAYCHANGE:
            case WM_SETTINGCHANGE: {
                this->invalidateLayout();
                break;
            }
            case WM_PAINT: {
                PAINTSTRUCT paint{};
                BeginPaint(hwnd, &paint);
                this->renderer.onPaint();
                EndPaint(hwnd, &paint);
                break;
            }
            case LAYOUT_MESSAGE: {
                this->updateWindow();
                this->layoutPending.store(false, std::memory_order_release);
                if (this->renderer.startTransition()) {
                    SetTimer(hwnd, ANIMATION_TIMER, 16, nullptr);
                }
                InvalidateRect(hwnd, nullptr, false);
                break;
            }
            case REDRAW_MESSAGE: {
                this->redrawPending.store(false, std::memory_order_release);
                this->maybeReassertTopmost(hwnd);
                InvalidateRect(hwnd, nullptr, false);
                break;
            }
            case WM_ACTIVATEAPP: {
                if (wParam != 0) {
                    this->lastTopmostAt.store(GetTickCount64(), std::memory_order_relaxed);
                    reassertTopmost(hwnd);
                }
                break;
            }
            case WM_TIMER: {
                if (wParam == ANIMATION_TIMER) {
                    InvalidateRect(hwnd, nullptr, false);
                    if (!this->renderer.isAnimating()) {
                        KillTimer(hwnd, ANIMATION_TIMER);
                    }
                }
                break;
            }
            case WM_DESTROY: {
                KillTimer(hwnd, ANIMATION_TIMER);
                this->hwnd.store(nullptr, std::memory_order_release);
                break;
            }
            case WM_NCHITTEST: return HTTRANSPARENT;
            case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
            case WM_ERASEBKGND: return 1;
            default: return DefWindowProc(hwnd, message, wParam, lParam);
        }
        return 0;
    }

    void updateWindow() {
        if (!this->taskbar.ensureInitialized()) {
            return;
        }

        // 任务栏几何只在布局失效时查询 UIA；普通歌词换行不再跨进程访问任务栏，
        // 既降低开销，也避免长时间播放后与资源管理器的 UIA 互相等待导致死锁。
        const auto dirty = this->layoutDirty.exchange(false, std::memory_order_acq_rel);
        if (dirty || !this->hasCachedGeometry) {
            this->cachedGeometry.taskbarFrame = this->taskbar.getRectForTaskbarFrame();
            this->cachedGeometry.trayFrame = this->taskbar.getRectForTrayFrame();
            this->cachedGeometry.widgetsButton = this->taskbar.getRectForWidgetsButton();
            this->cachedGeometry.taskList = this->taskbar.getRectForTaskList();
            this->hasCachedGeometry = true;
        }
        const auto taskbarFrame = this->cachedGeometry.taskbarFrame;
        const auto trayFrameRect = this->cachedGeometry.trayFrame;
        const auto widgetsButtonRect = this->cachedGeometry.widgetsButton;
        const auto taskListRect = this->cachedGeometry.taskList;
        if (taskbarFrame.right <= taskbarFrame.left || taskbarFrame.bottom <= taskbarFrame.top) {
            if (const auto window = this->hwnd.load(std::memory_order_acquire)) {
                ShowWindow(window, SW_HIDE);
                this->hasAppliedWindowRect = false;
            }
            return;
        }

        const auto snapshot = getConfigSnapshot();

        auto offset = 0L;
        auto width = 0L;
        auto height = 0L;

        switch (snapshot.window_alignment) {
            case TASKBAR_WINDOW_ALIGNMENT::TASKBAR_WINDOW_ALIGNMENT_AUTO: [[fallthrough]];
            case TASKBAR_WINDOW_ALIGNMENT::TASKBAR_WINDOW_ALIGNMENT_LEFT: {
                if (Registry::isTaskbarCentered()) {
                    // 空白区在图标组左侧；新版任务栏可能把小组件放在最左边，
                    // 这时歌词窗口要从小组件右边缘开始，避免遮住它。
                    width += taskListRect.left;
                    if (widgetsButtonRect.right > widgetsButtonRect.left &&
                        widgetsButtonRect.right < taskListRect.left) {
                        offset += widgetsButtonRect.right;
                    }
                    break;
                }
                [[fallthrough]];
            }
            case TASKBAR_WINDOW_ALIGNMENT::TASKBAR_WINDOW_ALIGNMENT_RIGHT: {
                offset += taskListRect.right;
                if (Registry::isTaskbarCentered()) {
                    width += trayFrameRect.left;
                } else if (widgetsButtonRect.right > widgetsButtonRect.left) {
                    width += widgetsButtonRect.left;
                } else {
                    width += trayFrameRect.left;
                }
                break;
            }
            case TASKBAR_WINDOW_ALIGNMENT::TASKBAR_WINDOW_ALIGNMENT_CENTER: {
                offset += taskbarFrame.left;
                width += taskbarFrame.right;
                break;
            }
        }

        offset += snapshot.margin_left;
        width -= snapshot.margin_right + offset;
        height += taskbarFrame.bottom - taskbarFrame.top;
        if (width <= 0 || height <= 0) {
            if (const auto window = this->hwnd.load(std::memory_order_acquire)) {
                ShowWindow(window, SW_HIDE);
                this->hasAppliedWindowRect = false;
            }
            return;
        }

        const auto window = this->hwnd.load(std::memory_order_acquire);
        if (window != nullptr) {
            const RECT nextRect{
                offset,
                taskbarFrame.top,
                offset + width,
                taskbarFrame.top + height
            };
            const bool sameRect = this->hasAppliedWindowRect &&
                this->appliedWindowRect.left == nextRect.left &&
                this->appliedWindowRect.top == nextRect.top &&
                this->appliedWindowRect.right == nextRect.right &&
                this->appliedWindowRect.bottom == nextRect.bottom;
            if (!sameRect || !IsWindowVisible(window)) {
                SetWindowPos(
                    window,
                    HWND_TOPMOST,
                    offset,
                    taskbarFrame.top,
                    width,
                    height,
                    SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING | SWP_SHOWWINDOW
                );
                this->appliedWindowRect = nextRect;
                this->hasAppliedWindowRect = true;
                this->lastTopmostAt.store(GetTickCount64(), std::memory_order_relaxed);
            }
        }
    }

public:
    Renderer renderer{};
    Taskbar taskbar{};

    void create() {
        const auto dll_instance = GetModuleHandle(nullptr);
        const auto class_name = L"taskbar_lyrics";
        this->taskbarCreatedMessage = RegisterWindowMessage(L"TaskbarCreated");
        const WNDCLASSEX window_class{
            .cbSize = sizeof(WNDCLASSEX),
            .lpfnWndProc = Window::WindowProc,
            .hInstance = dll_instance,
            .lpszClassName = class_name,
        };
        RegisterClassEx(&window_class);
        CreateWindowEx(
            WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST,
            class_name,
            nullptr,
            WS_POPUP | WS_DISABLED,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            Taskbar::getHWND(),
            nullptr,
            dll_instance,
            this
        );
    }

    void runner() {
        MSG msg{};
        while (GetMessage(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    void redraw() {
        if (this->redrawPending.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        const auto window = this->hwnd.load(std::memory_order_acquire);
        if (window == nullptr || !PostMessage(window, REDRAW_MESSAGE, 0, 0)) {
            this->redrawPending.store(false, std::memory_order_release);
        }
    }

    void updateLayout() {
        if (this->layoutPending.exchange(true, std::memory_order_acq_rel)) {
            return;
        }
        const auto window = this->hwnd.load(std::memory_order_acquire);
        if (window == nullptr) {
            this->layoutPending.store(false, std::memory_order_release);
            return;
        }
        if (!PostMessage(window, LAYOUT_MESSAGE, 0, 0)) {
            this->layoutPending.store(false, std::memory_order_release);
        }
    }

    /** 任务栏几何/配置变化时调用：标记缓存失效并异步重新布局 */
    void invalidateLayout() {
        this->layoutDirty.store(true, std::memory_order_release);
        this->updateLayout();
    }

};
