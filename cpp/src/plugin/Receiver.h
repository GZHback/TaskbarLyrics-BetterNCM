#pragma once
#include <cstring>
#include "Plugin.h"
#include "Config.h"

class Receiver {
public:
    static const char *config(void **args) {
        if (args == nullptr || args[0] == nullptr || args[1] == nullptr) {
            return nullptr;
        }
        const auto key = static_cast<const char *>(args[0]);
        const auto value = static_cast<const char *>(args[1]);
        setConfig(key, value);
        // 仅影响窗口几何的配置才需要重新查询任务栏布局，避免逐字/换行更新触发 UIA
        if (std::strcmp(key, "margin_left") == 0 ||
            std::strcmp(key, "margin_right") == 0 ||
            std::strcmp(key, "window_alignment") == 0) {
            if (auto *window = Plugin::getInstance().window.load(std::memory_order_acquire)) {
                window->invalidateLayout();
            }
        }
        return nullptr;
    }

    static const char *update(void **args) {
        (void)args;
        if (auto *window = Plugin::getInstance().window.load(std::memory_order_acquire)) {
            window->updateLayout();
        }
        return nullptr;
    }

    static const char *redraw(void **args) {
        (void)args;
        if (auto *window = Plugin::getInstance().window.load(std::memory_order_acquire)) {
            window->redraw();
        }
        return nullptr;
    }
};
