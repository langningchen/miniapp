// Copyright (C) 2025 Langning Chen
// 
// This file is part of miniapp.
// 
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
// 
// miniapp is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
// 
// You should have received a copy of the GNU General Public License
// along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

import { IME, ScanInput, Speech } from 'langningchen';
import Editor from '../../editor/editor';
import { defineComponent } from 'vue';
import { Candidate, Pinyin } from '../../@types/langningchen';
import { getCharWidth, getPositionWidth } from '../../utils/charUtils';
import { hideLoading, showLoading } from '../../components/Loading';
import { getViewportHeight, getViewportWidth } from '../../utils/viewport';

export type SoftKeyboardOption = {
    data: string;
    numeric?: boolean;
};

// 老设备 560 宽下 70 列 × 8px = 560；更宽的屏幕按视口宽度增加列数（640 → 80）。
const baseColumns = 70;
const maxLines = 10;
const VOICE_CANCEL_THRESHOLD = 30;

function firstTouch(e: any, preferChanged: boolean): any {
    if (!e) return null;
    if (preferChanged && e.changedTouches && e.changedTouches.length) return e.changedTouches[0];
    if (e.touches && e.touches.length) return e.touches[0];
    if (e.changedTouches && e.changedTouches.length) return e.changedTouches[0];
    return null;
}

function touchY(t: any): number | null {
    if (!t) return null;
    let raw: any = null;
    if (t.pageY != null) raw = t.pageY;
    else if (t.clientY != null) raw = t.clientY;
    else if (t.y != null) raw = t.y;
    else if (t.screenY != null) raw = t.screenY;
    if (raw == null) return null;
    const value = Number(raw);
    return Number.isFinite(value) ? value : null;
}

const softKeyboard = defineComponent({
    data() {
        return {
            $page: {} as FalconPage<SoftKeyboardOption>,
            editor: null as Editor | null,
            isChineseMode: false,
            currentPinyin: '',
            candidates: [] as Candidate[],
            visibleCandidates: [] as Candidate[],
            candidatePageIndex: 0,
            selectedCandidateIndex: 0,
            keyPopup: {
                visible: false,
                displayText: '',
                style: {} as Record<string, any>
            },
            popupTimer: null as ReturnType<typeof setTimeout> | null,
            pinyinHistory: [] as Pinyin,
            hanZiHistory: '' as string,
            // 大键盘模式：键更大、省略高级功能键（小屏上更易点中）
            bigKeys: false,
            numericMode: false,
            // 候选缓存：同一串拼音不重复走原生调用
            candidateCache: new Map<string, Candidate[]>(),
            // 语音输入模式：键盘上方区域替换为按住说话按钮
            voiceMode: false,
            voiceRecording: false,
            voiceRecognizing: false,
            voiceCancelArmed: false,
            voiceTouchStartY: -1,
            voiceStatusTimer: null as ReturnType<typeof setTimeout> | null,
            voicePollTimer: null as ReturnType<typeof setInterval> | null,
            voiceError: '',
            voicePartial: '',
            pageDestroyed: false,
        };
    },
    mounted() {
        const columns = Math.max(baseColumns, Math.floor(getViewportWidth() / 8));
        this.editor = new Editor(columns, maxLines);
        // loadOptions.data 在“从任意页面唤起键盘”时可能是 undefined
        // （例如 AI 页面第一次点输入框，没有初始文本）。
        // 直接把它交给 handleInput 会在 text.split('\n') 处抛异常，
        // mounted 抛出会导致整个页面挂掉——表现就是键盘闪一下消失、
        // 调用方永远等不到回调。这里统一兜底成空串。
        const rawOptions: any = this.$page.loadOptions;
        const options = rawOptions && typeof rawOptions === 'object' ? rawOptions : {};
        const rawInitial = options.data;
        let initialText = '';
        if (typeof rawInitial === 'string') initialText = rawInitial === '[object Object]' ? '' : rawInitial;
        else if (typeof rawInitial === 'number' || typeof rawInitial === 'boolean') initialText = String(rawInitial);
        this.editor.handleInput(initialText);
        // 页面 options 经过平台桥接后布尔值会变成字符串（"true"），两种都要认。
        const numericRaw: any = options.numeric;
        this.numericMode = numericRaw === true || numericRaw === 'true' || numericRaw === 1 || numericRaw === '1';
        this.$page.$npage.setSupportBack(false);
        this.$page.$npage.on("backpressed", () => { this.close(); });
    },
    unmount() {
        this.pageDestroyed = true;
        this.clearVoiceStatusTimer();
        this.clearVoicePollTimer();
        try { Speech.cancelStream(); } catch (e) { /* ignore */ }
        this.voiceRecording = false;
        this.voiceRecognizing = false;
        this.voicePartial = '';
        ScanInput.deinitialize();
    },
    computed: {
        allChars() {
            if (!this.editor) return [];

            const chars: any[] = [];
            const { row, col } = this.editor.cursor.pos;
            const baseCharWidth = 8;
            const lineHeight = 16;

            const selectionRange = this.editor.selection.getNormalizedRange();
            const visibleLines = this.editor.getVisibleLines();

            visibleLines.forEach(lineInfo => {
                const { logicalRow, startCharIndex, displayRow, line } = lineInfo;
                const scrollOffsetWidth = getPositionWidth(line, startCharIndex, baseCharWidth);

                const maxVisibleWidth = this.editor!.maxColumns * baseCharWidth;

                let currentWidth = 0;
                let charIndex = startCharIndex;

                while (charIndex < line.length && currentWidth < maxVisibleWidth) {
                    const char = line[charIndex];
                    const charWidth = getCharWidth(char, baseCharWidth);

                    if (currentWidth + charWidth > maxVisibleWidth) {
                        break;
                    }

                    const isCursor = (logicalRow === row && charIndex === col);
                    let isSelected = false;

                    if (selectionRange) {
                        const { start, end } = selectionRange;
                        if (logicalRow > start.row && logicalRow < end.row) {
                            isSelected = true;
                        } else if (logicalRow === start.row && logicalRow === end.row) {
                            isSelected = charIndex >= start.col && charIndex < end.col;
                        } else if (logicalRow === start.row) {
                            isSelected = charIndex >= start.col;
                        } else if (logicalRow === end.row) {
                            isSelected = charIndex < end.col;
                        }
                    }

                    chars.push({
                        id: `char-${logicalRow}-${charIndex}`,
                        text: char,
                        isCursor,
                        isSelected,
                        style: {
                            position: 'absolute',
                            left: `${currentWidth}px`,
                            top: `${displayRow * lineHeight}px`,
                            width: `${charWidth}px`,
                            height: `${lineHeight}px`
                        }
                    });

                    if (isCursor && this.editor && this.editor.insertMode) {
                        chars.push({
                            id: `cursor-line-${logicalRow}-${charIndex}`,
                            text: '',
                            isCursor: false,
                            isSelected: false,
                            style: {
                                position: 'absolute',
                                left: `${currentWidth}px`,
                                top: `${displayRow * lineHeight}px`,
                                width: '1px',
                                height: `${lineHeight}px`,
                                backgroundColor: 'white',
                                zIndex: 7
                            }
                        });
                    }

                    currentWidth += charWidth;
                    charIndex++;
                }

                if (logicalRow === row && col >= startCharIndex && col >= line.length) {
                    const cursorWidth = getPositionWidth(line, col, baseCharWidth) - scrollOffsetWidth;

                    if (cursorWidth >= 0 && cursorWidth < maxVisibleWidth) {
                        chars.push({
                            id: `char-${logicalRow}-${col}`,
                            text: ' ',
                            isCursor: true,
                            isSelected: false,
                            style: {
                                position: 'absolute',
                                left: `${cursorWidth}px`,
                                top: `${displayRow * lineHeight}px`,
                                width: `${baseCharWidth}px`,
                                height: `${lineHeight}px`
                            }
                        });

                        if (this.editor && this.editor.insertMode) {
                            chars.push({
                                id: `cursor-line-${logicalRow}-${col}`,
                                text: '',
                                isCursor: false,
                                isSelected: false,
                                style: {
                                    position: 'absolute',
                                    left: `${cursorWidth}px`,
                                    top: `${displayRow * lineHeight}px`,
                                    width: '1px',
                                    height: `${lineHeight}px`,
                                    backgroundColor: 'white',
                                    zIndex: 7
                                }
                            });
                        }
                    }
                }
            });

            return chars;
        },

        keyboardKeys(this: any) {
            // 大键盘：键宽高各放大约 1.35 倍，手指更容易点准；
            // 同时裁掉方向键/编辑键/Tab/Ctrl 这类高级功能，只留打字必需的键，
            // 否则放大后一排根本放不下。
            const numeric = !!this.numericMode;
            const big = !!this.bigKeys;
            // 560x170（老设备）：保持原始键宽 31/45/140、键高 34（5 排）/42（4 排）。
            // 更宽的屏幕：小键盘 18 列、大键盘 12 列、数字键盘 4 列，
            // 按视口宽度均分并整体居中，高度按视口高度平分（172 → 4 排每排 43）。
            const viewW = getViewportWidth();
            const viewH = getViewportHeight();
            let keyHeight = numeric ? 42 : (big ? 42 : 34);
            let standardKeyWidth = numeric ? 140 : (big ? 45 : 31);
            let baseX = 0;
            let baseY = 0;
            if (viewW > 560 || viewH > 170) {
                const rows = numeric ? 4 : (big ? 4 : 5);
                const units = numeric ? 4 : (big ? 12 : 18);
                const fittedHeight = Math.floor(viewH / rows);
                if (fittedHeight > 0) keyHeight = fittedHeight;
                const fittedWidth = Math.floor(viewW / units);
                if (fittedWidth > 0) standardKeyWidth = fittedWidth;
                baseX = Math.max(0, Math.floor((viewW - units * standardKeyWidth) / 2));
                baseY = Math.max(0, Math.floor((viewH - rows * keyHeight) / 2));
            }
            const fontSize = numeric ? 24 : (big ? 22 : 20);

            const keyboardLayout: any[] = numeric ? this.numericLayout() : (big ? this.bigLayout() : this.smallLayout());

            const generatedKeys: any[] = [];
            let keyId = 0;

            keyboardLayout.forEach((row, rowIndex) => {
                let currentX = baseX;
                const currentY = baseY + rowIndex * keyHeight;
                row.forEach((keyConfig) => {
                    const keyWidth = Math.round((keyConfig.width || 1) * standardKeyWidth);
                    const isActive = this.isKeyActive(keyConfig.value);
                    if (keyConfig.leftOffset) { currentX += keyConfig.leftOffset * standardKeyWidth; }
                    let displayText = keyConfig.displayText;
                    if (this.editor && this.editor.shiftPressed &&
                        keyConfig.value.trim().length == 1 &&
                        !/[a-zA-Z]/.test(keyConfig.value)) {
                        displayText = this.editor.getShiftedChar(keyConfig.value);
                    }
                    generatedKeys.push({
                        id: `key-${keyId++}`,
                        value: keyConfig.value,
                        displayText,
                        isActive,
                        style: {
                            left: `${currentX}px`,
                            top: `${currentY}px`,
                            width: `${keyWidth}px`,
                            height: `${keyHeight}px`,
                            backgroundColor: isActive ? 'rgba(255, 255, 255, 0.3)' : 'rgba(255, 255, 255, 0.1)',
                            lineHeight: `${keyHeight}px`,
                            fontSize: `${fontSize}px`,
                        },
                    });
                    currentX += keyWidth;
                });
            });
            if (this.voiceMode) {
                const bottomY = baseY + (keyboardLayout.length - 1) * keyHeight;
                // 小键盘只把左侧输入区改成语音按钮，右侧 Insert/Home/PageUp 等
                // 以及方向键保持可见可用。
                const keepRightFrom = baseX + 15 * standardKeyWidth;
                return generatedKeys.filter((key) => {
                    const top = Number(String(key.style.top).replace('px', ''));
                    if (Math.abs(top - bottomY) < 0.5) return true;
                    if (numeric || big) return false;
                    const left = Number(String(key.style.left).replace('px', ''));
                    return left >= keepRightFrom - 0.5;
                });
            }
            return generatedKeys;
        },

        voiceButtonStyle(this: any) {
            const viewW = getViewportWidth();
            const viewH = getViewportHeight();
            const numeric = !!this.numericMode;
            const big = !!this.bigKeys;
            const rows = numeric ? 4 : (big ? 4 : 5);
            const units = numeric ? 4 : (big ? 12 : 18);
            let keyHeight = numeric ? 42 : (big ? 42 : 34);
            let standardKeyWidth = numeric ? 140 : (big ? 45 : 31);
            let baseX = 0;
            let baseY = 0;
            if (viewW > 560 || viewH > 170) {
                const fittedHeight = Math.floor(viewH / rows);
                if (fittedHeight > 0) keyHeight = fittedHeight;
                const fittedWidth = Math.floor(viewW / units);
                if (fittedWidth > 0) standardKeyWidth = fittedWidth;
                baseX = Math.max(0, Math.floor((viewW - units * standardKeyWidth) / 2));
                baseY = Math.max(0, Math.floor((viewH - rows * keyHeight) / 2));
            }
            const width = (!numeric && !big ? 15 : units) * standardKeyWidth;
            const height = (rows - 1) * keyHeight;
            return {
                left: `${baseX}px`,
                top: `${baseY}px`,
                width: `${width}px`,
                height: `${height}px`,
                lineHeight: `${height}px`,
            };
        },
        voiceButtonText(this: any) {
            if (this.voiceRecognizing) return '识别中';
            if (this.voiceError) return this.voiceError;
            if (this.voiceCancelArmed) return '松开取消';
            if (this.voiceRecording) return '松开发送';
            return '按住说话';
        },
        voiceButtonClass(this: any) {
            return {
                'voice-btn-busy': !!this.voiceRecognizing,
                'voice-btn-cancel': !!this.voiceCancelArmed,
                'voice-btn-active': !!this.voiceRecording && !this.voiceCancelArmed,
            };
        },
        candidateItems(this: any) {
            const startIndex = this.candidatePageIndex * 9;
            const endIndex = Math.min(startIndex + 9, this.candidates.length);
            this.visibleCandidates = this.candidates.slice(startIndex, endIndex);
            const elements = [];
            let leftOffset = 0;
            for (const index in this.visibleCandidates) {
                const candidate = this.visibleCandidates[index];
                elements.push({
                    id: `candidate-${index}`,
                    // 纠错得来的候选加个提示符，让用户知道这是"猜"的
                    display: `${Number(index) + 1}. ${candidate.hanZi}${candidate.corrected ? '·纠' : ''}`,
                    style: {
                        left: `${leftOffset}px`,
                        width: `${candidate.hanZi.length * 16 + 16}px`,
                    },
                    selected: index == this.selectedCandidateIndex,
                });
                leftOffset += candidate.hanZi.length * 16 + 16 + 5;
            }
            return elements;
        },
    },

    methods: {
        /**
         * 小键盘布局：保留完整功能键（Tab/Ctrl/方向键/编辑键），和以前一致。
         */
        smallLayout(): any[] {
            return [
                [
                    { value: '`', displayText: '`' },
                    { value: '1', displayText: '1' },
                    { value: '2', displayText: '2' },
                    { value: '3', displayText: '3' },
                    { value: '4', displayText: '4' },
                    { value: '5', displayText: '5' },
                    { value: '6', displayText: '6' },
                    { value: '7', displayText: '7' },
                    { value: '8', displayText: '8' },
                    { value: '9', displayText: '9' },
                    { value: '0', displayText: '0' },
                    { value: '-', displayText: '-' },
                    { value: '=', displayText: '=' },
                    { value: 'Backspace', displayText: 'back', width: 2 },
                    { value: 'Insert', displayText: 'ins' },
                    { value: 'Home', displayText: 'hm' },
                    { value: 'PageUp', displayText: 'pu' },
                ],
                [
                    { value: 'Tab', displayText: 'Tab', width: 1.5 },
                    { value: 'q', displayText: 'Q' },
                    { value: 'w', displayText: 'W' },
                    { value: 'e', displayText: 'E' },
                    { value: 'r', displayText: 'R' },
                    { value: 't', displayText: 'T' },
                    { value: 'y', displayText: 'Y' },
                    { value: 'u', displayText: 'U' },
                    { value: 'i', displayText: 'I' },
                    { value: 'o', displayText: 'O' },
                    { value: 'p', displayText: 'P' },
                    { value: '[', displayText: '[' },
                    { value: ']', displayText: ']' },
                    { value: '\\', displayText: '\\', width: 1.5 },
                    { value: 'Delete', displayText: 'del' },
                    { value: 'End', displayText: 'ed' },
                    { value: 'PageDown', displayText: 'pd' },
                ],
                [
                    { value: 'CapsLock', displayText: 'Caps', width: 2 },
                    { value: 'a', displayText: 'A' },
                    { value: 's', displayText: 'S' },
                    { value: 'd', displayText: 'D' },
                    { value: 'f', displayText: 'F' },
                    { value: 'g', displayText: 'G' },
                    { value: 'h', displayText: 'H' },
                    { value: 'j', displayText: 'J' },
                    { value: 'k', displayText: 'K' },
                    { value: 'l', displayText: 'L' },
                    { value: ';', displayText: ';' },
                    { value: "'", displayText: "'" },
                    { value: 'Enter', displayText: 'Enter', width: 2 },
                ],
                [
                    { value: 'Shift', displayText: 'Shift', width: 2.5 },
                    { value: 'z', displayText: 'Z' },
                    { value: 'x', displayText: 'X' },
                    { value: 'c', displayText: 'C' },
                    { value: 'v', displayText: 'V' },
                    { value: 'b', displayText: 'B' },
                    { value: 'n', displayText: 'N' },
                    { value: 'm', displayText: 'M' },
                    { value: ',', displayText: ',' },
                    { value: '.', displayText: '.' },
                    { value: '/', displayText: '/' },
                    { value: 'Shift', displayText: 'Shift', width: 2.5 },
                    { value: 'ArrowUp', displayText: '↑', leftOffset: 1 },
                ],
                [
                    { value: 'Control', displayText: 'Ctrl', width: 1.5 },
                    { value: 'Zh', displayText: this.isChineseMode ? '中' : 'En', width: 1.5 },
                    // 「大」紧贴空格左边：切换大键盘。
                    // 空格宽度按“整行仍需 18 个标准键宽”反推：
                    // 1.5+1.5+1+7.5+1+1+1.5+1+1+1 = 18，
                    // 和上面两排等宽，否则最下面一行会明显短一截。
                    { value: 'BigKeys', displayText: '大', width: 1 },
                    { value: ' ', displayText: '', width: 6.5 },
                    { value: 'Voice', displayText: this.voiceMode ? '键' : '语', width: 1 },
                    { value: 'Scan', displayText: 'Sc' },
                    { value: 'Close', displayText: 'cl' },
                    { value: 'Control', displayText: 'Ctrl', width: 1.5 },
                    { value: 'ArrowLeft', displayText: '←' },
                    { value: 'ArrowDown', displayText: '↓' },
                    { value: 'ArrowRight', displayText: '→' },
                ],
            ];
        },

        /**
         * 纯数字键盘：4×4 大按键，整屏都是数字，方便在 560×170 上快速输入。
         * 保留小数点（温度/TopP 等小数参数需要）、清空（可选字段留空表示跟随预设）
         * 和确定键；中文/字母/功能键全部不显示。
         */
        numericLayout(): any[] {
            return [
                [
                    { value: '7', displayText: '7' },
                    { value: '8', displayText: '8' },
                    { value: '9', displayText: '9' },
                    { value: 'Backspace', displayText: '退' },
                ],
                [
                    { value: '4', displayText: '4' },
                    { value: '5', displayText: '5' },
                    { value: '6', displayText: '6' },
                    { value: 'Clear', displayText: '清' },
                ],
                [
                    { value: '1', displayText: '1' },
                    { value: '2', displayText: '2' },
                    { value: '3', displayText: '3' },
                    { value: '.', displayText: '.' },
                ],
                [
                    { value: '0', displayText: '0', width: 2 },
                    { value: 'Voice', displayText: this.voiceMode ? '键' : '语' },
                    { value: 'Close', displayText: '确' },
                ],
            ];
        },

        /**
         * 大键盘布局：键更大更易点中，只保留打字必需的键。
         * 省掉 Tab/Ctrl/方向键/编辑键，为放大后的字母键腾出宽度。
         */
        bigLayout(): any[] {
            // 大键盘 = 标准键盘的放大版，4 排 42px（4×42=168 ≤ 170，高度不压缩）。
            //
            // 键位按真实键盘摆放：
            //   数字行末尾是退格；
            //   中英切换放在 Caps 的位置（A 排左端）；
            //   大小切换放在右 Shift 的位置（Z 排右端）；
            //   回车在 A 排末尾并一直撑到最右边。
            //
            // 错排靠“各排首个按键的宽度”实现，每排比上一排右移 0.5 键（22.5px）：
            //   Q 从 1.0 键起、A 从 1.5 键起、Z 从 2.0 键起，
            //   和真实键盘 1.5 / 1.75 / 2.25 的比例关系一致。
            return [
                [
                    { value: '1', displayText: '1' },
                    { value: '2', displayText: '2' },
                    { value: '3', displayText: '3' },
                    { value: '4', displayText: '4' },
                    { value: '5', displayText: '5' },
                    { value: '6', displayText: '6' },
                    { value: '7', displayText: '7' },
                    { value: '8', displayText: '8' },
                    { value: '9', displayText: '9' },
                    { value: '0', displayText: '0' },
                    // 退格加宽到 2 键，位于数字行末尾（正常位置）
                    { value: 'Backspace', displayText: '退', width: 2 },
                ],
                [
                    // 右移 1 键
                    { value: 'q', displayText: 'Q', leftOffset: 1 },
                    { value: 'w', displayText: 'W' },
                    { value: 'e', displayText: 'E' },
                    { value: 'r', displayText: 'R' },
                    { value: 't', displayText: 'T' },
                    { value: 'y', displayText: 'Y' },
                    { value: 'u', displayText: 'U' },
                    { value: 'i', displayText: 'I' },
                    { value: 'o', displayText: 'O' },
                    { value: 'p', displayText: 'P' },
                    { value: '\\', displayText: '\\' },
                ],
                [
                    // 中英切换占 Caps 的位置（A 排左端）
                    { value: 'Zh', displayText: this.isChineseMode ? '中' : 'En', width: 1.5 },
                    { value: 'a', displayText: 'A' },
                    { value: 's', displayText: 'S' },
                    { value: 'd', displayText: 'D' },
                    { value: 'f', displayText: 'F' },
                    { value: 'g', displayText: 'G' },
                    { value: 'h', displayText: 'H' },
                    { value: 'j', displayText: 'J' },
                    { value: 'k', displayText: 'K' },
                    { value: 'l', displayText: 'L' },
                    // 回车延伸到最右侧
                    { value: 'Enter', displayText: '回', width: 1.5 },
                ],
                [
                    // 左 Shift 加宽到 2 键，把 Z 推到 A 的右下方形成错位；
                    // 右端是大小切换（右 Shift 的位置）
                    { value: 'Shift', displayText: '⇧', width: 1 },
                    { value: 'z', displayText: 'Z' },
                    { value: 'x', displayText: 'X' },
                    { value: 'c', displayText: 'C' },
                    { value: 'v', displayText: 'V' },
                    { value: 'b', displayText: 'B' },
                    { value: 'n', displayText: 'N' },
                    { value: 'm', displayText: 'M' },
                    { value: ',', displayText: ',' },
                    { value: '.', displayText: '.' },
                    { value: 'Voice', displayText: this.voiceMode ? '键' : '语', width: 1 },
                    { value: 'BigKeys', displayText: '小' },
                ],
            ];
        },

        close() {
            $falcon.trigger<string>('softKeyboard', this.editor?.textBuffer.data.join('\n') || '');
            this.$page.finish();
        },
        clearVoiceStatusTimer() {
            if (this.voiceStatusTimer) {
                clearTimeout(this.voiceStatusTimer);
                this.voiceStatusTimer = null;
            }
        },
        clearVoicePollTimer() {
            if (this.voicePollTimer) {
                clearInterval(this.voicePollTimer);
                this.voicePollTimer = null;
            }
        },
        startVoicePoll() {
            this.clearVoicePollTimer();
            this.voicePollTimer = setInterval(() => this.pollVoiceState(), 100);
        },
        pollVoiceState() {
            if (this.pageDestroyed) {
                this.clearVoicePollTimer();
                return;
            }
            let state: any = null;
            try {
                state = Speech.getStreamState();
            } catch (e) {
                this.clearVoicePollTimer();
                this.voiceRecording = false;
                this.voiceRecognizing = false;
                this.voicePartial = '';
                this.setVoiceError('识别失败');
                this.$forceUpdate();
                return;
            }
            if (!state) return;
            let changed = false;
            const partial = state.partialText ? String(state.partialText) : '';
            if (partial && partial !== this.voicePartial) {
                this.voicePartial = partial;
                changed = true;
            }
            if (this.voiceRecording) {
                if (state.done) {
                    this.voiceRecording = false;
                    this.voiceRecognizing = false;
                    this.voiceCancelArmed = false;
                    this.voiceTouchStartY = -1;
                    this.voicePartial = '';
                    this.clearVoicePollTimer();
                    this.setVoiceError('录音失败');
                    changed = true;
                }
                if (changed) this.$forceUpdate();
                return;
            }
            if (this.voiceRecognizing) {
                if (state.done) {
                    this.clearVoicePollTimer();
                    this.voiceRecognizing = false;
                    const finalText = state.finalText ? String(state.finalText) : (state.partialText ? String(state.partialText) : '');
                    const err = state.error ? String(state.error) : '';
                    this.voicePartial = '';
                    if (err) {
                        this.setVoiceError('识别失败');
                    } else if (finalText) {
                        if (this.editor) this.editor.handleInput(finalText);
                        this.voiceError = '';
                    } else {
                        this.setVoiceError('识别失败');
                    }
                    changed = true;
                }
                if (changed) this.$forceUpdate();
                return;
            }
            this.clearVoicePollTimer();
            if (changed) this.$forceUpdate();
        },
        setVoiceError(text: string) {
            this.voiceError = text || '失败';
            this.clearVoiceStatusTimer();
            this.voiceStatusTimer = setTimeout(() => {
                this.voiceStatusTimer = null;
                this.voiceError = '';
                this.$forceUpdate();
            }, 1600);
        },
        toggleVoiceMode() {
            if (this.voiceRecognizing) return;
            if (this.voiceMode) {
                if (this.voiceRecording) this.stopVoiceRecording(true);
                this.voiceMode = false;
                this.voiceError = '';
                this.clearVoiceStatusTimer();
            } else {
                this.commitRawPinyin();
                this.updatePinyin('');
                this.keyPopup.visible = false;
                this.voiceMode = true;
                this.voiceError = '';
            }
            this.$forceUpdate();
        },
        onVoiceTouchStart(e: any) {
            if (this.voiceRecognizing || this.voiceRecording) return;
            this.voiceError = '';
            this.clearVoiceStatusTimer();
            const y = touchY(firstTouch(e, false));
            this.voiceTouchStartY = y == null ? -1 : y;
            this.voiceCancelArmed = false;
            try {
                const state: any = Speech.startStream();
                if (!state || state.ok === false) throw new Error((state && state.error) || '录音失败');
                this.voiceRecording = true;
                this.voicePartial = '';
                this.startVoicePoll();
            } catch (err) {
                this.voiceRecording = false;
                this.voicePartial = '';
                this.setVoiceError('录音失败');
            }
            this.$forceUpdate();
        },
        onVoiceTouchMove(e: any) {
            if (!this.voiceRecording) return;
            const y = touchY(firstTouch(e, false));
            if (this.voiceTouchStartY >= 0 && y != null) {
                const armed = this.voiceTouchStartY - y >= VOICE_CANCEL_THRESHOLD;
                if (armed !== this.voiceCancelArmed) {
                    this.voiceCancelArmed = armed;
                    this.$forceUpdate();
                }
            }
        },
        onVoiceTouchEnd(e: any) {
            if (!this.voiceRecording) return;
            const y = touchY(firstTouch(e, true));
            if (this.voiceTouchStartY >= 0 && y != null) {
                this.voiceCancelArmed = this.voiceTouchStartY - y >= VOICE_CANCEL_THRESHOLD;
            }
            this.stopVoiceRecording(this.voiceCancelArmed);
        },
        onVoiceTouchCancel() {
            if (!this.voiceRecording) return;
            this.stopVoiceRecording(true);
        },
        stopVoiceRecording(discard: boolean) {
            if (!this.voiceRecording) return;
            this.voiceRecording = false;
            this.voiceCancelArmed = false;
            this.voiceTouchStartY = -1;
            if (discard) {
                this.clearVoicePollTimer();
                this.voiceRecognizing = false;
                this.voicePartial = '';
                try { Speech.cancelStream(); } catch (e) { /* ignore */ }
                this.$forceUpdate();
                return;
            }
            try {
                Speech.stopStream();
            } catch (e) {
                this.clearVoicePollTimer();
                this.voicePartial = '';
                this.setVoiceError('识别失败');
                this.$forceUpdate();
                return;
            }
            this.voiceRecognizing = true;
            if (this.voicePollTimer === null) this.startVoicePoll();
            this.$forceUpdate();
        },
        clicked(key: string) {
            if (key === 'Close') { this.close(); }
            if (key === 'Voice') { this.toggleVoiceMode(); return; }
            if (key === 'Clear') {
                if (this.editor) {
                    this.editor.clearInput();
                }
                this.$forceUpdate();
                return;
            }
            if (key === 'BigKeys') {
                // 键盘尺寸切换：不影响输入状态（拼音、候选、光标都保留）。
                this.bigKeys = !this.bigKeys;
                this.$forceUpdate();
                return;
            }
            if (this.editor) {
                if (key === 'Zh') {
                    showLoading();
                    IME.initialize().then(() => {
                        hideLoading();
                        this.isChineseMode = !this.isChineseMode;
                        this.updatePinyin('');
                    });
                } else if (this.isChineseMode) {
                    this.handleChineseInput(key);
                } else {
                    this.editor.pressKey(key);
                }
                this.showKeyPopup(key);
                this.$forceUpdate();
            }
        },
        handlePunctuationInput(key: string) {
            const fullWidthPunctuationMap = new Map<string, string>([
                [',', '，'],
                ['.', '。'],
                [';', '；'],
                [':', '：'],
                ['?', '？'],
                ['!', '！'],
                ['(', '（'],
                [')', '）'],
                ['[', '【'],
                [']', '】'],
                ['"', '“”'],
                ["'", "‘’"],
                ['<', '《'],
                ['>', '》'],
                ['\\', '、'],
                ['/', '、'],
                ['_', '——'],
                ['$', '￥'],
                ['^', '……'],
                ['`', '·'],
            ]);

            let convertedKey = key;
            if (this.editor!.shiftPressed && fullWidthPunctuationMap.has(key)) {
                const shiftedChar = this.editor!.getShiftedChar(key);
                convertedKey = fullWidthPunctuationMap.get(shiftedChar) || fullWidthPunctuationMap.get(key) || key;
            } else if (fullWidthPunctuationMap.has(key)) {
                convertedKey = fullWidthPunctuationMap.get(key) || key;
            }
            if (convertedKey !== key) {
                this.editor!.handleInput(convertedKey);
            } else {
                this.editor!.pressKey(convertedKey);
            }
        },
        /** 把当前拼音原样上屏并清空缓冲。空格/回车/方向键都会用到。 */
        commitRawPinyin() {
            if (!this.currentPinyin) return;
            this.editor!.handleInput(this.currentPinyin);
            this.updatePinyin('');
        },

        handleChineseInput(key: string) {
            // 正在拼写时按 Ctrl/Shift 组合键：先把拼音上屏再执行命令。
            // 否则字母会绕过拼音缓冲直接被当成正文敲进文档，
            // 结果是拼音残留 + 文本乱入，这是最容易被感知的“不跟手”。
            if ((this.editor!.controlPressed || this.editor!.shiftPressed) && this.currentPinyin) {
                this.commitRawPinyin();
            }

            if (!this.editor!.controlPressed && !this.editor!.shiftPressed && /^[a-zA-Z]$/.test(key)) {
                this.updatePinyin(this.currentPinyin + key.toLowerCase());
            } else if (key === 'Backspace' && this.currentPinyin.length > 0) {
                this.updatePinyin(this.currentPinyin.slice(0, -1));
            } else if (key === 'Enter') {
                // 回车只负责“结束拼写”：把当前拼音原样上屏。
                // 以前有候选时回车会选第一个候选，用户想打英文/原样拼音时
                // 会被强行换成汉字；候选改由数字键或空格选择。
                if (this.currentPinyin.length > 0) {
                    this.commitRawPinyin();
                } else {
                    this.editor!.pressKey('Enter');
                }
            } else if (key === ' ' && this.candidates.length === 0 && this.currentPinyin.length > 0) {
                // 没有候选（打错或拼音不完整）时按空格：
                // 常规输入法会把已输入的字母原样上屏。
                // 以前这里是插入一个空格，拼音缓冲却留着，
                // 后续字母继续追加在那串残留拼音后面，越打越乱。
                this.commitRawPinyin();
            } else if (this.candidates.length > 0) {
                if (/^[1-9]$/.test(key)) {
                    const index = parseInt(key) - 1;
                    if (index < this.visibleCandidates.length) {
                        this.selectCandidate(index);
                    }
                } else if (key === ' ') {
                    this.selectCandidate(this.selectedCandidateIndex);
                } else if (key === '=') {
                    this.nextCandidatePage();
                } else if (key === '-') {
                    this.prevCandidatePage();
                } else if (key === 'ArrowLeft') {
                    if (this.selectedCandidateIndex > 0) {
                        this.selectedCandidateIndex--;
                    } else {
                        this.prevCandidatePage();
                        this.selectedCandidateIndex = Math.min(9, this.visibleCandidates.length) - 1;
                    }
                } else if (key === 'ArrowRight') {
                    if (this.selectedCandidateIndex < this.visibleCandidates.length - 1) {
                        this.selectedCandidateIndex++;
                    } else {
                        this.nextCandidatePage();
                    }
                } else {
                    this.handlePunctuationInput(key);
                }
            } else {
                this.handlePunctuationInput(key);
            }
        },

        updatePinyin(newPinyin: string) {
            this.currentPinyin = newPinyin;
            let cached = this.candidateCache.get(newPinyin);
            if (cached === undefined) {
                cached = IME.getCandidates(newPinyin);
                if (this.candidateCache.size >= 64) {
                    this.candidateCache.clear();
                }
                this.candidateCache.set(newPinyin, cached);
            }
            this.candidates = cached;
            this.candidatePageIndex = 0;
            this.selectedCandidateIndex = 0;

        },

        async selectCandidate(index: number) {
            if (index >= 0 && index < this.visibleCandidates.length) {
                const candidate = this.visibleCandidates[index];
                this.editor!.handleInput(candidate.hanZi);
                IME.updateWordFrequency(candidate.pinyin, candidate.hanZi);
                this.candidateCache.clear();

                this.pinyinHistory.push(...candidate.pinyin);
                this.hanZiHistory += candidate.hanZi;

                const newPinyin = this.currentPinyin.slice(candidate.pinyin.join('').length);
                if (newPinyin.length === 0) {
                    IME.updateWordFrequency(this.pinyinHistory, this.hanZiHistory);
                    this.pinyinHistory = [];
                    this.hanZiHistory = '';
                }
                this.updatePinyin(newPinyin);
            }
        },

        nextCandidatePage() {
            if (this.candidatePageIndex < Math.ceil(this.candidates.length / 9) - 1) {
                this.candidatePageIndex++;
                this.selectedCandidateIndex = 0;
            }
        },

        prevCandidatePage() {
            if (this.candidatePageIndex > 0) {
                this.candidatePageIndex--;
                this.selectedCandidateIndex = 0;
            }
        },

        showKeyPopup(keyValue: string) {
            if (keyValue.trim().length !== 1) { return; }

            const keyElement = this.keyboardKeys.find(k => k.value === keyValue);
            if (!keyElement) return;

            let displayText = keyElement.displayText;
            if (this.editor && this.editor.shiftPressed) {
                displayText = this.editor.getShiftedChar(keyValue);
            }

            const keyLeft = parseInt(keyElement.style.left);
            const keyTop = parseInt(keyElement.style.top);
            const keyWidth = parseInt(keyElement.style.width);
            const popupWidth = 40;
            const popupHeight = 40;
            const popupTop = keyTop - popupHeight;
            this.keyPopup = {
                visible: true,
                displayText: displayText,
                style: {
                    left: `${keyLeft + keyWidth / 2 - popupWidth / 2}px`,
                    top: `${popupTop}px`,
                    width: `${popupWidth}px`,
                    height: `${popupHeight}px`,
                    lineHeight: `${popupHeight}px`,
                    fontSize: `${popupHeight * 0.8}px`,
                }
            };
            if (this.popupTimer) { clearTimeout(this.popupTimer); }
            this.popupTimer = setTimeout(() => {
                this.keyPopup.visible = false;
                this.popupTimer = null;
            }, 1000);
        },

        isKeyActive(key: any) {
            if (!this.editor) return false;
            switch (key) {
                case 'CapsLock':
                    return this.editor.capsLock;
                case 'Shift':
                    return this.editor.shiftPressed;
                case 'Control':
                    return this.editor.controlPressed;
                case 'Insert':
                    return this.editor.insertMode;
                case 'Scan':
                    return this.editor.scanEnabled;
                default:
                    return false;
            }
        }
    },
    beforeDestroy() {
        this.pageDestroyed = true;
        this.clearVoiceStatusTimer();
        if (this.voiceRecording) {
            try { AudioTest.stopRecord(); } catch (e) { /* ignore */ }
            this.voiceRecording = false;
        }
        if (this.popupTimer) { clearTimeout(this.popupTimer); }
    }
});

export default softKeyboard;
