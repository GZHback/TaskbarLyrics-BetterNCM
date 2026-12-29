/**
 * 配置界面构建（原生 DOM，不依赖 React / JSX）。
 *
 * 布局采用分组卡片风格：
 * - 每个大分组一张圆角卡片，行间用细分隔线区分，hover 时整行高亮；
 * - 通用设置在宽屏下自动排成两列，主要 / 次要歌词设置左右并排，窄屏自动堆叠；
 * - 通过作用域受限的 CSS 类 + CSS 变量实现亮 / 暗两套配色，自动跟随系统主题。
 */
import {
    config,
    DEFAULT_CONFIG,
    DWRITE_FONT_STYLE,
    DWRITE_FONT_WEIGHT,
    DWRITE_TEXT_ALIGNMENT,
    KARAOKE_EFFECT,
    TASKBAR_WINDOW_ALIGNMENT,
    updateConfig,
} from "../config";
import type { PluginConfig } from "../config";
import { getCachedFonts, getDefaultFonts, getInstalledFonts } from "../fonts";
import { version as PLUGIN_VERSION } from "../../package.json";
import type { FontOption } from "../fonts";

// ============ 样式 ============

const STYLES = `
.tw-settings {
    --tl-text: #1f2328;
    --tl-sub-text: #6b7280;
    --tl-accent: #1677ff;
    --tl-accent-soft: rgba(22, 119, 255, 0.12);
    --tl-row-bg: #ffffff;
    --tl-row-hover: #f6f8fa;
    --tl-control-bg: #ffffff;
    --tl-control-border: #d5d9e0;
    --tl-control-border-hover: #aeb6c2;
    --tl-divider: #e7e9ee;
    --tl-switch-off: #c4c9d0;
    --tl-card-shadow: 0 1px 2px rgba(16, 24, 40, 0.05);
    --tl-danger: #d4380d;
    --tl-danger-soft: rgba(212, 56, 13, 0.08);
    --tl-arrow: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 24 24' fill='none' stroke='%236b7280' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpolyline points='6 9 12 15 18 9'/%3E%3C/svg%3E");
    font-family: 'Microsoft YaHei UI', 'Segoe UI', sans-serif;
    font-size: 13px;
    color: var(--tl-text);
    max-width: 980px;
    margin: 0 auto;
    padding: 6px 4px 28px;
    color-scheme: light;
}

.tw-settings.tw-dark {
    --tl-text: #e8e9ec;
    --tl-sub-text: #8b909a;
    --tl-accent: #4f9cff;
    --tl-accent-soft: rgba(79, 156, 255, 0.15);
    --tl-row-bg: #26262c;
    --tl-row-hover: #2d2d34;
    --tl-control-bg: #1d1d22;
    --tl-control-border: #3d3d46;
    --tl-control-border-hover: #55555f;
    --tl-divider: #35353d;
    --tl-switch-off: #4a4a54;
    --tl-card-shadow: none;
    --tl-danger: #ff7875;
    --tl-danger-soft: rgba(255, 120, 117, 0.12);
    --tl-arrow: url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 24 24' fill='none' stroke='%238b909a' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpolyline points='6 9 12 15 18 9'/%3E%3C/svg%3E");
    color-scheme: dark;
}

.tw-settings * {
    box-sizing: border-box;
}

.tw-settings .tw-header {
    display: flex;
    align-items: flex-start;
    justify-content: space-between;
    gap: 12px;
    margin-bottom: 4px;
}
.tw-settings .tw-title {
    font-size: 21px;
    font-weight: 700;
    line-height: 1.25;
    color: var(--tl-text);
}
.tw-settings .tw-subtitle {
    margin-top: 4px;
    font-size: 12px;
    color: var(--tl-sub-text);
}
.tw-settings .tw-version {
    flex: 0 0 auto;
    padding: 4px 10px;
    border-radius: 999px;
    background: var(--tl-accent-soft);
    color: var(--tl-accent);
    font-size: 12px;
    font-weight: 600;
    white-space: nowrap;
}

.tw-settings .tw-section {
    margin-top: 20px;
}
.tw-settings .tw-section-title {
    display: flex;
    align-items: center;
    gap: 8px;
    margin: 0 0 8px 2px;
    font-size: 13px;
    font-weight: 600;
    color: var(--tl-text);
    letter-spacing: 0.02em;
}
.tw-settings .tw-section-title::before {
    content: "";
    width: 3px;
    height: 14px;
    border-radius: 2px;
    background: var(--tl-accent);
}

.tw-settings .tw-card {
    display: grid;
    grid-template-columns: 1fr;
    gap: 1px;
    background: var(--tl-divider);
    border: 1px solid var(--tl-divider);
    border-radius: 12px;
    overflow: hidden;
    box-shadow: var(--tl-card-shadow);
}
.tw-settings .tw-card.tw-grid {
    grid-template-columns: repeat(auto-fit, minmax(340px, 1fr));
}
.tw-settings .tw-cell {
    display: flex;
    align-items: center;
    min-height: 46px;
    padding: 8px 14px;
    background: var(--tl-row-bg);
    transition: background-color 0.15s;
}
.tw-settings .tw-cell:hover {
    background: var(--tl-row-hover);
}
.tw-settings .tw-icon {
    flex: 0 0 18px;
    width: 18px;
    height: 18px;
    margin-right: 10px;
    color: var(--tl-sub-text);
}
.tw-settings .tw-label {
    flex: 1;
    min-width: 0;
}
.tw-settings .tw-label-title {
    font-size: 14px;
    font-weight: 500;
    line-height: 1.35;
    color: var(--tl-text);
}
.tw-settings .tw-label-sub {
    margin-top: 2px;
    font-size: 12px;
    line-height: 1.35;
    color: var(--tl-sub-text);
}
.tw-settings .tw-control {
    flex: 0 0 auto;
    margin-left: 14px;
    display: flex;
    align-items: center;
}

.tw-settings .tw-columns {
    display: flex;
    flex-wrap: wrap;
    gap: 0 16px;
    align-items: flex-start;
}
.tw-settings .tw-column {
    flex: 1 1 360px;
    min-width: 0;
}

.tw-settings select,
.tw-settings input[type="number"],
.tw-settings input[type="text"] {
    height: 30px;
    padding: 0 10px;
    border: 1px solid var(--tl-control-border);
    border-radius: 8px;
    background-color: var(--tl-control-bg);
    color: var(--tl-text);
    font-family: inherit;
    font-size: 13px;
    outline: none;
    transition: border-color 0.15s, box-shadow 0.15s;
}
.tw-settings select:hover,
.tw-settings input[type="number"]:hover {
    border-color: var(--tl-control-border-hover);
}
.tw-settings select:focus,
.tw-settings input[type="number"]:focus {
    border-color: var(--tl-accent);
    box-shadow: 0 0 0 3px var(--tl-accent-soft);
}
.tw-settings select {
    appearance: none;
    -webkit-appearance: none;
    padding-right: 28px;
    background-image: var(--tl-arrow);
    background-repeat: no-repeat;
    background-position: right 9px center;
    background-size: 12px;
    cursor: pointer;
    max-width: 100%;
}
.tw-settings select option {
    background-color: var(--tl-control-bg);
    color: var(--tl-text);
}
.tw-settings input[type="number"] {
    width: 78px;
}
.tw-settings input[type="number"].tw-alpha-input {
    width: 62px;
}

.tw-settings .tw-slider {
    display: flex;
    align-items: center;
    gap: 10px;
}
.tw-settings .tw-slider input[type="range"] {
    width: 150px;
    margin: 0;
    accent-color: var(--tl-accent);
    cursor: pointer;
}
.tw-settings .tw-slider-value {
    min-width: 34px;
    padding: 3px 8px;
    border: 1px solid var(--tl-divider);
    border-radius: 6px;
    background: var(--tl-control-bg);
    color: var(--tl-text);
    font-size: 12px;
    text-align: center;
    font-variant-numeric: tabular-nums;
}

.tw-settings .tw-switch {
    position: relative;
    display: inline-block;
    width: 40px;
    height: 22px;
    cursor: pointer;
}
.tw-settings .tw-switch input {
    opacity: 0;
    width: 0;
    height: 0;
    position: absolute;
}
.tw-settings .tw-switch-track {
    position: absolute;
    inset: 0;
    border-radius: 999px;
    background: var(--tl-switch-off);
    transition: background-color 0.2s;
}
.tw-settings .tw-switch-dot {
    position: absolute;
    top: 3px;
    left: 3px;
    width: 16px;
    height: 16px;
    border-radius: 50%;
    background: #fff;
    box-shadow: 0 1px 2px rgba(0, 0, 0, 0.35);
    transition: transform 0.2s;
}
.tw-settings .tw-switch input:checked + .tw-switch-track {
    background: var(--tl-accent);
}
.tw-settings .tw-switch input:checked + .tw-switch-track .tw-switch-dot {
    transform: translateX(18px);
}

.tw-settings .tw-color {
    display: flex;
    align-items: center;
    gap: 8px;
}
.tw-settings .tw-color input[type="color"] {
    width: 34px;
    height: 28px;
    padding: 0;
    border: 1px solid var(--tl-control-border);
    border-radius: 8px;
    background: none;
    cursor: pointer;
    overflow: hidden;
}
.tw-settings .tw-color input[type="color"]::-webkit-color-swatch-wrapper {
    padding: 0;
}
.tw-settings .tw-color input[type="color"]::-webkit-color-swatch {
    border: none;
    border-radius: 7px;
}
.tw-settings .tw-alpha-label {
    margin-left: 4px;
    font-size: 12px;
    color: var(--tl-sub-text);
}

.tw-settings .tw-link {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    height: 30px;
    padding: 0 12px;
    border: 1px solid var(--tl-control-border);
    border-radius: 8px;
    background: var(--tl-control-bg);
    color: var(--tl-accent);
    font-size: 12.5px;
    text-decoration: none;
    cursor: pointer;
    white-space: nowrap;
    transition: border-color 0.15s, background-color 0.15s;
}
.tw-settings .tw-link:hover {
    border-color: var(--tl-accent);
    background: var(--tl-accent-soft);
}

.tw-settings .tw-footer {
    display: flex;
    justify-content: flex-end;
    margin-top: 18px;
}
.tw-settings .tw-reset {
    height: 32px;
    padding: 0 16px;
    border: 1px solid var(--tl-control-border);
    border-radius: 8px;
    background: var(--tl-control-bg);
    color: var(--tl-text);
    font-family: inherit;
    font-size: 13px;
    cursor: pointer;
    transition: border-color 0.15s, color 0.15s, background-color 0.15s;
}
.tw-settings .tw-reset:hover {
    border-color: var(--tl-danger);
    color: var(--tl-danger);
    background: var(--tl-danger-soft);
}
`;

// ============ 主题 ============

/** 读取 Windows 系统主题并应用到配置界面 */
async function applySystemTheme(container: HTMLElement): Promise<void> {
    let isLight = true;
    try {
        const result = await betterncm.app.isLightTheme();
        isLight =
            result === true ||
            result === 1 ||
            result === "true" ||
            result === "1";
    } catch (error) {
        console.warn("[TaskBarLyrics] 检测系统主题失败，使用亮色:", error);
    }
    container.classList.toggle("tw-dark", !isLight);
}

// ============ 图标（内联 SVG，跟随主题色） ============

function createIcon(kind: string): SVGElement {
    const NS = "http://www.w3.org/2000/svg";
    const svg = document.createElementNS(NS, "svg");
    svg.setAttribute("viewBox", "0 0 24 24");
    svg.setAttribute("class", "tw-icon");
    const shapes: Record<string, string> = {
        font: `<text x="3" y="17" font-size="14" font-weight="600" fill="currentColor" font-family="sans-serif">Aa</text>`,
        "margin-left": `<rect x="3" y="4" width="18" height="16" rx="2" fill="none" stroke="currentColor" stroke-width="1.5"/><rect x="5" y="6" width="7" height="12" rx="1" fill="currentColor" opacity="0.45"/>`,
        "margin-right": `<rect x="3" y="4" width="18" height="16" rx="2" fill="none" stroke="currentColor" stroke-width="1.5"/><rect x="12" y="6" width="7" height="12" rx="1" fill="currentColor" opacity="0.45"/>`,
        "align-window": `<rect x="3" y="4" width="18" height="16" rx="2" fill="none" stroke="currentColor" stroke-width="1.5"/><rect x="9" y="6" width="6" height="12" rx="1" fill="currentColor" opacity="0.45"/>`,
        color: `<path d="M12 3 C12 3 6 10 6 14 a6 6 0 0 0 12 0 C18 10 12 3 12 3 Z" fill="none" stroke="currentColor" stroke-width="1.5"/><path d="M9 14 a3 3 0 0 0 3 3" fill="none" stroke="currentColor" stroke-width="1.5"/>`,
        size: `<text x="2" y="18" font-size="16" font-weight="700" fill="currentColor" font-family="sans-serif">A</text><text x="15" y="18" font-size="10" fill="currentColor" font-family="sans-serif">a</text>`,
        weight: `<text x="6" y="18" font-size="15" font-weight="800" fill="currentColor" font-family="sans-serif">B</text>`,
        slope: `<text x="8" y="18" font-size="15" font-style="italic" fill="currentColor" font-family="sans-serif">I</text>`,
        underline: `<text x="7" y="13" font-size="12" fill="currentColor" font-family="sans-serif">U</text><rect x="6" y="16" width="12" height="2" rx="1" fill="currentColor"/>`,
        strike: `<text x="7" y="17" font-size="12" fill="currentColor" font-family="sans-serif">S</text><rect x="5" y="10" width="14" height="2" rx="1" fill="currentColor"/>`,
        align: `<rect x="4" y="5" width="16" height="2" rx="1" fill="currentColor"/><rect x="4" y="10" width="10" height="2" rx="1" fill="currentColor"/><rect x="4" y="15" width="14" height="2" rx="1" fill="currentColor"/>`,
        link: `<path d="M9 15l6-6M11 7l1.5-1.5a3.5 3.5 0 0 1 5 5L15 13M13 17l-1.5 1.5a3.5 3.5 0 0 1-5-5L9 11" fill="none" stroke="currentColor" stroke-width="1.5"/>`,
        info: `<circle cx="12" cy="12" r="9" fill="none" stroke="currentColor" stroke-width="1.5"/><path d="M12 11v5M12 8h.01" stroke="currentColor" stroke-width="1.8" stroke-linecap="round"/>`,
    };
    svg.innerHTML = shapes[kind] ?? `<circle cx="12" cy="12" r="8" fill="none" stroke="currentColor" stroke-width="1.5"/>`;
    return svg;
}

// ============ 选项表 ============

const KARAOKE_OPTIONS: Record<number, string> = {
    [KARAOKE_EFFECT.NONE]: "无",
    [KARAOKE_EFFECT.GRADIENT_COVER]: "渐变覆盖",
    [KARAOKE_EFFECT.OUTLINE_CHARACTER]: "描边高亮（逐字式）",
    [KARAOKE_EFFECT.OUTLINE_COVER]: "描边高亮（覆盖式）",
    [KARAOKE_EFFECT.SCALE_SHADOW_CHARACTER]: "放大阴影（逐字式）",
    [KARAOKE_EFFECT.SCALE_SHADOW_COVER]: "放大阴影（覆盖式）",
};

const WINDOW_ALIGNMENT_OPTIONS: Record<number, string> = {
    [TASKBAR_WINDOW_ALIGNMENT.AUTO]: "自动",
    [TASKBAR_WINDOW_ALIGNMENT.LEFT]: "左对齐",
    [TASKBAR_WINDOW_ALIGNMENT.CENTER]: "居中",
    [TASKBAR_WINDOW_ALIGNMENT.RIGHT]: "右对齐",
};

const FONT_WEIGHT_OPTIONS: Record<number, string> = {
    [DWRITE_FONT_WEIGHT.THIN]: "极细",
    [DWRITE_FONT_WEIGHT.EXTRA_LIGHT]: "特细",
    [DWRITE_FONT_WEIGHT.LIGHT]: "细体",
    [DWRITE_FONT_WEIGHT.NORMAL]: "正常",
    [DWRITE_FONT_WEIGHT.MEDIUM]: "中等",
    [DWRITE_FONT_WEIGHT.SEMI_BOLD]: "半粗",
    [DWRITE_FONT_WEIGHT.BOLD]: "粗体",
    [DWRITE_FONT_WEIGHT.EXTRA_BOLD]: "特粗",
    [DWRITE_FONT_WEIGHT.BLACK]: "超粗",
};

const FONT_STYLE_OPTIONS: Record<number, string> = {
    [DWRITE_FONT_STYLE.NORMAL]: "正常",
    [DWRITE_FONT_STYLE.ITALIC]: "斜体（字体包含的设计）",
    [DWRITE_FONT_STYLE.OBLIQUE]: "倾斜（强制将字符倾斜）",
};

const TEXT_ALIGN_OPTIONS: Record<number, string> = {
    [DWRITE_TEXT_ALIGNMENT.LEADING]: "左对齐",
    [DWRITE_TEXT_ALIGNMENT.CENTER]: "居中",
    [DWRITE_TEXT_ALIGNMENT.TRAILING]: "右对齐",
    [DWRITE_TEXT_ALIGNMENT.JUSTIFIED]: "两端对齐",
};

// ============ 基础控件 ============

function createCell(
    icon: string,
    title: string,
    subtitle: string,
    control: HTMLElement,
): HTMLElement {
    const cell = document.createElement("div");
    cell.className = "tw-cell";
    cell.appendChild(createIcon(icon));

    const label = document.createElement("div");
    label.className = "tw-label";
    const titleElem = document.createElement("div");
    titleElem.className = "tw-label-title";
    titleElem.textContent = title;
    label.appendChild(titleElem);
    if (subtitle) {
        const subElem = document.createElement("div");
        subElem.className = "tw-label-sub";
        subElem.textContent = subtitle;
        label.appendChild(subElem);
    }
    cell.appendChild(label);

    const controlWrap = document.createElement("div");
    controlWrap.className = "tw-control";
    controlWrap.appendChild(control);
    cell.appendChild(controlWrap);
    return cell;
}

function createSelect(
    options: string[] | FontOption[] | Record<string | number, string>,
    currentValue: string | number,
    onChange: (value: string) => void,
    width = "120px",
): HTMLSelectElement {
    const select = document.createElement("select");
    select.style.width = width;
    const entries: [string, string][] = Array.isArray(options)
        ? (options as Array<string | FontOption>).map((option) =>
              Array.isArray(option) ? option : [option, option],
          )
        : Object.entries(options).map(([value, text]) => [value, text]);
    for (const [value, text] of entries) {
        const option = document.createElement("option");
        option.value = value;
        option.textContent = text;
        option.selected = value == String(currentValue);
        select.appendChild(option);
    }
    select.addEventListener("change", () => onChange(select.value));
    return select;
}

/** 用新的字体列表重建 select 的选项，保持当前选中值（值为英文名，显示中文名） */
function fillFontSelect(select: HTMLSelectElement, fonts: FontOption[]): void {
    const currentValue = config.font_family;
    const list = fonts.some((font) => font[0] === currentValue)
        ? fonts
        : [[currentValue, currentValue] as FontOption, ...fonts];
    select.replaceChildren();
    for (const [value, label] of list) {
        const option = document.createElement("option");
        option.value = value;
        option.textContent = label;
        option.selected = value === currentValue;
        select.appendChild(option);
    }
}

/** 滑杆控件：拖动实时触发 onChange，右侧显示当前数值 */
function createSlider(
    currentValue: number,
    min: number,
    max: number,
    step: number,
    onChange: (value: number) => void,
): HTMLElement {
    const container = document.createElement("div");
    container.className = "tw-slider";
    const input = document.createElement("input");
    input.type = "range";
    input.min = String(min);
    input.max = String(max);
    input.step = String(step);
    input.value = String(currentValue);
    const label = document.createElement("span");
    label.className = "tw-slider-value";
    label.textContent = String(currentValue);
    input.addEventListener("input", () => {
        const value = parseInt(input.value, 10);
        label.textContent = String(value);
        onChange(value);
    });
    container.appendChild(input);
    container.appendChild(label);
    return container;
}

/** 可点击的外部链接控件（用 betterncm.ncm.openUrl 打开浏览器） */
function createLinkControl(url: string): HTMLElement {
    const link = document.createElement("a");
    link.className = "tw-link";
    link.textContent = "打开 ↗";
    link.addEventListener("click", () => {
        try {
            betterncm.ncm.openUrl(url);
        } catch (error) {
            console.error("[Taskbar Lyrics] 打开链接失败:", error);
        }
    });
    return link;
}

function createNumberInput(
    currentValue: number,
    onChange: (value: number) => void,
): HTMLInputElement {
    const input = document.createElement("input");
    input.type = "number";
    input.className = "tw-number";
    input.value = String(currentValue);
    input.addEventListener("change", () => {
        const value = parseInt(input.value, 10);
        if (Number.isFinite(value)) {
            onChange(value);
        }
    });
    return input;
}

/** toggle 开关（替代原生 checkbox） */
function createSwitch(
    checked: boolean,
    onChange: (value: boolean) => void,
): HTMLElement {
    const label = document.createElement("label");
    label.className = "tw-switch";
    const input = document.createElement("input");
    input.type = "checkbox";
    input.checked = checked;
    const track = document.createElement("span");
    track.className = "tw-switch-track";
    const dot = document.createElement("span");
    dot.className = "tw-switch-dot";
    track.appendChild(dot);
    input.addEventListener("change", () => onChange(input.checked));
    label.appendChild(input);
    label.appendChild(track);
    return label;
}

function createColorPicker(
    currentColor: number,
    onChange: (value: number) => void,
): HTMLElement {
    const container = document.createElement("div");
    container.className = "tw-color";

    const alpha = (currentColor >> 24) & 0xff;
    const r = (currentColor >> 16) & 0xff;
    const g = (currentColor >> 8) & 0xff;
    const b = currentColor & 0xff;

    const colorPicker = document.createElement("input");
    colorPicker.type = "color";
    colorPicker.value = `#${r.toString(16).padStart(2, "0")}${g
        .toString(16)
        .padStart(2, "0")}${b.toString(16).padStart(2, "0")}`;

    const alphaLabel = document.createElement("span");
    alphaLabel.className = "tw-alpha-label";
    alphaLabel.textContent = "透明度";

    const alphaInput = document.createElement("input");
    alphaInput.type = "number";
    alphaInput.className = "tw-alpha-input";
    alphaInput.min = "0";
    alphaInput.max = "255";
    alphaInput.value = String(alpha);

    const updateColor = () => {
        const hex = colorPicker.value.substring(1);
        const rgb = parseInt(hex, 16);
        const rawAlpha = parseInt(alphaInput.value, 10);
        const a = Number.isFinite(rawAlpha) ? rawAlpha & 0xff : 255;
        onChange((a << 24) | rgb);
    };

    colorPicker.addEventListener("change", updateColor);
    alphaInput.addEventListener("change", updateColor);

    container.appendChild(colorPicker);
    container.appendChild(alphaLabel);
    container.appendChild(alphaInput);
    return container;
}

// ============ 区块 ============

function createHeader(): HTMLElement {
    const header = document.createElement("div");
    header.className = "tw-header";
    const textWrap = document.createElement("div");
    const title = document.createElement("div");
    title.className = "tw-title";
    title.textContent = "TaskBarLyrics 设置";
    const subtitle = document.createElement("div");
    subtitle.className = "tw-subtitle";
    subtitle.textContent = "BetterNCM 扩展 · Windows 11 · 逐字歌词";
    textWrap.appendChild(title);
    textWrap.appendChild(subtitle);
    header.appendChild(textWrap);

    const versionBadge = document.createElement("span");
    versionBadge.className = "tw-version";
    versionBadge.textContent = `v${PLUGIN_VERSION}`;
    header.appendChild(versionBadge);
    return header;
}

function createSection(
    title: string,
    cells: HTMLElement[],
    grid = false,
): HTMLElement {
    const section = document.createElement("section");
    section.className = "tw-section";
    const heading = document.createElement("div");
    heading.className = "tw-section-title";
    heading.textContent = title;
    section.appendChild(heading);
    const card = document.createElement("div");
    card.className = grid ? "tw-card tw-grid" : "tw-card";
    for (const cell of cells) {
        card.appendChild(cell);
    }
    section.appendChild(card);
    return section;
}

/** 构建主要 / 次要歌词设置行（两组字段结构一致） */
function createLyricCells(which: "primary" | "secondary"): HTMLElement[] {
    const colorKey = which === "primary" ? "color_primary" : "color_secondary";
    const sizeKey = which === "primary" ? "size_primary" : "size_secondary";
    const weightKey = which === "primary" ? "weight_primary" : "weight_secondary";
    const slopeKey = which === "primary" ? "slope_primary" : "slope_secondary";
    const underlineKey = which === "primary" ? "underline_primary" : "underline_secondary";
    const strikeKey =
        which === "primary" ? "strikethrough_primary" : "strikethrough_secondary";
    const alignKey = which === "primary" ? "align_primary" : "align_secondary";
    const set = (key: keyof PluginConfig, value: PluginConfig[keyof PluginConfig]) => {
        (config as any)[key] = value;
        updateConfig();
    };
    return [
        createCell(
            "color",
            "颜色",
            "",
            createColorPicker(config[colorKey], (value) => set(colorKey, value)),
        ),
        createCell(
            "size",
            "字体大小",
            "",
            createNumberInput(config[sizeKey], (value) => set(sizeKey, value)),
        ),
        createCell(
            "weight",
            "字体粗细",
            "",
            createSelect(
                FONT_WEIGHT_OPTIONS,
                config[weightKey],
                (value) => set(weightKey, parseInt(value, 10)),
                "100px",
            ),
        ),
        createCell(
            "slope",
            "字体样式",
            "",
            createSelect(
                FONT_STYLE_OPTIONS,
                config[slopeKey],
                (value) => set(slopeKey, parseInt(value, 10)),
                "150px",
            ),
        ),
        createCell(
            "underline",
            "下划线",
            "",
            createSwitch(config[underlineKey], (value) => set(underlineKey, value)),
        ),
        createCell(
            "strike",
            "删除线",
            "",
            createSwitch(config[strikeKey], (value) => set(strikeKey, value)),
        ),
        createCell(
            "align",
            "文本对齐",
            "",
            createSelect(
                TEXT_ALIGN_OPTIONS,
                config[alignKey],
                (value) => set(alignKey, parseInt(value, 10)),
                "110px",
            ),
        ),
    ];
}

// ============ 配置界面 ============

/** 构建界面全部内容（可重复调用以重建） */
function buildContent(container: HTMLElement): void {
    const style = document.createElement("style");
    style.textContent = STYLES;
    container.appendChild(style);
    container.appendChild(createHeader());

    // 字体下拉框：先用内置 / 缓存列表，后台重新枚举系统字体
    const fontSelect = createSelect(
        getCachedFonts() ?? getDefaultFonts(),
        config.font_family,
        (value) => {
            config.font_family = value;
            updateConfig();
        },
        "210px",
    );
    getInstalledFonts().then((fonts) => fillFontSelect(fontSelect, fonts));

    // 通用设置
    const generalCells = [
        createCell("font", "字体", "", fontSelect),
        createCell(
            "weight",
            "歌词高亮效果",
            "",
            createSelect(
                KARAOKE_OPTIONS,
                config.karaoke_effect,
                (value) => {
                    config.karaoke_effect = parseInt(value, 10);
                    updateConfig();
                },
                "164px",
            ),
        ),
        createCell(
            "align-window",
            "窗口对齐方式",
            "",
            createSelect(
                WINDOW_ALIGNMENT_OPTIONS,
                config.window_alignment,
                (value) => {
                    config.window_alignment = parseInt(value, 10);
                    updateConfig();
                },
                "110px",
            ),
        ),
        createCell(
            "size",
            "行间距",
            "",
            createSlider(config.line_spacing, -10, 20, 1, (value) => {
                config.line_spacing = value;
                updateConfig();
            }),
        ),
        createCell(
            "margin-left",
            "左边距",
            "",
            createNumberInput(config.margin_left, (value) => {
                config.margin_left = value;
                updateConfig();
            }),
        ),
        createCell(
            "margin-right",
            "右边距",
            "",
            createNumberInput(config.margin_right, (value) => {
                config.margin_right = value;
                updateConfig();
            }),
        ),
    ];
    container.appendChild(createSection("通用设置", generalCells, true));

    // 主要 / 次要歌词设置：左右并排，窄面板自动堆叠
    const lyricColumns = document.createElement("div");
    lyricColumns.className = "tw-columns";
    const primaryColumn = document.createElement("div");
    primaryColumn.className = "tw-column";
    primaryColumn.appendChild(
        createSection("主要歌词设置", createLyricCells("primary")),
    );
    const secondaryColumn = document.createElement("div");
    secondaryColumn.className = "tw-column";
    secondaryColumn.appendChild(
        createSection("次要歌词设置", createLyricCells("secondary")),
    );
    lyricColumns.appendChild(primaryColumn);
    lyricColumns.appendChild(secondaryColumn);
    container.appendChild(lyricColumns);

    // 关于 / 反馈：满足插件商店上架准则（源码仓库 + 反馈渠道链接）
    const REPO_URL = "https://github.com/GZHback/TaskbarLyrics-BetterNCM";
    container.appendChild(
        createSection("关于", [
            createCell(
                "link",
                "源码仓库",
                "在 GitHub 上查看项目源代码",
                createLinkControl(REPO_URL),
            ),
            createCell(
                "link",
                "问题反馈",
                "遇到问题或建议，欢迎提交 Issue",
                createLinkControl(`${REPO_URL}/issues`),
            ),
        ]),
    );

    // 重置为默认设置
    const footer = document.createElement("div");
    footer.className = "tw-footer";
    const resetBtn = document.createElement("button");
    resetBtn.type = "button";
    resetBtn.className = "tw-reset";
    resetBtn.textContent = "重置为默认设置";
    resetBtn.addEventListener("click", () => {
        for (const key of Object.keys(DEFAULT_CONFIG) as (keyof PluginConfig)[]) {
            (config as any)[key] = DEFAULT_CONFIG[key];
        }
        updateConfig();
        // 原地重建界面，立即反映新默认值
        container.replaceChildren();
        buildContent(container);
    });
    footer.appendChild(resetBtn);
    container.appendChild(footer);
}

export function createConfigView(): HTMLElement {
    const container = document.createElement("div");
    container.className = "tw-settings";

    // 异步跟随系统主题
    void applySystemTheme(container);
    buildContent(container);

    return container;
}
