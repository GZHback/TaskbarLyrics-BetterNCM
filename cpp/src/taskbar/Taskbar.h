#pragma once
#include <windows.h>
#include <UIAutomation.h>
#include <wrl/client.h>
#include <thread>
#include <functional>
#include <algorithm>
#include "Handler.h"
#include "Registry.h"

class Taskbar {
public:
    typedef std::function<void()> Callback;

private:
    Microsoft::WRL::ComPtr<Handler> handler{};
    Microsoft::WRL::ComPtr<IUIAutomation> automation{};
    Microsoft::WRL::ComPtr<IUIAutomationElement> shellRoot{};
    Microsoft::WRL::ComPtr<IUIAutomationElement> root{};
    HWND taskbarWindow = nullptr;
    Callback callback{};
    bool structureListenerRegistered = false;
    bool registryWatcherStarted = false;

    Microsoft::WRL::ComPtr<IUIAutomationCondition> createConditionByProperty(PROPERTYID propertyId, const wchar_t *value) const {
        if (!this->automation || value == nullptr) {
            return nullptr;
        }
        VARIANT var{};
        VariantInit(&var);
        var.vt = VT_BSTR;
        var.bstrVal = SysAllocString(value);
        Microsoft::WRL::ComPtr<IUIAutomationCondition> condition{};
        if (var.bstrVal != nullptr) {
            this->automation->CreatePropertyCondition(propertyId, var, &condition);
        }
        VariantClear(&var);
        return condition;
    }

    void resetAutomation() {
        if (this->structureListenerRegistered && this->automation && this->handler) {
            this->automation->RemoveStructureChangedEventHandler(
                this->root.Get(),
                this->handler.Get()
            );
        }
        this->structureListenerRegistered = false;
        this->handler.Reset();
        this->root.Reset();
        this->shellRoot.Reset();
        this->automation.Reset();
    }

public:
    Taskbar() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED | COINIT_DISABLE_OLE1DDE);
    }

    ~Taskbar() {
        this->resetAutomation();
        CoUninitialize();
    }

    bool initialize() {
        const auto currentTaskbar = Taskbar::getHWND();
        if (currentTaskbar == nullptr) {
            return false;
        }
        if (currentTaskbar == this->taskbarWindow && this->automation && this->root && this->shellRoot) {
            return true;
        }

        this->resetAutomation();
        this->taskbarWindow = currentTaskbar;

        if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_IUIAutomation, &this->automation)) || !this->automation) {
            return false;
        }
        Microsoft::WRL::ComPtr<IUIAutomationElement> shell{};
        if (FAILED(this->automation->ElementFromHandle(currentTaskbar, &shell)) || !shell) {
            return false;
        }

        // 21H2 上 Shell_TrayWnd 下有两个 InputSite：托盘一个、主任务栏一个，
        // 且都不是直接子节点。用 Descendants 找出真正包含开始按钮/任务按钮的那个。
        const auto inputSiteCondition = this->createConditionByProperty(
            UIA_ClassNamePropertyId,
            L"Windows.UI.Input.InputSite.WindowClass"
        );
        const auto startCondition = this->createConditionByProperty(
            UIA_AutomationIdPropertyId,
            L"StartButton"
        );
        const auto taskButtonCondition = this->createConditionByProperty(
            UIA_ClassNamePropertyId,
            L"Taskbar.TaskListButtonAutomationPeer"
        );
        if (!inputSiteCondition) {
            return false;
        }

        Microsoft::WRL::ComPtr<IUIAutomationElementArray> sites{};
        if (FAILED(shell->FindAll(TreeScope_Descendants, inputSiteCondition.Get(), &sites)) || !sites) {
            return false;
        }
        INT32 length = 0;
        if (FAILED(sites->get_Length(&length))) {
            return false;
        }

        Microsoft::WRL::ComPtr<IUIAutomationElement> fallback{};
        for (INT32 i = 0; i < length; i++) {
            Microsoft::WRL::ComPtr<IUIAutomationElement> site{};
            if (FAILED(sites->GetElement(i, &site)) || !site) {
                continue;
            }
            if (!fallback) {
                fallback = site;
            }
            Microsoft::WRL::ComPtr<IUIAutomationElement> found{};
            const bool hasMainTaskbar = startCondition &&
                SUCCEEDED(site->FindFirst(TreeScope_Descendants, startCondition.Get(), &found)) && found;
            if (!hasMainTaskbar) {
                found.Reset();
            }
            const bool hasTaskButtons = taskButtonCondition &&
                SUCCEEDED(site->FindFirst(TreeScope_Descendants, taskButtonCondition.Get(), &found)) && found;
            if (hasMainTaskbar || hasTaskButtons) {
                this->root = site;
                this->shellRoot = shell;
                return true;
            }
        }

        this->root = fallback;
        this->shellRoot = shell;
        return this->root != nullptr;
    }

    bool ensureInitialized() {
        if (!this->initialize()) {
            return false;
        }
        if (!this->structureListenerRegistered && this->callback && this->automation && this->root) {
            this->handler = new Handler(this->callback);
            if (SUCCEEDED(this->automation->AddStructureChangedEventHandler(this->root.Get(), TreeScope_Descendants, nullptr, this->handler.Get()))) {
                this->structureListenerRegistered = true;
            } else {
                this->handler.Reset();
            }
        }
        return true;
    }

    void setListener(const Taskbar::Callback &callback) {
        this->callback = callback;
        this->ensureInitialized();
        if (!this->registryWatcherStarted) {
            this->registryWatcherStarted = true;
            std::thread([callback] {
                Registry::onWatch(callback);
            }).detach();
        }
    }

    RECT getRectForTaskbarFrame() const {
        RECT rect{};
        if (this->automation && this->shellRoot) {
            const auto condition = this->createConditionByProperty(UIA_ClassNamePropertyId, L"Taskbar.TaskbarFrameAutomationPeer");
            Microsoft::WRL::ComPtr<IUIAutomationElement> element{};
            if (condition &&
                SUCCEEDED(this->shellRoot->FindFirst(TreeScope_Descendants, condition.Get(), &element)) &&
                element) {
                element->get_CurrentBoundingRectangle(&rect);
                return rect;
            }
        }
        // 21H2 没有 Taskbar.TaskbarFrameAutomationPeer，回退到任务栏窗口矩形。
        if (this->taskbarWindow != nullptr) {
            GetWindowRect(this->taskbarWindow, &rect);
        }
        return rect;
    }

    RECT getRectForTaskList() const {
        RECT rect{};
        if (!this->automation || !this->root) {
            return rect;
        }
        const auto conditionID = this->createConditionByProperty(UIA_AutomationIdPropertyId, L"StartButton");
        const auto conditionCN = this->createConditionByProperty(UIA_ClassNamePropertyId, L"Taskbar.TaskListButtonAutomationPeer");
        Microsoft::WRL::ComPtr<IUIAutomationCondition> condition{};
        if (!conditionID || !conditionCN || FAILED(this->automation->CreateOrCondition(conditionID.Get(), conditionCN.Get(), &condition))) {
            return rect;
        }
        Microsoft::WRL::ComPtr<IUIAutomationElementArray> elements{};
        if (FAILED(this->root->FindAll(TreeScope_Descendants, condition.Get(), &elements)) || !elements) {
            return rect;
        }
        int length = 0;
        if (FAILED(elements->get_Length(&length))) {
            return rect;
        }
        for (int i = 0; i < length; i++) {
            RECT tempRect{};
            Microsoft::WRL::ComPtr<IUIAutomationElement> element{};
            if (SUCCEEDED(elements->GetElement(i, &element)) && element && SUCCEEDED(element->get_CurrentBoundingRectangle(&tempRect))) {
                if (rect.right <= rect.left || rect.bottom <= rect.top) {
                    rect = tempRect;
                } else {
                    rect = {
                        .left = min(rect.left, tempRect.left),
                        .top = min(rect.top, tempRect.top),
                        .right = max(rect.right, tempRect.right),
                        .bottom = max(rect.bottom, tempRect.bottom)
                    };
                }
            }
        }
        return rect;
    }

    RECT getRectForTrayFrame() const {
        RECT rect{};
        if (!this->automation || !this->shellRoot) {
            return rect;
        }
        const auto condition = this->createConditionByProperty(UIA_AutomationIdPropertyId, L"SystemTrayIcon");
        Microsoft::WRL::ComPtr<IUIAutomationElementArray> elements{};
        if (!condition ||
            FAILED(this->shellRoot->FindAll(TreeScope_Descendants, condition.Get(), &elements)) ||
            !elements) {
            return rect;
        }
        int length = 0;
        if (FAILED(elements->get_Length(&length))) {
            return rect;
        }
        for (int i = 0; i < length; i++) {
            RECT tempRect{};
            Microsoft::WRL::ComPtr<IUIAutomationElement> element{};
            if (SUCCEEDED(elements->GetElement(i, &element)) && element && SUCCEEDED(element->get_CurrentBoundingRectangle(&tempRect))) {
                if (rect.right <= rect.left || rect.bottom <= rect.top) {
                    rect = tempRect;
                } else {
                    rect = {
                        .left = min(rect.left, tempRect.left),
                        .top = min(rect.top, tempRect.top),
                        .right = max(rect.right, tempRect.right),
                        .bottom = max(rect.bottom, tempRect.bottom)
                    };
                }
            }
        }
        return rect;
    }

    RECT getRectForWidgetsButton() const {
        RECT rect{};
        if (Registry::isWidgetsEnabled() && this->automation && this->root) {
            const auto condition = this->createConditionByProperty(UIA_AutomationIdPropertyId, L"WidgetsButton");
            Microsoft::WRL::ComPtr<IUIAutomationElement> element{};
            if (condition && SUCCEEDED(this->root->FindFirst(TreeScope_Descendants, condition.Get(), &element)) && element) {
                element->get_CurrentBoundingRectangle(&rect);
            }
        }
        return rect;
    }

    static HWND getHWND() {
        return FindWindow(L"Shell_TrayWnd", nullptr);
    }
};
