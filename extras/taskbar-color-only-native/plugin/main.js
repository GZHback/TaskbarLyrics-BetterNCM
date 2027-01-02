(function () {
  "use strict";

  var OVERLAY = "http://127.0.0.1:62335";
  var native = window.betterncm_native && window.betterncm_native.native_plugin;
  if (!native || typeof native.call !== "function" || native.__taskbarLyricsColorOnlyInstalled) return;
  native.__taskbarLyricsColorOnlyInstalled = true;
  var originalCall = native.call;

  var dark = false;
  try { dark = !!(window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches); } catch (error) {}
  var state = {
    overlayHealthy: false,
    customActive: false,
    primary: " ",
    secondary: " ",
    activeOffset: -1,
    activeLength: 0,
    activeProgress: 0,
    rawEffect: 2,
    primaryColor: dark ? 4294967295 : 4279900698,
    secondaryColor: dark ? 4294967295 : 4282203453,
    fontFamily: "yyb",
    sizePrimary: 18,
    sizeSecondary: 14,
    weightPrimary: 500,
    weightSecondary: 400,
    slopePrimary: 0,
    slopeSecondary: 0,
    alignPrimary: 2,
    alignSecondary: 2,
    lineSpacing: 1,
    posts: 0,
    lastPostAt: 0,
    lastError: null,
    launchScheduled: false,
    lastLaunchAt: 0,
    lastLaunchOk: null,
    lastLaunchError: null,
  };
  window.__taskbarLyricsColorOnlyState = state;

  var sending = false;
  var dirty = false;
  var postScheduled = false;
  var launchScheduled = false;

  function overlayExecutablePath() {
    try {
      var nativeApp = window.betterncm_native && window.betterncm_native.app;
      if (!nativeApp || typeof nativeApp.datapath !== "function") return "";
      var dataPath = String(nativeApp.datapath() || "");
      if (!dataPath) return "";
      return dataPath.replace(/[\\/]+$/, "") +
        "\\plugins_runtime\\TaskbarLyricsColorOnly\\TaskbarLyricsColorOverlay.exe";
    } catch (error) {
      state.lastLaunchError = String(error && error.message || error);
      return "";
    }
  }

  // The native overlay is bundled in this plugin and started with a lease.
  // The plugin's two-second /health ping renews the lease; if BetterNCM or
  // this plugin stops running, the overlay exits on its own.
  function scheduleOverlayLaunch() {
    if (state.overlayHealthy || launchScheduled) return;
    var app = window.betterncm && window.betterncm.app;
    if (!app || typeof app.exec !== "function") return;
    launchScheduled = true;
    state.launchScheduled = true;
    try {
      var executable = overlayExecutablePath();
      if (!executable) {
        launchScheduled = false;
        state.launchScheduled = false;
        return;
      }
      var command = "\"" + executable + "\" --lease";
      state.lastLaunchAt = Date.now();
      state.lastLaunchOk = null;
      state.lastLaunchError = null;
      Promise.resolve(app.exec(command, false, false)).then(function (ok) {
        state.lastLaunchOk = !!ok;
      }, function (error) {
        state.lastLaunchError = String(error && error.message || error);
      }).then(function () {
        window.setTimeout(function () {
          launchScheduled = false;
          state.launchScheduled = false;
        }, 2500);
      }, function () {
        window.setTimeout(function () {
          launchScheduled = false;
          state.launchScheduled = false;
        }, 2500);
      });
    } catch (error) {
      state.lastLaunchError = String(error && error.message || error);
      launchScheduled = false;
      state.launchScheduled = false;
    }
  }

  function rawConfig(key, value) {
    try {
      originalCall.call(native, "taskbar_lyrics.config", [String(key), String(value)]);
      return true;
    } catch (error) {
      state.lastError = String(error && error.message || error);
      return false;
    }
  }

  function payload() {
    return {
      primary: state.primary,
      secondary: state.secondary,
      activeOffset: state.activeOffset,
      activeLength: state.activeLength,
      activeProgress: state.activeProgress,
      effect: state.rawEffect,
      colorPrimary: state.primaryColor,
      colorSecondary: state.secondaryColor,
      fontFamily: state.fontFamily,
      sizePrimary: state.sizePrimary,
      sizeSecondary: state.sizeSecondary,
      weightPrimary: state.weightPrimary,
      weightSecondary: state.weightSecondary,
      slopePrimary: state.slopePrimary,
      slopeSecondary: state.slopeSecondary,
      alignPrimary: state.alignPrimary,
      alignSecondary: state.alignSecondary,
      lineSpacing: state.lineSpacing,
    };
  }

  function postState() {
    if (!state.overlayHealthy) return;
    if (sending) { dirty = true; return; }
    sending = true;
    var body = JSON.stringify(payload());
    fetch(OVERLAY + "/state", {
      method: "POST",
      headers: { "Content-Type": "text/plain" },
      body: body,
      cache: "no-store",
    }).then(function (response) {
      if (!response.ok) throw new Error("HTTP " + response.status);
      return response.text();
    }).then(function () {
      state.posts++;
      state.lastPostAt = Date.now();
      state.lastError = null;
    }).catch(function (error) {
      state.lastError = String(error && error.message || error);
      setHealthy(false);
    }).then(function () {
      sending = false;
      if (dirty) { dirty = false; postState(); }
    }, function () {
      sending = false;
      if (dirty) { dirty = false; postState(); }
    });
  }

  // Coalesce the active_offset/active_length and other bursty config calls
  // into at most one state POST per event-loop turn.
  function schedulePost() {
    if (postScheduled) return;
    postScheduled = true;
    window.setTimeout(function () {
      postScheduled = false;
      postState();
    }, 0);
  }

  function applyNativePresentation() {
    var custom = state.overlayHealthy && Number(state.rawEffect) > 0 &&
      !!state.primary && state.primary.trim().length > 0;
    state.customActive = custom;
    rawConfig("karaoke_effect", custom ? "0" : String(state.rawEffect));
    rawConfig("color_primary", custom ? "0" : String(state.primaryColor));
    rawConfig("color_secondary", custom ? "0" : String(state.secondaryColor));
    try {
      originalCall.call(native, "taskbar_lyrics.update", []);
      originalCall.call(native, "taskbar_lyrics.redraw", []);
    } catch (error) { state.lastError = String(error && error.message || error); }
  }

  function setHealthy(healthy) {
    healthy = !!healthy;
    if (state.overlayHealthy === healthy) return;
    state.overlayHealthy = healthy;
    applyNativePresentation();
    if (healthy) postState();
  }

  function ping() {
    fetch(OVERLAY + "/health", { cache: "no-store" }).then(function (response) {
      if (!response.ok) throw new Error("HTTP " + response.status);
      return response.json();
    }).then(function (data) {
      setHealthy(!!(data && data.ok));
      if (!state.overlayHealthy) scheduleOverlayLaunch();
    }, function (error) {
      state.lastError = String(error && error.message || error);
      setHealthy(false);
      scheduleOverlayLaunch();
    });
  }

  function send(name, args) {
    return originalCall.call(native, name, args);
  }

  function parseIntSafe(value, fallback) {
    var n = parseInt(String(value), 10);
    return isFinite(n) ? n : fallback;
  }

  function parseNumberSafe(value, fallback) {
    var n = Number(value);
    return isFinite(n) ? n : fallback;
  }

  native.call = function (name, args) {
    try {
      if (name === "taskbar_lyrics.config" && Array.isArray(args) && args.length >= 2) {
        var key = String(args[0]);
        var value = String(args[1]);
        if (key === "lyric_primary") {
          state.primary = value;
          if (state.overlayHealthy) applyNativePresentation();
          schedulePost();
          return send(name, args);
        }
        if (key === "lyric_secondary") {
          state.secondary = value;
          schedulePost();
          return send(name, args);
        }
        if (key === "active_offset") {
          state.activeOffset = parseIntSafe(value, -1);
          schedulePost();
          return send(name, args);
        }
        if (key === "active_length") {
          state.activeLength = parseIntSafe(value, 0);
          schedulePost();
          return send(name, args);
        }
        if (key === "active_progress") {
          state.activeProgress = parseIntSafe(value, 0);
          // The color-only overlay does not use sub-word progress. Avoid a
          // state POST/redraw for every 50 ms progress tick; only word/line
          // changes and presentation settings affect what is drawn.
          return send(name, args);
        }
        if (key === "karaoke_effect") {
          state.rawEffect = parseIntSafe(value, 0);
          applyNativePresentation();
          schedulePost();
          return true;
        }
        if (key === "color_primary") {
          var pc = parseNumberSafe(value, state.primaryColor);
          state.primaryColor = pc >>> 0;
          applyNativePresentation();
          schedulePost();
          return true;
        }
        if (key === "color_secondary") {
          state.secondaryColor = parseNumberSafe(value, state.secondaryColor) >>> 0;
          schedulePost();
          if (state.customActive) return send(name, [key, "0"]);
          return send(name, args);
        }
        var layout = {
          font_family: ["fontFamily", "string"],
          size_primary: ["sizePrimary", "number"],
          size_secondary: ["sizeSecondary", "number"],
          weight_primary: ["weightPrimary", "int"],
          weight_secondary: ["weightSecondary", "int"],
          slope_primary: ["slopePrimary", "int"],
          slope_secondary: ["slopeSecondary", "int"],
          align_primary: ["alignPrimary", "int"],
          align_secondary: ["alignSecondary", "int"],
          line_spacing: ["lineSpacing", "number"],
        }[key];
        if (layout) {
          state[layout[0]] = layout[1] === "string" ? value : layout[1] === "int" ? parseIntSafe(value, state[layout[0]]) : parseNumberSafe(value, state[layout[0]]);
          schedulePost();
          return send(name, args);
        }
      }
    } catch (error) {
      state.lastError = String(error && error.message || error);
    }
    return send(name, args);
  };

  ping();
  setInterval(ping, 2000);
  console.info("[TaskbarLyricsColorOnly] loaded");
})();
