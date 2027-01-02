(function () {
  "use strict";

  var POLL_MS = 700;
  var RETRY_MS = 10000;
  var requestId = null;
  var requestSequence = 0;
  var failedAt = Object.create(null);
  var warnedAt = Object.create(null);
  var aliasTimer = null;
  var pollTimer = null;

  // Native BetterNCM 1.3.4 keeps only one callback per channel event. RNP registers
  // audioplayer.onPlayProgress/onPlayState when its detailed page mounts, which replaces
  // TaskBarLyrics' callbacks and freezes the taskbar lyrics. Fan out each event to all
  // registered listeners instead, before either plugin registers its callbacks.
  function installChannelMultiplexer() {
    if (window.__lyricsNativeBridgeChannelMultiplexer) return;
    var ch = window.channel;
    if (!ch || typeof ch.registerCall !== "function") return;
    try {
      var originalRegister = ch.registerCall.bind(ch);
      var listeners = Object.create(null);
      function makeDispatcher(name) {
        return function () {
          var list = listeners[name];
          if (!list || !list.length) return;
          var args = arguments;
          list.slice().forEach(function (callback) {
            try {
              callback.apply(ch, args);
            } catch (e) {
              console.error("[LyricsNativeBridge] channel listener failed for " + name, e);
            }
          });
        };
      }
      ch.registerCall = function (name, callback) {
        if (typeof callback !== "function") return originalRegister(name, callback);
        var list = listeners[name] || (listeners[name] = []);
        list.push(callback);
        if (list.length === 1) return originalRegister(name, makeDispatcher(name));
        return undefined;
      };
      window.__lyricsNativeBridgeChannelMultiplexer = { listeners: listeners };
    } catch (e) {
      console.warn("[LyricsNativeBridge] could not install channel multiplexer", e);
    }
  }

  function lyricsUrl(id) {
    return "https://music.163.com/api/song/lyric/v1?tv=0&lv=0&rv=0&kv=0&yv=0&ytv=0&yrv=0&cp=false&id=" + encodeURIComponent(id);
  }

  function currentSongId() {
    try {
      var api = window.InfLinkApi;
      if (api && typeof api.getCurrentSong === "function") {
        var song = api.getCurrentSong();
        var id = song && (song.ncmId || song.trackId || song.id);
        if (id !== undefined && id !== null && /^\d+$/.test(String(id))) return String(id);
      }
    } catch (e) {}
    return "";
  }

  function rnpHasLyricsFor(id) {
    try {
      var current = window.currentLyrics;
      return !!(current && typeof current.hash === "string" && current.hash.indexOf(id + "-") === 0);
    } catch (e) {
      return false;
    }
  }

  // LyricBar 0.3.6 and parts of RNP 3.0.2 still query the NCM 2.x #main-player anchor.
  // A hidden inert anchor preserves getAttribute("data-log") behavior without changing NCM 3.x layout.
  function ensureLegacyPlayerAnchor() {
    if (document.getElementById("main-player") || !document.body) return;
    var anchor = document.createElement("div");
    anchor.id = "main-player";
    anchor.setAttribute("data-log", "");
    anchor.setAttribute("aria-hidden", "true");
    anchor.style.display = "none";
    document.body.appendChild(anchor);
  }

  async function syncLyrics() {
    ensureLegacyPlayerAnchor();
    if (typeof window.onProcessLyrics !== "function") return;
    var id = currentSongId();
    if (!id || rnpHasLyricsFor(id) || requestId === id) return;
    if (failedAt[id] && Date.now() - failedAt[id] < RETRY_MS) return;

    var sequence = ++requestSequence;
    requestId = id;
    try {
      var response = await fetch(lyricsUrl(id), { cache: "no-store", credentials: "omit" });
      if (!response.ok) throw new Error("HTTP " + response.status);
      var data = await response.json();
      if (sequence !== requestSequence || currentSongId() !== id) return;
      if (typeof window.onProcessLyrics !== "function") return;
      window.onProcessLyrics(data, id);
      failedAt[id] = 0;
      console.info("[LyricsNativeBridge] lyrics fed to RefinedNowPlaying for song " + id);
    } catch (e) {
      failedAt[id] = Date.now();
      if (!warnedAt[id]) {
        warnedAt[id] = true;
        console.warn("[LyricsNativeBridge] lyric fetch failed for song " + id + ": " + (e && e.message || e));
      }
    } finally {
      if (sequence === requestSequence) requestId = null;
    }
  }

  installChannelMultiplexer();
  ensureLegacyPlayerAnchor();
  aliasTimer = window.setInterval(ensureLegacyPlayerAnchor, 500);
  pollTimer = window.setInterval(syncLyrics, POLL_MS);
  syncLyrics();

  window.addEventListener("beforeunload", function () {
    window.clearInterval(aliasTimer);
    window.clearInterval(pollTimer);
  });
})();
