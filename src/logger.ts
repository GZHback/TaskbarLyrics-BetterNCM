/**
 * 诊断日志：把本插件的 console 输出写入固定文件，便于其他用户反馈问题。
 *
 * 默认关闭，仅在配置页开启 diagnostic_log 后落盘。
 * 为避免高频歌词更新导致磁盘 IO 压力，日志先缓存，再按 500ms 批量写入。
 */

const LOG_PATH = "C:\\betterncm\\taskbar_lyrics.log";
const MAX_LINES = 1500;
const FLUSH_DELAY_MS = 500;
const PLUGIN_PREFIX = /^\[Task(?:bar|Bar)(?: )?Lyrics\]/i;

type LogLevel = "LOG" | "WARN" | "ERROR";

interface OriginalConsole {
    log: typeof console.log;
    warn: typeof console.warn;
    error: typeof console.error;
}

let installed = false;
let enabled = false;
let timer: number | null = null;
let historyLoaded = false;
let buffer: string[] = [];
let writeChain: Promise<void> = Promise.resolve();

const original: OriginalConsole = {
    log: console.log.bind(console),
    warn: console.warn.bind(console),
    error: console.error.bind(console),
};

function timestamp(): string {
    const now = new Date();
    const pad = (value: number, size = 2) => String(value).padStart(size, "0");
    return (
        `${now.getFullYear()}-${pad(now.getMonth() + 1)}-${pad(now.getDate())} ` +
        `${pad(now.getHours())}:${pad(now.getMinutes())}:${pad(now.getSeconds())}.` +
        `${pad(now.getMilliseconds(), 3)}`
    );
}

function stringifyArg(value: unknown): string {
    if (value instanceof Error) {
        return `${value.name}: ${value.message}${value.stack ? `\n${value.stack}` : ""}`;
    }
    if (typeof value === "string") {
        return value;
    }
    if (value === undefined) {
        return "undefined";
    }
    try {
        return JSON.stringify(value);
    } catch {
        return String(value);
    }
}

function formatArgs(args: unknown[]): string {
    return args.map(stringifyArg).join(" ");
}

function isPluginLog(args: unknown[]): boolean {
    return typeof args[0] === "string" && PLUGIN_PREFIX.test(args[0]);
}

function trimLog(text: string): string {
    const lines = text.split(/\r?\n/);
    if (lines.length <= MAX_LINES) {
        return text;
    }
    return `${lines.slice(-MAX_LINES).join("\r\n")}\r\n`;
}

function scheduleFlush(): void {
    if (timer !== null) {
        return;
    }
    timer = window.setTimeout(() => {
        timer = null;
        void flushLog();
    }, FLUSH_DELAY_MS);
}

function append(level: LogLevel, args: unknown[]): void {
    if (!enabled || !isPluginLog(args)) {
        return;
    }
    buffer.push(`[${timestamp()}] [${level}] ${formatArgs(args)}\n`);
    if (buffer.length > MAX_LINES) {
        buffer = buffer.slice(-MAX_LINES);
    }
    scheduleFlush();
}

/** 将缓存日志写入 C:\betterncm\taskbar_lyrics.log；写入串行化，避免并发覆盖。 */
function flushLog(): Promise<void> {
    if (timer !== null) {
        clearTimeout(timer);
        timer = null;
    }
    if (buffer.length === 0) {
        return writeChain;
    }
    const lines = buffer;
    buffer = [];
    writeChain = writeChain
        .then(async () => {
            const fs = (globalThis as any).betterncm?.fs;
            if (!fs || typeof fs.writeFileText !== "function") {
                return;
            }
            let previous = "";
            if (!historyLoaded) {
                historyLoaded = true;
                if (typeof fs.readFileText === "function") {
                    try {
                        previous = await fs.readFileText(LOG_PATH);
                    } catch {
                        previous = "";
                    }
                }
            }
            await fs.writeFileText(LOG_PATH, trimLog(previous + lines.join("")));
        })
        .catch((error) => {
            original.warn("[Taskbar Lyrics] 写入诊断日志失败:", error);
        });
    return writeChain;
}

/** 开启或关闭诊断日志；关闭时会立即把缓存写完。 */
export function setDiagnosticLogEnabled(value: boolean): void {
    const next = Boolean(value);
    if (next === enabled) {
        return;
    }
    enabled = next;
    if (enabled) {
        append("LOG", [`[Taskbar Lyrics] 诊断日志已启用，文件: ${LOG_PATH}`]);
    } else {
        void flushLog();
    }
}

/** 安装 console 拦截，仅捕获本插件日志，不影响其他插件输出。 */
export function installConsoleLogger(): void {
    if (installed) {
        return;
    }
    installed = true;

    console.log = (...args: unknown[]) => {
        original.log(...args);
        append("LOG", args);
    };
    console.warn = (...args: unknown[]) => {
        original.warn(...args);
        append("WARN", args);
    };
    console.error = (...args: unknown[]) => {
        original.error(...args);
        append("ERROR", args);
    };

    window.addEventListener("beforeunload", () => {
        void flushLog();
    });
}
