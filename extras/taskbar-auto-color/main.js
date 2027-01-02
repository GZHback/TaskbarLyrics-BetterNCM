(function () {
  "use strict";

  // TaskbarLyrics native colors are stored as unsigned 0xAARRGGBB integers.
  var DARK_TEXT_PALETTE = { primary: 4279900698, secondary: 4282203453 }; // #1A1A1A / #3D3D3D
  var WHITE_TEXT_PALETTE = { primary: 4294967295, secondary: 4294967295 }; // #FFFFFF / #FFFFFF
  var PURE_BLACK = 4278190080; // #000000
  var REAPPLY_MS = 2000;
  var SAMPLE_RETRY_MS = 3000;
  var SAMPLE_WIDTH = 480;
  var DARK_TEXT_LUMINANCE = relativeLuminance(0x1a, 0x1a, 0x1a);
  var DARK_SECONDARY_LUMINANCE = relativeLuminance(0x3d, 0x3d, 0x3d);

  var KEY_ENABLED = "auto_color_enabled";
  var KEY_TASKBAR = "auto_color_taskbar";
  var KEY_THEME = "auto_color_theme";
  var SETTINGS_KEY = "taskbar_auto_color_switches";
  var TASKBAR_CONFIG_KEY = "taskbar_lyrics_config";

  var settings = {
    enabled: readBoolSetting(KEY_ENABLED, true),
    taskbar: readBoolSetting(KEY_TASKBAR, true),
    theme: readBoolSetting(KEY_THEME, true),
  };

  var state = {
    source: "pending",
    textMode: null,
    primary: null,
    secondary: null,
    backgroundColor: null,
    backgroundHex: null,
    luminance: null,
    contrast: null,
    secondaryContrast: null,
    sampleCoverage: null,
    captureMs: null,
    captures: 0,
    appliedAt: 0,
    attempts: 0,
    error: null,
    captureError: null,
  };
  window.__taskbarLyricsAutoColorState = state;

  var samplingCanvas = null;
  var capturing = false;
  var sampleRetryCount = 0;
  var lastLoggedPalette = "";
  var lastLoggedSource = "";
  var lastTaskbarChoice = null;
  var interactionSerial = 0;
  var savedColors = { primary: 4294967295, secondary: 4294967295 };

  function readBoolSetting(key, fallback) {
    try {
      var value = plugin.getConfig(key, fallback);
      if (value === true || value === 1 || value === "1" || value === "true") return true;
      if (value === false || value === 0 || value === "0" || value === "false") return false;
      return !!value;
    } catch (error) {
      return fallback;
    }
  }

  function writeSetting(key, value) {
    persistSettings();
  }

  function persistSettings() {
    var app = betterNcmApp();
    if (app && typeof app.writeConfig === "function") {
      try {
        Promise.resolve(app.writeConfig(SETTINGS_KEY, JSON.stringify({
          enabled: settings.enabled,
          taskbar: settings.taskbar,
          theme: settings.theme,
        }))).catch(function (error) {
          state.error = String(error && error.message || error);
        });
      } catch (error) {
        state.error = String(error && error.message || error);
      }
    }
    try {
      plugin.setConfig(KEY_ENABLED, settings.enabled);
      plugin.setConfig(KEY_TASKBAR, settings.taskbar);
      plugin.setConfig(KEY_THEME, settings.theme);
    } catch (error) {}
  }

  function boolValue(value, fallback) {
    if (value === true || value === 1 || value === "1" || value === "true") return true;
    if (value === false || value === 0 || value === "0" || value === "false") return false;
    return fallback;
  }

  function loadSettingsFromFile() {
    var app = betterNcmApp();
    if (!app || typeof app.readConfig !== "function") return Promise.resolve(settings);
    var promise;
    try {
      promise = Promise.resolve(app.readConfig(SETTINGS_KEY, ""));
    } catch (error) {
      return Promise.resolve(settings);
    }
    return promise.then(function (raw) {
      var data = raw;
      if (typeof raw === "string" && raw) {
        try { data = JSON.parse(raw); } catch (error) { return settings; }
      }
      if (data && typeof data === "object") {
        settings.enabled = boolValue(data.enabled, settings.enabled);
        settings.taskbar = boolValue(data.taskbar, settings.taskbar);
        settings.theme = boolValue(data.theme, settings.theme);
      }
      return settings;
    }, function () { return settings; });
  }

  function relativeLuminance(r, g, b) {
    function linear(value) {
      var channel = value / 255;
      return channel <= 0.04045
        ? channel / 12.92
        : Math.pow((channel + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b);
  }

  function systemPrefersDark() {
    try {
      return !!(window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches);
    } catch (error) {
      return false;
    }
  }

  function contrastRatio(foregroundLuminance, backgroundLuminance) {
    var lighter = Math.max(foregroundLuminance, backgroundLuminance);
    var darker = Math.min(foregroundLuminance, backgroundLuminance);
    return (lighter + 0.05) / (darker + 0.05);
  }

  function paletteForLuminance(luminance) {
    var whiteContrast = contrastRatio(1.0, luminance);
    var blackContrast = contrastRatio(0.0, luminance);
    if (blackContrast >= whiteContrast) {
      var primary = DARK_TEXT_PALETTE.primary;
      var primaryContrast = contrastRatio(DARK_TEXT_LUMINANCE, luminance);
      if (primaryContrast < 4.5) {
        primary = PURE_BLACK;
        primaryContrast = blackContrast;
      }
      var secondary = DARK_TEXT_PALETTE.secondary;
      var secondaryContrast = contrastRatio(DARK_SECONDARY_LUMINANCE, luminance);
      if (secondaryContrast < 4.5) {
        secondary = primary;
        secondaryContrast = primaryContrast;
      }
      return {
        palette: { primary: primary, secondary: secondary },
        textMode: "dark-text",
        contrast: primaryContrast,
        secondaryContrast: secondaryContrast,
      };
    }
    return {
      palette: WHITE_TEXT_PALETTE,
      textMode: "light-text",
      contrast: whiteContrast,
      secondaryContrast: whiteContrast,
    };
  }

  function rgbToHex(r, g, b) {
    function hex(value) {
      var s = Math.round(value).toString(16).toUpperCase();
      return s.length < 2 ? "0" + s : s;
    }
    return "#" + hex(r) + hex(g) + hex(b);
  }

  function taskbarApiReady() {
    try {
      var native = window.betterncm_native && window.betterncm_native.native_plugin;
      if (!native || typeof native.call !== "function" || typeof native.getRegisteredAPIs !== "function") return false;
      var apis = native.getRegisteredAPIs();
      return !!apis && apis.indexOf("taskbar_lyrics.config") !== -1;
    } catch (error) {
      return false;
    }
  }

  function callNative(name, args) {
    try {
      window.betterncm_native.native_plugin.call(name, args);
      return true;
    } catch (error) {
      state.error = String(error && error.message || error);
      return false;
    }
  }

  function betterNcmApp() {
    try {
      return window.betterncm && window.betterncm.app;
    } catch (error) {
      return null;
    }
  }

  function pushNativeColors(primary, secondary) {
    if (!taskbarApiReady()) return false;
    var ok = callNative("taskbar_lyrics.config", ["color_primary", String(primary)]);
    if (ok) ok = callNative("taskbar_lyrics.config", ["color_secondary", String(secondary)]);
    if (!ok) return false;
    state.primary = primary;
    state.secondary = secondary;
    state.appliedAt = Date.now();
    state.error = null;
    callNative("taskbar_lyrics.redraw", []);
    return true;
  }

  function logApplied(reason) {
    var selected = state.palette || { primary: state.primary, secondary: state.secondary };
    var whiteText = state.textMode === "light-text";
    console.info(
      "[TaskbarLyricsAutoColor] " + state.source +
      (state.backgroundHex ? " taskbar=" + state.backgroundHex : "") +
      " text=" + (whiteText ? "white" : "dark") +
      (typeof state.contrast === "number" ? " contrast=" + state.contrast.toFixed(2) : "") +
      " (" + reason + ")"
    );
  }

  function applyCurrentPalette(reason) {
    state.attempts++;
    if (!settings.enabled || !state.palette) return false;
    var selected = state.palette;
    var changed = state.primary !== selected.primary || state.secondary !== selected.secondary;
    if (!pushNativeColors(selected.primary, selected.secondary)) return false;
    if (changed || lastLoggedPalette !== state.textMode || lastLoggedSource !== state.source) {
      lastLoggedPalette = state.textMode || "";
      lastLoggedSource = state.source || "";
      logApplied(reason);
    }
    return true;
  }

  function applyThemePalette(reason) {
    if (!settings.enabled) return false;
    var dark = systemPrefersDark();
    var luminance = dark ? 0.0 : 1.0;
    var choice = paletteForLuminance(luminance);
    state.backgroundColor = null;
    state.backgroundHex = null;
    state.luminance = luminance;
    state.contrast = choice.contrast;
    state.secondaryContrast = choice.secondaryContrast;
    state.sampleCoverage = null;
    state.textMode = choice.textMode;
    state.palette = choice.palette;
    state.source = "system-theme";
    return applyCurrentPalette(reason);
  }

  function applyTaskbarChoice(entry, reason) {
    if (!settings.enabled || !settings.taskbar || !entry) return false;
    state.backgroundColor = entry.color;
    state.backgroundHex = entry.hex;
    state.luminance = entry.luminance;
    state.contrast = entry.choice.contrast;
    state.secondaryContrast = entry.choice.secondaryContrast;
    state.sampleCoverage = entry.coverage;
    state.captureMs = entry.captureMs;
    state.textMode = entry.choice.textMode;
    state.palette = entry.choice.palette;
    state.source = "taskbar";
    state.captureError = null;
    state.captures++;
    return applyCurrentPalette(reason);
  }

  function toUint(value, fallback) {
    var n = Number(value);
    return isFinite(n) ? (n >>> 0) : fallback;
  }

  function loadSavedColors() {
    return new Promise(function (resolve) {
      var app = betterNcmApp();
      if (!app || typeof app.readConfig !== "function") {
        resolve(savedColors);
        return;
      }
      var promise;
      try {
        promise = Promise.resolve(app.readConfig(TASKBAR_CONFIG_KEY, ""));
      } catch (error) {
        resolve(savedColors);
        return;
      }
      promise.then(function (raw) {
        var data = raw;
        if (typeof raw === "string" && raw) {
          try { data = JSON.parse(raw); } catch (error) {}
        }
        if (data && typeof data === "object") {
          savedColors.primary = toUint(data.color_primary, savedColors.primary);
          savedColors.secondary = toUint(data.color_secondary, savedColors.secondary);
        }
        resolve(savedColors);
      }, function () { resolve(savedColors); });
    });
  }

  function disableAutoAndRestore(reason) {
    interactionSerial++;
    state.palette = null;
    state.textMode = null;
    state.source = "off";
    state.contrast = null;
    state.secondaryContrast = null;
    state.backgroundColor = null;
    state.backgroundHex = null;
    state.captureError = null;
    var serial = interactionSerial;
    loadSavedColors().then(function (colors) {
      if (serial !== interactionSerial) return;
      if (settings.enabled && (settings.taskbar || settings.theme)) return;
      pushNativeColors(colors.primary, colors.secondary);
      console.info("[TaskbarLyricsAutoColor] restored saved TaskbarLyrics colors (" + reason + ")");
    });
  }

  function decodeScreenshot(blob) {
    if (typeof createImageBitmap === "function") {
      return createImageBitmap(blob);
    }
    return new Promise(function (resolve, reject) {
      var url = URL.createObjectURL(blob);
      var image = new Image();
      image.onload = function () {
        URL.revokeObjectURL(url);
        resolve(image);
      };
      image.onerror = function () {
        URL.revokeObjectURL(url);
        reject(new Error("screenshot decode failed"));
      };
      image.src = url;
    });
  }

  function dominantColor(canvas) {
    var ctx = canvas.getContext("2d", { willReadFrequently: true });
    if (!ctx) return null;
    var image = ctx.getImageData(0, 0, canvas.width, canvas.height);
    var data = image.data;
    var bins = 4096;
    var counts = new Uint32Array(bins);
    var sumR = new Float64Array(bins);
    var sumG = new Float64Array(bins);
    var sumB = new Float64Array(bins);
    var total = 0;

    for (var i = 0; i < data.length; i += 4) {
      if (data[i + 3] < 128) continue;
      var r = data[i];
      var g = data[i + 1];
      var b = data[i + 2];
      var key = ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4);
      counts[key]++;
      sumR[key] += r;
      sumG[key] += g;
      sumB[key] += b;
      total++;
    }
    if (!total) return null;

    var best = 0;
    for (var index = 1; index < bins; index++) {
      if (counts[index] > counts[best]) best = index;
    }
    var count = counts[best];
    if (!count) return null;
    return {
      r: Math.round(sumR[best] / count),
      g: Math.round(sumG[best] / count),
      b: Math.round(sumB[best] / count),
      coverage: count / total,
    };
  }

  async function sampleTaskbarColor() {
    var started = performance.now();
    var app = betterNcmApp();
    if (!app || typeof app.takeBackgroundScreenshot !== "function") {
      throw new Error("background screenshot API unavailable");
    }
    var blob = await app.takeBackgroundScreenshot();
    if (!blob || (typeof blob.size === "number" && blob.size === 0)) {
      throw new Error("empty background screenshot");
    }
    var image = await decodeScreenshot(blob);
    try {
      var width = image.width || image.naturalWidth || 0;
      var height = image.height || image.naturalHeight || 0;
      if (!width || !height) throw new Error("invalid screenshot size");

      var bandHeight = Math.max(4, Math.min(24, Math.round(height * 0.01)));
      var sampleWidth = Math.min(SAMPLE_WIDTH, width);
      var sampleHeight = Math.max(1, Math.round(bandHeight * sampleWidth / width));
      if (!samplingCanvas) samplingCanvas = document.createElement("canvas");
      samplingCanvas.width = sampleWidth;
      samplingCanvas.height = sampleHeight;
      var ctx = samplingCanvas.getContext("2d", { willReadFrequently: true });
      if (!ctx) throw new Error("2d canvas unavailable");
      ctx.drawImage(image, 0, height - bandHeight, width, bandHeight, 0, 0, sampleWidth, sampleHeight);
      var color = dominantColor(samplingCanvas);
      if (!color) throw new Error("no opaque taskbar pixels");
      color.captureMs = Math.round(performance.now() - started);
      return color;
    } finally {
      if (typeof image.close === "function") image.close();
    }
  }

  function refreshTaskbarColor(reason) {
    if (capturing || !settings.enabled || !settings.taskbar) return;
    capturing = true;
    var serial = interactionSerial;
    sampleTaskbarColor().then(function (color) {
      capturing = false;
      var luminance = relativeLuminance(color.r, color.g, color.b);
      var choice = paletteForLuminance(luminance);
      var entry = {
        color: { r: color.r, g: color.g, b: color.b },
        hex: rgbToHex(color.r, color.g, color.b),
        luminance: luminance,
        choice: choice,
        coverage: color.coverage,
        captureMs: color.captureMs,
      };
      lastTaskbarChoice = entry;
      sampleRetryCount = 0;
      if (serial !== interactionSerial || !settings.enabled || !settings.taskbar) return;
      applyTaskbarChoice(entry, reason || "sampled");
    }, function (error) {
      capturing = false;
      if (serial !== interactionSerial || !settings.enabled || !settings.taskbar) return;
      state.captureError = String(error && error.message || error);
      if (!state.palette) applyThemePalette("fallback");
      if (sampleRetryCount < 3) {
        sampleRetryCount++;
        window.setTimeout(function () { refreshTaskbarColor("retry"); }, SAMPLE_RETRY_MS);
      }
    });
  }

  function setSetting(name, value) {
    value = !!value;
    if (name === "enabled") {
      settings.enabled = value;
      writeSetting(KEY_ENABLED, value);
      if (!value) {
        disableAutoAndRestore("main-off");
      } else {
        interactionSerial++;
        if (settings.taskbar) {
          if (settings.theme) applyThemePalette("startup-theme-fallback");
          refreshTaskbarColor("enabled-taskbar");
        } else if (settings.theme) {
          applyThemePalette("enabled-theme");
        } else {
          disableAutoAndRestore("no-submode");
        }
      }
      return;
    }
    if (name === "taskbar") {
      settings.taskbar = value;
      writeSetting(KEY_TASKBAR, value);
      if (!settings.enabled) return;
      interactionSerial++;
      if (value) {
        refreshTaskbarColor("enabled-taskbar");
      } else if (settings.theme) {
        applyThemePalette("taskbar-off");
      } else {
        disableAutoAndRestore("no-submode");
      }
      return;
    }
    if (name === "theme") {
      settings.theme = value;
      writeSetting(KEY_THEME, value);
      if (!settings.enabled) return;
      interactionSerial++;
      if (value) {
        applyThemePalette("theme-enabled");
      } else if (settings.taskbar && lastTaskbarChoice) {
        applyTaskbarChoice(lastTaskbarChoice, "theme-off");
      } else if (settings.taskbar) {
        refreshTaskbarColor("theme-off");
      } else {
        disableAutoAndRestore("no-submode");
      }
    }
  }

  function applySoon() {
    [0, 250, 750, 1500, 3000, 6000].forEach(function (delay) {
      window.setTimeout(function () { applyCurrentPalette("startup"); }, delay);
    });
  }

  function registerThemeListener() {
    try {
      var media = window.matchMedia("(prefers-color-scheme: dark)");
      var onChange = function () {
        if (!settings.enabled || !settings.theme) return;
        interactionSerial++;
        applyThemePalette("theme-event");
      };
      if (typeof media.addEventListener === "function") media.addEventListener("change", onChange);
      else if (typeof media.addListener === "function") media.addListener(onChange);
    } catch (error) {
      state.error = String(error && error.message || error);
    }
  }

  function createEl(tag, className, text) {
    var el = document.createElement(tag);
    if (className) el.className = className;
    if (text !== undefined) el.textContent = text;
    return el;
  }

  function createSwitch(input, onChange) {
    var label = createEl("label", "tla-switch");
    var track = createEl("span", "tla-track");
    track.appendChild(createEl("span", "tla-thumb"));
    input.type = "checkbox";
    input.addEventListener("change", function () { onChange(input.checked); });
    label.appendChild(input);
    label.appendChild(track);
    return label;
  }

  function createSettingRow(title, description, checked, onChange, disabled) {
    var row = createEl("div", "tla-row" + (disabled ? " tla-row-disabled" : ""));
    var text = createEl("div", "tla-text");
    text.appendChild(createEl("div", "tla-title", title));
    text.appendChild(createEl("div", "tla-desc", description));
    var input = document.createElement("input");
    input.checked = !!checked;
    input.disabled = !!disabled;
    row.appendChild(text);
    row.appendChild(createSwitch(input, onChange));
    return { row: row, input: input };
  }

  function statusText() {
    if (!settings.enabled) return "自动配色已关闭，使用 TaskbarLyrics 中保存的自定义颜色。";
    if (!settings.taskbar && !settings.theme) return "主开关已开启，但两个子开关都关闭，不会自动调整颜色。";
    if (settings.taskbar && settings.theme) {
      return "两者同时开启：网易云启动或重新开启任务栏颜色时优先按实际任务栏采样；运行中主题变化时按暗亮色模式切换；修改任务栏颜色后需要重启网易云重新采样。";
    }
    if (settings.taskbar) {
      return "当前只根据任务栏颜色：只在启动或重新开启时采样一次；运行中主题变化不会更新，修改任务栏颜色后需重启网易云。";
    }
    return "当前只根据暗亮色模式切换：不进行整屏截图采样，主题变化时立即在深色文字与白色文字之间切换。";
  }

  function createSettingsView() {
    var root = createEl("div", "tla-settings");
    var style = document.createElement("style");
    style.textContent =
      ".tla-settings{--tla-text:#1f2328;--tla-sub:#6b7280;--tla-accent:#1677ff;--tla-card:#fff;--tla-border:#e5e7eb;--tla-off:#c4c9d0;--tla-track:#f3f4f6;font-family:'Microsoft YaHei UI','Segoe UI',sans-serif;color:var(--tla-text);max-width:760px;margin:0 auto;padding:6px 4px 28px;font-size:13px}" +
      ".tla-settings.tla-dark{--tla-text:#e8e9ec;--tla-sub:#8b909a;--tla-accent:#4f9cff;--tla-card:#26262c;--tla-border:#3d3d46;--tla-off:#4a4a54;--tla-track:#1d1d22}" +
      ".tla-settings *{box-sizing:border-box}" +
      ".tla-header{margin-bottom:16px}.tla-heading{font-size:21px;font-weight:700;line-height:1.3}.tla-subtitle{margin-top:4px;color:var(--tla-sub);font-size:12px}" +
      ".tla-section-title{margin:14px 0 7px 2px;font-size:12px;font-weight:600;letter-spacing:.04em;color:var(--tla-sub)}" +
      ".tla-card{overflow:hidden;border:1px solid var(--tla-border);border-radius:12px;background:var(--tla-card)}" +
      ".tla-row{display:flex;align-items:center;justify-content:space-between;gap:24px;padding:15px 17px;background:var(--tla-card);transition:background-color .15s,opacity .15s}" +
      ".tla-row+.tla-row{border-top:1px solid var(--tla-border)}" +
      ".tla-row:hover{background:var(--tla-track)}.tla-row-disabled{opacity:.48}" +
      ".tla-text{min-width:0;flex:1}.tla-title{font-size:14px;font-weight:600;line-height:1.4}.tla-desc{margin-top:3px;font-size:12px;line-height:1.5;color:var(--tla-sub)}" +
      ".tla-children{margin:0 0 0 18px;padding:0 0 0 14px;border-left:3px solid var(--tla-accent)}" +
      ".tla-children .tla-card{border-radius:10px}.tla-children .tla-row{padding:13px 15px}" +
      ".tla-switch{position:relative;display:inline-block;width:44px;height:24px;flex:0 0 auto;cursor:pointer}" +
      ".tla-switch input{position:absolute;opacity:0;width:0;height:0}" +
      ".tla-track{position:absolute;inset:0;border-radius:999px;background:var(--tla-off);transition:background-color .18s}" +
      ".tla-thumb{position:absolute;top:3px;left:3px;width:18px;height:18px;border-radius:50%;background:#fff;box-shadow:0 1px 3px rgba(0,0,0,.3);transition:transform .18s}" +
      ".tla-switch input:checked+.tla-track{background:var(--tla-accent)}" +
      ".tla-switch input:checked+.tla-track .tla-thumb{transform:translateX(20px)}" +
      ".tla-switch input:disabled+.tla-track{opacity:.4;cursor:not-allowed}" +
      ".tla-status{margin-top:14px;padding:10px 12px;border-radius:9px;background:var(--tla-track);color:var(--tla-sub);font-size:12px;line-height:1.55}";
    root.appendChild(style);
    root.appendChild(createEl("div", "tla-header")).appendChild(createEl("div", "tla-heading", "任务栏歌词自动配色"));
    root.lastChild.appendChild(createEl("div", "tla-subtitle", "BetterNCM 可选插件 · 任务栏歌词颜色控制"));
    root.appendChild(createEl("div", "tla-section-title", "主开关"));

    var mainCard = createEl("div", "tla-card");
    var mainRow = createSettingRow(
      "自动调整任务栏歌词颜色",
      "总开关。关闭后停止自动配色，并恢复 TaskbarLyrics 中保存的自定义颜色。",
      settings.enabled,
      function (checked) { setSetting("enabled", checked); updateDisabled(); },
      false
    );
    mainCard.appendChild(mainRow.row);
    root.appendChild(mainCard);

    root.appendChild(createEl("div", "tla-section-title", "子开关（可同时开启或分别关闭）"));
    var childWrap = createEl("div", "tla-children");
    var childCard = createEl("div", "tla-card");
    var taskbarRow = createSettingRow(
      "根据任务栏颜色",
      "启动或重新开启时采样任务栏实际背景亮度，支持紫色等彩色任务栏；任务栏颜色改变后需要重启网易云。",
      settings.taskbar,
      function (checked) { setSetting("taskbar", checked); updateDisabled(); },
      false
    );
    var themeRow = createSettingRow(
      "根据暗亮色模式切换",
      "跟随 Windows 浅色/深色模式，立即在深色文字与白色文字之间切换；不进行整屏截图。",
      settings.theme,
      function (checked) { setSetting("theme", checked); updateDisabled(); },
      false
    );
    childCard.appendChild(taskbarRow.row);
    childCard.appendChild(themeRow.row);
    childWrap.appendChild(childCard);
    root.appendChild(childWrap);
    var status = createEl("div", "tla-status");
    root.appendChild(status);

    function updateDisabled() {
      taskbarRow.input.disabled = !settings.enabled;
      themeRow.input.disabled = !settings.enabled;
      taskbarRow.row.className = "tla-row" + (settings.enabled ? "" : " tla-row-disabled");
      themeRow.row.className = "tla-row" + (settings.enabled ? "" : " tla-row-disabled");
      status.textContent = statusText();
    }
    updateDisabled();

    try {
      Promise.resolve(betterncm.app.isLightTheme()).then(function (isLight) {
        if (isLight === false || isLight === 0 || isLight === "false" || isLight === "0") {
          root.className = "tla-settings tla-dark";
        }
      });
    } catch (error) {}
    return root;
  }

  try {
    if (plugin && typeof plugin.onConfig === "function") {
      plugin.onConfig(function () { return createSettingsView(); });
    }
  } catch (error) {
    console.error("[TaskbarLyricsAutoColor] register config UI failed:", error);
  }

  registerThemeListener();
  window.setInterval(function () { applyCurrentPalette("reapply"); }, REAPPLY_MS);

  loadSettingsFromFile().then(function () {
    return loadSavedColors();
  }).then(function () {
    if (!settings.enabled) {
      state.source = "off";
      return;
    }
    if (settings.taskbar) {
      if (settings.theme) applyThemePalette("startup-theme-fallback");
      refreshTaskbarColor("startup");
    } else if (settings.theme) {
      applyThemePalette("startup-theme");
    } else {
      state.source = "off";
      disableAutoAndRestore("no-submode");
    }
    applySoon();
  });

  console.info("[TaskbarLyricsAutoColor] loaded");
})();
