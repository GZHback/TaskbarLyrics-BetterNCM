using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Net;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Threading;

namespace TaskbarLyricsColorOnly
{
    public static class Native
    {
        public const uint SWP_NOSIZE = 0x0001;
        public const uint SWP_NOMOVE = 0x0002;
        public const uint SWP_NOACTIVATE = 0x0010;
        public const uint SWP_SHOWWINDOW = 0x0040;
        public const uint SWP_HIDEWINDOW = 0x0080;
        public const uint SWP_NOOWNERZORDER = 0x0200;
        public static readonly IntPtr HWND_TOPMOST = new IntPtr(-1);

        [StructLayout(LayoutKind.Sequential)]
        public struct RECT { public int Left, Top, Right, Bottom; }

        [StructLayout(LayoutKind.Sequential)]
        public struct MONITORINFO
        {
            public int cbSize;
            public RECT rcMonitor;
            public RECT rcWork;
            public uint dwFlags;
        }

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern IntPtr FindWindow(string className, string windowName);

        [DllImport("user32.dll")]
        public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);

        [DllImport("user32.dll")]
        public static extern bool IsWindowVisible(IntPtr hWnd);

        [DllImport("user32.dll")]
        public static extern IntPtr GetForegroundWindow();

        [DllImport("user32.dll")]
        public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint processId);

        [DllImport("user32.dll")]
        public static extern IntPtr MonitorFromWindow(IntPtr hWnd, uint flags);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        public static extern bool GetMonitorInfo(IntPtr monitor, ref MONITORINFO info);

        [DllImport("dwmapi.dll")]
        public static extern int DwmGetWindowAttribute(IntPtr hWnd, int attribute, out RECT value, int size);

        [DllImport("user32.dll")]
        public static extern bool SetWindowPos(IntPtr hWnd, IntPtr insertAfter, int x, int y, int cx, int cy, uint flags);

        [DllImport("user32.dll")]
        public static extern int GetWindowLong(IntPtr hWnd, int index);

        [DllImport("user32.dll")]
        public static extern int SetWindowLong(IntPtr hWnd, int index, int value);
    }

    public sealed class LyricState
    {
        public string Primary = " ";
        public string Secondary = " ";
        public int ActiveOffset = -1;
        public int ActiveLength = 0;
        public int ActiveProgress = 0;
        public int Effect = 0;
        public long ColorPrimary = unchecked((long)0xFFFFFFFFu);
        public long ColorSecondary = unchecked((long)0xFFFFFFFFu);
        public string FontFamily = "yyb";
        public double SizePrimary = 18;
        public double SizeSecondary = 14;
        public int WeightPrimary = 500;
        public int WeightSecondary = 400;
        public int SlopePrimary = 0;
        public int SlopeSecondary = 0;
        public double LineSpacing = 0;

        public LyricState Clone()
        {
            return (LyricState)MemberwiseClone();
        }
    }

    public static class Shared
    {
        public static readonly object Gate = new object();
        private static LyricState state = new LyricState();
        private static long version = 1;
        private static int renderCount;
        public static event Action Changed;

        public static void Update(Dictionary<string, object> d)
        {
            lock (Gate)
            {
                state.Primary = Str(d, "primary", state.Primary);
                state.Secondary = Str(d, "secondary", state.Secondary);
                state.ActiveOffset = Int(d, "activeOffset", state.ActiveOffset);
                state.ActiveLength = Int(d, "activeLength", state.ActiveLength);
                state.ActiveProgress = Int(d, "activeProgress", state.ActiveProgress);
                state.Effect = Int(d, "effect", state.Effect);
                state.ColorPrimary = Long(d, "colorPrimary", state.ColorPrimary);
                state.ColorSecondary = Long(d, "colorSecondary", state.ColorSecondary);
                state.FontFamily = Str(d, "fontFamily", state.FontFamily);
                state.SizePrimary = Double(d, "sizePrimary", state.SizePrimary);
                state.SizeSecondary = Double(d, "sizeSecondary", state.SizeSecondary);
                state.WeightPrimary = Int(d, "weightPrimary", state.WeightPrimary);
                state.WeightSecondary = Int(d, "weightSecondary", state.WeightSecondary);
                state.SlopePrimary = Int(d, "slopePrimary", state.SlopePrimary);
                state.SlopeSecondary = Int(d, "slopeSecondary", state.SlopeSecondary);
                state.LineSpacing = Double(d, "lineSpacing", state.LineSpacing);
                version++;
                Monitor.PulseAll(Gate);
            }
            var handler = Changed;
            if (handler != null)
            {
                try { handler(); } catch { }
            }
        }

        public static LyricState Snapshot(out long ver)
        {
            lock (Gate)
            {
                ver = version;
                return state.Clone();
            }
        }

        public static long Version
        {
            get { lock (Gate) { return version; } }
        }

        public static void NoteRender()
        {
            Interlocked.Increment(ref renderCount);
        }

        public static int RenderCount { get { return renderCount; } }

        private static string Str(Dictionary<string, object> d, string key, string fallback)
        {
            object v;
            if (d.TryGetValue(key, out v) && v != null) return Convert.ToString(v, CultureInfo.InvariantCulture);
            return fallback;
        }

        private static int Int(Dictionary<string, object> d, string key, int fallback)
        {
            object v;
            if (d.TryGetValue(key, out v) && v != null)
            {
                try { return Convert.ToInt32(v, CultureInfo.InvariantCulture); } catch { }
            }
            return fallback;
        }

        private static long Long(Dictionary<string, object> d, string key, long fallback)
        {
            object v;
            if (d.TryGetValue(key, out v) && v != null)
            {
                try { return Convert.ToInt64(v, CultureInfo.InvariantCulture); } catch { }
            }
            return fallback;
        }

        private static double Double(Dictionary<string, object> d, string key, double fallback)
        {
            object v;
            if (d.TryGetValue(key, out v) && v != null)
            {
                try { return Convert.ToDouble(v, CultureInfo.InvariantCulture); } catch { }
            }
            return fallback;
        }
    }

    public static class Log
    {
        private static readonly object Gate = new object();
        public static readonly bool Verbose = string.Equals(
            Environment.GetEnvironmentVariable("TASKBAR_LYRICS_OVERLAY_DEBUG"),
            "1",
            StringComparison.Ordinal);
        public static string Path = "";
        public static void Write(string message)
        {
            try
            {
                lock (Gate)
                {
                    if (string.IsNullOrEmpty(Path)) return;
                    var info = new FileInfo(Path);
                    if (info.Exists && info.Length > 1024 * 1024)
                    {
                        string old = Path + ".old";
                        try { File.Delete(old); } catch { }
                        try { File.Move(Path, old); } catch { }
                    }
                    File.AppendAllText(Path, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + " " + message + Environment.NewLine, new UTF8Encoding(false));
                }
            }
            catch { }
        }
    }

    public static class StateServer
    {
        private static HttpListener listener;
        private static JavaScriptSerializer serializer = new JavaScriptSerializer();

        public static void Start(int port)
        {
            listener = new HttpListener();
            listener.Prefixes.Add("http://127.0.0.1:" + port + "/");
            listener.Start();
            var thread = new Thread(Loop);
            thread.IsBackground = true;
            thread.Start();
            Log.Write("State server listening on " + port);
        }

        private static void Loop()
        {
            while (listener.IsListening)
            {
                HttpListenerContext ctx;
                try { ctx = listener.GetContext(); }
                catch { break; }
                ThreadPool.QueueUserWorkItem(Handle, ctx);
            }
        }

        private static void Handle(object state)
        {
            HttpListenerContext ctx = (HttpListenerContext)state;
            try
            {
                var req = ctx.Request;
                var resp = ctx.Response;
                resp.Headers["Access-Control-Allow-Origin"] = "*";
                resp.Headers["Access-Control-Allow-Headers"] = "*";
                resp.Headers["Access-Control-Allow-Methods"] = "GET, POST, OPTIONS";
                resp.Headers["Cache-Control"] = "no-store";
                if (req.HttpMethod == "OPTIONS")
                {
                    resp.StatusCode = 204;
                    resp.Close();
                    return;
                }
                string body;
                if (req.Url.AbsolutePath == "/state" && req.HttpMethod == "POST")
                {
                    using (var reader = new StreamReader(req.InputStream, Encoding.UTF8))
                        body = reader.ReadToEnd();
                    var dict = serializer.Deserialize<Dictionary<string, object>>(body);
                    if (dict == null) dict = new Dictionary<string, object>();
                    Shared.Update(dict);
                    body = "{\"ok\":true}";
                }
                else if (req.Url.AbsolutePath == "/health")
                {
                    body = "{\"ok\":true,\"service\":\"TaskbarLyricsColorOnly\",\"pid\":" + System.Diagnostics.Process.GetCurrentProcess().Id + ",\"renders\":" + Shared.RenderCount + "}";
                }
                else
                {
                    resp.StatusCode = 404;
                    body = "{\"error\":\"not found\"}";
                }
                byte[] bytes = Encoding.UTF8.GetBytes(body);
                resp.ContentType = "application/json; charset=utf-8";
                resp.ContentLength64 = bytes.Length;
                resp.OutputStream.Write(bytes, 0, bytes.Length);
                resp.Close();
            }
            catch (Exception ex)
            {
                Log.Write("State server error: " + ex.Message);
                try { ctx.Response.Abort(); } catch { }
            }
        }
    }

    public sealed class OverlayElement : FrameworkElement
    {
        private struct LayoutKey
        {
            public string Primary;
            public string Secondary;
            public string FontFamily;
            public double SizePrimary;
            public double SizeSecondary;
            public double Width;
            public double Height;
            public double LineSpacing;
            public double Dpi;
            public int WeightPrimary;
            public int WeightSecondary;
            public int SlopePrimary;
            public int SlopeSecondary;
            public long ColorPrimary;
            public long ColorSecondary;
            public bool Active;

            public bool Equals(LayoutKey other)
            {
                return this.Primary == other.Primary &&
                    this.Secondary == other.Secondary &&
                    this.FontFamily == other.FontFamily &&
                    this.SizePrimary == other.SizePrimary &&
                    this.SizeSecondary == other.SizeSecondary &&
                    this.Width == other.Width &&
                    this.Height == other.Height &&
                    this.LineSpacing == other.LineSpacing &&
                    this.Dpi == other.Dpi &&
                    this.WeightPrimary == other.WeightPrimary &&
                    this.WeightSecondary == other.WeightSecondary &&
                    this.SlopePrimary == other.SlopePrimary &&
                    this.SlopeSecondary == other.SlopeSecondary &&
                    this.ColorPrimary == other.ColorPrimary &&
                    this.ColorSecondary == other.ColorSecondary &&
                    this.Active == other.Active;
            }
        }

        private static readonly Brush ActiveShadowBrush = FrozenBrush(Color.FromArgb(20, 0, 0, 0));
        private static readonly CultureInfo UiCulture = CultureInfo.GetCultureInfo("zh-CN");
        private string lastLoggedKey = "";
        private bool hasLayout;
        private LayoutKey layout;
        private FormattedText cachedPrimary;
        private FormattedText cachedSecondary;
        private Typeface cachedPrimaryFace;
        private Brush cachedActiveBrush;
        private Point cachedOrigin;
        private double cachedMargin;
        private Rect cachedFullInk;
        private double cachedSecondaryInkCenter;
        private double cachedTargetShift;

        private static Brush FrozenBrush(Color color)
        {
            var brush = new SolidColorBrush(color);
            brush.Freeze();
            return brush;
        }

        protected override void OnRender(DrawingContext dc)
        {
            base.OnRender(dc);
            double width = ActualWidth;
            double height = ActualHeight;
            if (width <= 2 || height <= 2) return;
            long version;
            LyricState s = Shared.Snapshot(out version);
            Shared.NoteRender();
            string primary = s.Primary ?? "";
            if (primary.Length == 0) return;
            // With the highlight disabled the native TaskbarLyrics window owns
            // both lines; drawing here too would double-render them.
            if (s.Effect <= 0) return;

            double dpi = 1.0;
            try { dpi = VisualTreeHelper.GetDpi(this).PixelsPerDip; } catch { }

            bool active = s.Effect > 0 && s.ActiveOffset >= 0 && s.ActiveLength > 0 &&
                s.ActiveOffset + s.ActiveLength <= primary.Length;

            Color baseColor = ToColor(s.ColorPrimary);
            Color secondaryColor = ToColor(s.ColorSecondary);
            string secondary = string.IsNullOrEmpty(s.Secondary) ? " " : s.Secondary;
            LayoutKey key = new LayoutKey();
            key.Primary = primary;
            key.Secondary = secondary;
            key.FontFamily = s.FontFamily ?? "";
            key.SizePrimary = s.SizePrimary;
            key.SizeSecondary = s.SizeSecondary;
            key.Width = width;
            key.Height = height;
            key.LineSpacing = s.LineSpacing;
            key.Dpi = dpi;
            key.WeightPrimary = s.WeightPrimary;
            key.WeightSecondary = s.WeightSecondary;
            key.SlopePrimary = s.SlopePrimary;
            key.SlopeSecondary = s.SlopeSecondary;
            key.ColorPrimary = s.ColorPrimary;
            key.ColorSecondary = s.ColorSecondary;
            key.Active = active;
            if (!hasLayout || !key.Equals(layout))
            {
                layout = key;
                hasLayout = true;
                RebuildLayout(s, primary, secondary, width, height, dpi, active, baseColor, secondaryColor);
            }

            FormattedText ft = cachedPrimary;
            FormattedText ft2 = cachedSecondary;
            Point origin = cachedOrigin;
            double margin = cachedMargin;
            double secondaryInkCenter = cachedSecondaryInkCenter;
            double smoothedShift = cachedTargetShift;

            FormattedText activeText = null;
            FormattedText activeLargeText = null;
            Point activeOrigin = new Point();
            Point activeLargeOrigin = new Point();
            Rect activeBounds = Rect.Empty;
            Rect activeSoloInk = Rect.Empty;
            const double activeScale = 1.08;

            if (active)
            {
                try
                {
                    string activeString = primary.Substring(s.ActiveOffset, s.ActiveLength);
                    activeText = new FormattedText(activeString, UiCulture, FlowDirection.LeftToRight, cachedPrimaryFace, s.SizePrimary, cachedActiveBrush, dpi);
                    Geometry rangeGeometry = ft.BuildHighlightGeometry(origin, s.ActiveOffset, s.ActiveLength);
                    Geometry soloGeometry = activeText.BuildHighlightGeometry(new Point(0, 0), 0, activeString.Length);
                    if (rangeGeometry != null && !rangeGeometry.IsEmpty() && soloGeometry != null && !soloGeometry.IsEmpty())
                    {
                        Rect rangeBounds = rangeGeometry.Bounds;
                        activeSoloInk = soloGeometry.Bounds;
                        activeOrigin = new Point(rangeBounds.Left - activeSoloInk.Left, rangeBounds.Top - activeSoloInk.Top);
                        activeBounds = new Rect(
                            activeOrigin.X + activeSoloInk.Left,
                            activeOrigin.Y + activeSoloInk.Top,
                            Math.Max(0.1, activeSoloInk.Width),
                            Math.Max(0.1, activeSoloInk.Height));
                        // Rasterise the enlarged word directly at its larger font
                        // size instead of scaling a pre-rasterised glyph. This
                        // keeps DirectWrite edges crisp and avoids a fuzzy halo.
                        activeLargeText = new FormattedText(activeString, UiCulture, FlowDirection.LeftToRight, cachedPrimaryFace, s.SizePrimary * activeScale, cachedActiveBrush, dpi);
                        Geometry largeGeometry = activeLargeText.BuildHighlightGeometry(new Point(0, 0), 0, activeString.Length);
                        if (largeGeometry != null && !largeGeometry.IsEmpty())
                        {
                            Rect lb = largeGeometry.Bounds;
                            double acx = activeBounds.Left + activeBounds.Width / 2.0;
                            double baselineY = activeOrigin.Y + activeText.Baseline;
                            activeLargeOrigin = new Point(
                                acx - (lb.Left + lb.Width / 2.0),
                                baselineY - activeLargeText.Baseline);
                        }
                        else
                        {
                            activeLargeText = null;
                        }
                    }
                }
                catch { activeText = null; activeLargeText = null; activeBounds = Rect.Empty; }
            }

            // Draw the dim base primary line. When a word is enlarged, cut the
            // original unscaled copy out underneath it; otherwise the moved
            // glyphs of the enlarged word leave a visible double-image ghost.
            if (activeText != null && !activeBounds.IsEmpty)
            {
                Rect cutout = activeBounds;
                cutout.Inflate(0.8, 0.8);
                Geometry outsideActive = new CombinedGeometry(
                    GeometryCombineMode.Exclude,
                    new RectangleGeometry(new Rect(0, 0, width, height)),
                    new RectangleGeometry(cutout));
                dc.PushClip(outsideActive);
                dc.DrawText(ft, origin);
                dc.Pop();
            }
            else
            {
                dc.DrawText(ft, origin);
            }

            // The translation stays at a static visual centre of the unscaled
            // primary line; it does not follow individual highlighted words.
            double secondaryX = width / 2.0 + smoothedShift - secondaryInkCenter;
            double secondaryY = margin + ft.Height + s.LineSpacing;
            dc.DrawText(ft2, new Point(secondaryX, secondaryY));

            // Restore the original enlarged + soft-shadow highlight on the active
            // range, but keep the normal colour-only dimming of everything else.
            if (activeLargeText != null && !activeBounds.IsEmpty)
            {
                // One faint lower shadow only; the old six-layer halo made the
                // glyph edges look dirty, especially on the light taskbar.
                activeLargeText.SetForegroundBrush(ActiveShadowBrush);
                dc.DrawText(activeLargeText, new Point(activeLargeOrigin.X, activeLargeOrigin.Y + 1.0));
                activeLargeText.SetForegroundBrush(cachedActiveBrush);
                dc.DrawText(activeLargeText, activeLargeOrigin);
            }

            if (Log.Verbose)
            {
                string logKey = width + "x" + height + "|" + s.ActiveOffset + "|" + s.ActiveLength + "|" + s.Effect + "|" + primary;
                if (logKey != lastLoggedKey)
                {
                    lastLoggedKey = logKey;
                    Log.Write("render " + width + "x" + height + " margin=" + margin.ToString("0.00", CultureInfo.InvariantCulture) +
                        " pW=" + ft.Width.ToString("0.00", CultureInfo.InvariantCulture) + " pH=" + ft.Height.ToString("0.00", CultureInfo.InvariantCulture) +
                        " sH=" + ft2.Height.ToString("0.00", CultureInfo.InvariantCulture) + " origin=" + origin.X.ToString("0.00", CultureInfo.InvariantCulture) + "," + origin.Y.ToString("0.00", CultureInfo.InvariantCulture) +
                        " active=" + active + " offset=" + s.ActiveOffset + " len=" + s.ActiveLength +
                        " shift=" + smoothedShift.ToString("0.00", CultureInfo.InvariantCulture) +
                        " target=" + cachedTargetShift.ToString("0.00", CultureInfo.InvariantCulture) + " text=" + primary);
                }
            }
        }

        private void RebuildLayout(
            LyricState s,
            string primary,
            string secondary,
            double width,
            double height,
            double dpi,
            bool active,
            Color baseColor,
            Color secondaryColor)
        {
            FontFamily family;
            try { family = new FontFamily(s.FontFamily); }
            catch { family = new FontFamily("Microsoft YaHei UI"); }
            FontWeight weight = FontWeight.FromOpenTypeWeight(Math.Max(1, Math.Min(999, s.WeightPrimary)));
            FontStyle style = s.SlopePrimary == 2 ? FontStyles.Italic : s.SlopePrimary == 1 ? FontStyles.Oblique : FontStyles.Normal;
            Typeface face = new Typeface(family, style, weight, FontStretches.Normal);

            byte baseAlpha = active ? (byte)Math.Min((int)baseColor.A, 128) : baseColor.A;
            Color dimColor = Color.FromArgb(baseAlpha, baseColor.R, baseColor.G, baseColor.B);
            Brush dimBrush = FrozenBrush(dimColor);
            try
            {
                cachedPrimary = new FormattedText(primary, UiCulture, FlowDirection.LeftToRight, face, s.SizePrimary, dimBrush, dpi);
            }
            catch
            {
                family = new FontFamily("Microsoft YaHei UI");
                face = new Typeface(family, style, weight, FontStretches.Normal);
                cachedPrimary = new FormattedText(primary, UiCulture, FlowDirection.LeftToRight, face, s.SizePrimary, dimBrush, dpi);
            }
            cachedPrimaryFace = face;
            cachedActiveBrush = FrozenBrush(baseColor);

            FontWeight secondaryWeight = FontWeight.FromOpenTypeWeight(Math.Max(1, Math.Min(999, s.WeightSecondary)));
            FontStyle secondaryStyle = s.SlopeSecondary == 2 ? FontStyles.Italic : s.SlopeSecondary == 1 ? FontStyles.Oblique : FontStyles.Normal;
            Typeface face2 = new Typeface(family, secondaryStyle, secondaryWeight, FontStretches.Normal);
            try
            {
                cachedSecondary = new FormattedText(secondary, UiCulture, FlowDirection.LeftToRight, face2, s.SizeSecondary, FrozenBrush(secondaryColor), dpi);
            }
            catch
            {
                cachedSecondary = new FormattedText(" ", UiCulture, FlowDirection.LeftToRight, face2, s.SizeSecondary, Brushes.Transparent, dpi);
            }

            double margin = (height - cachedPrimary.Height - cachedSecondary.Height - s.LineSpacing) / 2.0;
            if (margin < 0) margin = 0;
            Point origin = new Point((width - cachedPrimary.Width) / 2.0, margin);
            cachedMargin = margin;
            cachedOrigin = origin;

            // Visual (ink) bounds of the normal primary line.
            Rect fullInk = new Rect(origin.X, origin.Y, Math.Max(1, cachedPrimary.Width), Math.Max(1, cachedPrimary.Height));
            try
            {
                Geometry fullGeometry = cachedPrimary.BuildHighlightGeometry(origin, 0, primary.Length);
                if (fullGeometry != null && !fullGeometry.IsEmpty()) fullInk = fullGeometry.Bounds;
            }
            catch { }
            cachedFullInk = fullInk;

            // The translation is drawn by this overlay too. Compute where its
            // visible ink centre is relative to its own draw origin.
            double secondaryInkCenter = cachedSecondary.Width / 2.0;
            try
            {
                Geometry secondaryGeometry = cachedSecondary.BuildHighlightGeometry(new Point(0, 0), 0, secondary.Length);
                if (secondaryGeometry != null && !secondaryGeometry.IsEmpty())
                {
                    Rect sb = secondaryGeometry.Bounds;
                    secondaryInkCenter = sb.Left + sb.Width / 2.0;
                }
            }
            catch { }
            cachedSecondaryInkCenter = secondaryInkCenter;
            cachedTargetShift = cachedFullInk.Left + cachedFullInk.Width / 2.0 - width / 2.0;
        }

        private static Color ToColor(long argb)
        {
            uint v = unchecked((uint)argb);
            return Color.FromArgb((byte)((v >> 24) & 0xFF), (byte)((v >> 16) & 0xFF), (byte)((v >> 8) & 0xFF), (byte)(v & 0xFF));
        }
    }

    public sealed class OverlayWindow : Window
    {
        private OverlayElement element = new OverlayElement();
        private DispatcherTimer timer;
        private IntPtr hwnd;
        private int lastX = -1, lastY = -1, lastW = -1, lastH = -1;
        private volatile bool overlayShown = false;
        private int stateRenderQueued = 0;
        private DateTime lastTopmostAt = DateTime.MinValue;
        private Native.RECT lastRect;
        private bool hasLastRect = false;

        public OverlayWindow()
        {
            Title = "TaskbarLyricsColorOverlay";
            WindowStyle = WindowStyle.None;
            AllowsTransparency = true;
            Background = Brushes.Transparent;
            ShowInTaskbar = false;
            ShowActivated = false;
            Topmost = true;
            Focusable = false;
            IsHitTestVisible = false;
            ResizeMode = ResizeMode.NoResize;
            Width = 1;
            Height = 1;
            Left = -10000;
            Top = -10000;
            Content = element;
            SourceInitialized += OnSourceInitialized;
            Loaded += OnLoaded;
            Shared.Changed += OnSharedChanged;
        }

        private void OnSourceInitialized(object sender, EventArgs e)
        {
            hwnd = new WindowInteropHelper(this).Handle;
            int ex = Native.GetWindowLong(hwnd, -20);
            ex |= 0x00000020 | 0x00000080 | 0x08000000;
            Native.SetWindowLong(hwnd, -20, ex);
        }

        private void OnLoaded(object sender, RoutedEventArgs e)
        {
            timer = new DispatcherTimer(DispatcherPriority.Background);
            timer.Interval = TimeSpan.FromMilliseconds(200);
            timer.Tick += Pulse;
            timer.Start();
            Log.Write("Overlay window loaded.");
        }

        private void OnSharedChanged()
        {
            if (!overlayShown) return;
            if (Interlocked.Exchange(ref stateRenderQueued, 1) != 0) return;
            try
            {
                Dispatcher.BeginInvoke(DispatcherPriority.Render, new Action(delegate
                {
                    Interlocked.Exchange(ref stateRenderQueued, 0);
                    if (overlayShown) element.InvalidateVisual();
                }));
            }
            catch
            {
                Interlocked.Exchange(ref stateRenderQueued, 0);
            }
        }

        private void Pulse(object sender, EventArgs e)
        {
            IntPtr target = Native.FindWindow("taskbar_lyrics", null);
            if (target == IntPtr.Zero || IsForegroundFullscreen())
            {
                HideOverlay();
                return;
            }
            Native.RECT rect = new Native.RECT();
            bool haveRect = false;
            if (Native.IsWindowVisible(target) && Native.GetWindowRect(target, out rect))
            {
                // Remember the last real taskbar window rectangle. Clicking
                // Start/Search/tray controls can temporarily hide the native
                // taskbar_lyrics window; that must not make the overlay vanish.
                lastRect = rect;
                hasLastRect = true;
                haveRect = true;
            }
            else if (hasLastRect)
            {
                rect = lastRect;
                haveRect = true;
            }
            if (!haveRect) return;
            int w = rect.Right - rect.Left;
            int h = rect.Bottom - rect.Top;
            if (w <= 0 || h <= 0) return;
            bool newlyShown = !overlayShown;
            bool geometryChanged = newlyShown || rect.Left != lastX || rect.Top != lastY || w != lastW || h != lastH;
            bool reassertTopmost = (DateTime.UtcNow - lastTopmostAt).TotalMilliseconds >= 1500;
            if (geometryChanged || reassertTopmost)
            {
                Native.SetWindowPos(hwnd, Native.HWND_TOPMOST, rect.Left, rect.Top, w, h, Native.SWP_NOACTIVATE | Native.SWP_SHOWWINDOW | Native.SWP_NOOWNERZORDER);
                overlayShown = true;
                bool sizeChanged = newlyShown || w != lastW || h != lastH;
                lastX = rect.Left;
                lastY = rect.Top;
                lastW = w;
                lastH = h;
                lastTopmostAt = DateTime.UtcNow;
                if (sizeChanged) element.InvalidateVisual();
            }
        }

        private void HideOverlay()
        {
            if (!overlayShown) return;
            Native.SetWindowPos(hwnd, IntPtr.Zero, 0, 0, 0, 0, Native.SWP_NOMOVE | Native.SWP_NOSIZE | Native.SWP_NOACTIVATE | Native.SWP_HIDEWINDOW | Native.SWP_NOOWNERZORDER);
            overlayShown = false;
        }

        private static bool IsShellProcess(string name)
        {
            switch ((name ?? "").ToLowerInvariant())
            {
                case "explorer":
                case "startmenuexperiencehost":
                case "searchhost":
                case "searchapp":
                case "shellexperiencehost":
                case "textinputhost":
                    return true;
                default:
                    return false;
            }
        }

        private static bool IsForegroundFullscreen()
        {
            try
            {
                IntPtr foreground = Native.GetForegroundWindow();
                if (foreground == IntPtr.Zero) return false;
                uint pid;
                Native.GetWindowThreadProcessId(foreground, out pid);
                string processName = "";
                try { processName = System.Diagnostics.Process.GetProcessById((int)pid).ProcessName; }
                catch { return false; }
                // Start menu, search, tray flyouts and task view are shell
                // surfaces, not games. Keep lyrics visible while they are open.
                if (IsShellProcess(processName)) return false;

                Native.RECT windowRect;
                if (!Native.GetWindowRect(foreground, out windowRect)) return false;
                Native.RECT effectiveRect = windowRect;
                bool usedDwm = false;
                try
                {
                    Native.RECT extended = new Native.RECT();
                    int hr = Native.DwmGetWindowAttribute(foreground, 9, out extended, Marshal.SizeOf(typeof(Native.RECT)));
                    if (hr == 0 && extended.Right > extended.Left && extended.Bottom > extended.Top)
                    {
                        effectiveRect = extended;
                        usedDwm = true;
                    }
                }
                catch { }
                if (!usedDwm)
                {
                    int style = Native.GetWindowLong(foreground, -16);
                    bool hasCaption = (style & 0x00C00000) == 0x00C00000;
                    bool hasThickFrame = (style & 0x00040000) == 0x00040000;
                    if (hasCaption && hasThickFrame) return false;
                }

                IntPtr monitor = Native.MonitorFromWindow(foreground, 2);
                if (monitor == IntPtr.Zero) return false;
                Native.MONITORINFO info = new Native.MONITORINFO();
                info.cbSize = Marshal.SizeOf(typeof(Native.MONITORINFO));
                if (!Native.GetMonitorInfo(monitor, ref info)) return false;
                const int tolerance = 2;
                return effectiveRect.Left <= info.rcMonitor.Left + tolerance &&
                    effectiveRect.Top <= info.rcMonitor.Top + tolerance &&
                    effectiveRect.Right >= info.rcMonitor.Right - tolerance &&
                    effectiveRect.Bottom >= info.rcMonitor.Bottom - tolerance;
            }
            catch { return false; }
        }

    }

    public static class Program
    {
        [STAThread]
        public static void Main()
        {
            bool created;
            using (Mutex mutex = new Mutex(true, "TaskbarLyricsColorOnlyOverlay_Mutex", out created))
            {
                if (!created) return;
                string baseDir = AppDomain.CurrentDomain.BaseDirectory;
                Log.Path = System.IO.Path.Combine(baseDir, "overlay.log");
                try
                {
                    StateServer.Start(62335);
                    var app = new Application();
                    app.Run(new OverlayWindow());
                }
                catch (Exception ex)
                {
                    Log.Write("Fatal: " + ex.ToString());
                }
            }
        }
    }
}
