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

import Cursor, { POS } from './cursor';
import Selection from './selection';
import TextBuffer from './textBuffer';
import History from './history';
import { getPositionWidth, findCharPositionByWidth } from '../utils/charUtils';
import { ScanInput } from 'langningchen';

export default class Editor {
    insertMode: boolean = true;
    controlPressed: boolean = false;
    shiftPressed: boolean = false;
    capsLock: boolean = false;
    scanEnabled: boolean = false;
    // 上一次写入的扫描文本，用于对 OCR 的渐进式结果做前缀去重
    lastScanText: string = '';
    clipboard: string = '';
    maxLines: number = 0;
    scrollOffset: number = 0;
    horizontalScrollOffset: number = 0;
    maxColumns: number = 0;
    cursor: Cursor;
    selection: Selection;
    textBuffer: TextBuffer;
    history: History;
    keyMap: Map<string, Function> = new Map();
    shiftedChars = new Map<string, string>([
        ['`', '~'], ['1', '!'], ['2', '@'], ['3', '#'], ['4', '$'], ['5', '%'], ['6', '^'], ['7', '&'], ['8', '*'], ['9', '('], ['0', ')'],
        ['-', '_'], ['=', '+'], ['[', '{'], [']', '}'], ['\\', '|'], [';', ':'], ["'", '"'], [',', '<'], ['.', '>'], ['/', '?'],
    ]);

    constructor(maxColumns: number, maxLines: number) {
        this.maxLines = maxLines;
        this.maxColumns = maxColumns;

        this.cursor = new Cursor();
        this.selection = new Selection(this.cursor);
        this.textBuffer = new TextBuffer();
        this.history = new History(this.textBuffer.data, this.cursor.pos);

        this.keyMap.set('Enter', () => {
            if (this.controlPressed) {
                const currentRow = this.cursor.pos.row;
                const newPos = this.textBuffer.insertText({ row: currentRow, col: this.textBuffer.data[currentRow].length }, '\n');
                this.cursor.move({ row: newPos.row, col: 0 }, this.textBuffer.data);
                this.history.saveState(this.textBuffer.data, this.cursor.pos);
            } else {
                this.handleInput('\n');
            }
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('Tab', () => { this.handleInput('    '); this.controlPressed = this.shiftPressed = false; });
        this.keyMap.set('Backspace', () => {
            const range = this.selection.getNormalizedRange();
            if (this.controlPressed && !range) {
                const originalPos = this.cursor.pos;
                this.cursor.moveWordLeft(this.textBuffer.data);
                const wordStart = { row: this.cursor.pos.row, col: this.cursor.pos.col };
                this.textBuffer.deleteText({ start: wordStart, end: originalPos });
                this.cursor.move(wordStart, this.textBuffer.data);
            } else if (range) {
                this.textBuffer.deleteText(range);
                this.cursor.move(range.start, this.textBuffer.data);
                this.selection.clear();
            } else {
                const newPos = this.textBuffer.backspace(this.cursor.pos);
                this.cursor.move(newPos, this.textBuffer.data);
            }
            this.history.saveState(this.textBuffer.data, this.cursor.pos);
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('Delete', () => {
            const range = this.selection.getNormalizedRange();
            if (range) {
                this.textBuffer.deleteText(range);
                this.cursor.move(range.start, this.textBuffer.data);
                this.selection.clear();
            } else {
                this.textBuffer.deleteForward(this.cursor.pos);
            }
            this.history.saveState(this.textBuffer.data, this.cursor.pos);
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('Insert', () => { this.insertMode = !this.insertMode; });
        this.keyMap.set('Home', () => {
            if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                this.cursor.moveToHome(this.controlPressed, this.textBuffer.data);
                this.selection.update();
            } else {
                this.cursor.moveToHome(this.controlPressed, this.textBuffer.data);
                this.selection.clear();
            }
            this.ensureCursorVisible();
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('End', () => {
            if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                this.cursor.moveToEnd(this.textBuffer.data, this.controlPressed);
                this.selection.update();
            } else {
                this.cursor.moveToEnd(this.textBuffer.data, this.controlPressed);
                this.selection.clear();
            }
            this.ensureCursorVisible();
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('ArrowLeft', () => {
            if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                if (this.controlPressed) {
                    this.cursor.moveWordLeft(this.textBuffer.data);
                } else {
                    this.cursor.moveLeft(this.textBuffer.data);
                }
                this.selection.update();
            } else {
                const range = this.selection.getNormalizedRange();
                if (range) {
                    this.cursor.move(range.start, this.textBuffer.data);
                    this.selection.clear();
                } else {
                    if (this.controlPressed) {
                        this.cursor.moveWordLeft(this.textBuffer.data);
                    } else {
                        this.cursor.moveLeft(this.textBuffer.data);
                    }
                }
            }
            this.ensureCursorVisible();
        });
        this.keyMap.set('ArrowRight', () => {
            if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                if (this.controlPressed) {
                    this.cursor.moveWordRight(this.textBuffer.data);
                } else {
                    this.cursor.moveRight(this.textBuffer.data);
                }
                this.selection.update();
            } else {
                const range = this.selection.getNormalizedRange();
                if (range) {
                    this.cursor.move(range.end, this.textBuffer.data);
                    this.selection.clear();
                } else {
                    if (this.controlPressed) {
                        this.cursor.moveWordRight(this.textBuffer.data);
                    } else {
                        this.cursor.moveRight(this.textBuffer.data);
                    }
                }
            }
            this.ensureCursorVisible();
        });
        this.keyMap.set('ArrowUp', () => {
            if (this.controlPressed) {
                this.scrollOffset = Math.max(0, this.scrollOffset - 1);
            } else if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                this.cursor.moveUp(this.textBuffer.data);
                this.selection.update();
                this.ensureCursorVisible();
            } else {
                this.cursor.moveUp(this.textBuffer.data);
                this.selection.clear();
                this.ensureCursorVisible();
            }
            this.controlPressed = false;
        });
        this.keyMap.set('ArrowDown', () => {
            if (this.controlPressed) {
                const maxScrollOffset = Math.max(0, this.textBuffer.data.length - this.maxLines);
                this.scrollOffset = Math.min(maxScrollOffset, this.scrollOffset + 1);
            } else if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                this.cursor.moveDown(this.textBuffer.data);
                this.selection.update();
                this.ensureCursorVisible();
            } else {
                this.cursor.moveDown(this.textBuffer.data);
                this.selection.clear();
                this.ensureCursorVisible();
            }
            this.controlPressed = false;
        });
        this.keyMap.set('PageUp', () => {
            if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                this.cursor.movePageUp(this.textBuffer.data);
                this.selection.update();
            } else {
                this.cursor.movePageUp(this.textBuffer.data);
                this.selection.clear();
            }
            this.ensureCursorVisible();
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('PageDown', () => {
            if (this.shiftPressed) {
                if (!this.selection.range) { this.selection.start(); }
                this.cursor.movePageDown(this.textBuffer.data);
                this.selection.update();
            } else {
                this.cursor.movePageDown(this.textBuffer.data);
                this.selection.clear();
            }
            this.ensureCursorVisible();
            this.controlPressed = this.shiftPressed = false;
        });
        this.keyMap.set('Control', () => { this.controlPressed = !this.controlPressed; });
        this.keyMap.set('Shift', () => {
            this.shiftPressed = !this.shiftPressed;
            if (!this.shiftPressed && this.selection.range) {
                const range = this.selection.getNormalizedRange();
                if (range && range.start === range.end) {
                    this.selection.clear();
                }
            }
        });
        this.keyMap.set('CapsLock', () => { this.capsLock = !this.capsLock; });
        // Scan 键切换流式扫描输入：开启后 OCR 结果边识别边填入，
        // 全程在 miniapp 内部完成，不再弹系统翻译界面。
        this.keyMap.set('Scan', () => {
            this.scanEnabled = !this.scanEnabled;
            if (this.scanEnabled) {
                // available() 为 false 时说明 YOCRManager 取不到实例，
                // 此时退回监听模式（旧行为），保证功能不至于完全不可用。
                ScanInput.available()
                    .then((ok: boolean) => {
                        if (ok) ScanInput.initialize();
                    })
                    .catch(() => { });
            } else {
                ScanInput.stop();
                ScanInput.deinitialize();
                // 关闭扫描后清空去重基准，下次重新扫不受上次影响
                this.lastScanText = '';
            }
        });
        this.keyMap.set('a', () => {
            if (this.controlPressed) {
                this.selection.clear();
                this.cursor.move({ row: 0, col: 0 }, this.textBuffer.data);
                this.selection.start();
                const lastRow = this.textBuffer.data.length - 1;
                const lastCol = this.textBuffer.data[lastRow].length;
                this.cursor.move({ row: lastRow, col: lastCol }, this.textBuffer.data);
                this.selection.update();
            } else {
                this.defaultInput('a');
            }
        });
        this.keyMap.set('c', () => {
            if (this.controlPressed) {
                const range = this.selection.getNormalizedRange();
                if (range) {
                    this.clipboard = this.textBuffer.getText(range);
                } else {
                    this.clipboard = this.textBuffer.data[this.cursor.pos.row];
                }
            } else {
                this.defaultInput('c');
            }
        });
        this.keyMap.set('x', () => {
            if (this.controlPressed) {
                const range = this.selection.getNormalizedRange();
                if (range) {
                    this.clipboard = this.textBuffer.getText(range);
                    this.textBuffer.deleteText(range);
                    this.cursor.move(range.start, this.textBuffer.data);
                    this.selection.clear();
                    this.history.saveState(this.textBuffer.data, this.cursor.pos);
                } else {
                    this.clipboard = this.textBuffer.data[this.cursor.pos.row];
                    if (this.textBuffer.data.length > 1) {
                        this.textBuffer.data.splice(this.cursor.pos.row, 1);
                        if (this.cursor.pos.row >= this.textBuffer.data.length) {
                            this.cursor.pos.row = this.textBuffer.data.length - 1;
                        }
                        this.cursor.pos.col = 0;
                    } else {
                        this.textBuffer.data[0] = '';
                        this.cursor.pos.col = 0;
                    }
                    this.cursor.preferredCol = this.cursor.pos.col;
                    this.history.saveState(this.textBuffer.data, this.cursor.pos);
                }
            } else {
                this.defaultInput('x');
            }
        });
        this.keyMap.set('v', () => {
            if (this.controlPressed) {
                this.handleInput(this.clipboard);
            } else {
                this.defaultInput('v');
            }
        });
        this.keyMap.set('z', () => {
            if (this.controlPressed) {
                const prevState = this.history.undo();
                if (prevState) {
                    this.textBuffer.data = prevState.data.map(line => line);
                    this.cursor.move(prevState.pos, this.textBuffer.data);
                    this.selection.clear();
                }
            } else {
                this.defaultInput('z');
            }
        });
        this.keyMap.set('y', () => {
            if (this.controlPressed) {
                const nextState = this.history.redo();
                if (nextState) {
                    this.textBuffer.data = nextState.data.map(line => line);
                    this.cursor.move(nextState.pos, this.textBuffer.data);
                    this.selection.clear();
                }
            } else {
                this.defaultInput('y');
            }
        });

        // 流式输入：OCR 每识别出一段就追加，光标始终停在末尾。
        // 用 insertStreaming 而不是 handleInput，避免逐字触发命令解析
        // （扫描结果里可能有 a/Ctrl 之类被当成按键）。
        ScanInput.on('scan_input', (data: string) => {
            this.handleScannedText(data);
        });
    }

    /**
     * 扫描结果流式写入。
     *
     * OCR 是渐进式返回的：同一句话会先给半句、再给整句。
     * 直接 append 会重复，所以记录上一次写入的文本并做前缀去重：
     *   已写「今天天气」→ 新给「今天天气不错」→ 只补「不错」
     * 退格或清空由用户自己按键，不在这里猜。
     */
    handleScannedText(text: string) {
        const incoming = (text || '').replace(/\r/g, '');
        if (!incoming) return;

        let addition = incoming;
        if (this.lastScanText && incoming.startsWith(this.lastScanText)) {
            // 服务端补全了更长的一段：只写增量
            addition = incoming.slice(this.lastScanText.length);
        } else if (this.lastScanText && this.lastScanText === incoming) {
            return;
        }
        this.lastScanText = incoming;
        if (!addition) return;

        // 用 defaultInput 逐字写入，复用现成的换行/光标逻辑，
        // 但只处理可见字符，避免把 \n 当成回车键。
        for (const ch of addition) {
            if (ch === '\n') {
                this.keyMap.get('Enter') && this.defaultInput('Enter');
            } else {
                this.defaultInput(ch);
            }
        }
    }

    defaultInput(key: string) {
        if (/[a-zA-Z]/.test(key)) {
            if (this.controlPressed) { return; }
            if (this.shiftPressed && this.capsLock) {
                key = key.toLowerCase();
            } else if (this.shiftPressed || this.capsLock) {
                key = key.toUpperCase();
            } else {
                key = key.toLowerCase();
            }
        } else if (this.shiftPressed) {
            key = this.shiftedChars.get(key) || key;
        }
        this.handleInput(key);
        this.controlPressed = false;
    }

    handleInput(char: string) {
        let newCursorPos: POS;
        const range = this.selection.getNormalizedRange();
        if (range) {
            newCursorPos = range.start;
            this.textBuffer.deleteText(range);
            this.cursor.move(range.start, this.textBuffer.data);
            this.selection.clear();
        }
        if (this.insertMode || char === '\n') {
            newCursorPos = this.textBuffer.insertText(this.cursor.pos, char);
        } else {
            const charLength = char.length;
            const currentLineLength = this.textBuffer.data[this.cursor.pos.row].length;
            const charsToOverwrite = Math.min(charLength, currentLineLength - this.cursor.pos.col);
            if (charsToOverwrite > 0) {
                this.textBuffer.deleteText({
                    start: this.cursor.pos,
                    end: {
                        row: this.cursor.pos.row,
                        col: this.cursor.pos.col + charsToOverwrite
                    }
                });
            }
            newCursorPos = this.textBuffer.insertText(this.cursor.pos, char);
        }
        this.cursor.move(newCursorPos, this.textBuffer.data);
        this.history.saveState(this.textBuffer.data, this.cursor.pos);
        this.ensureCursorVisible();
        this.shiftPressed = false;
    }

    pressKey(key: string) {
        const handler = this.keyMap.get(key);
        if (handler) {
            handler();
        } else if (key.length === 1) {
            this.defaultInput(key);
        }
        if (key.length === 1) { this.controlPressed = false; }
    }

    clearInput() {
        this.textBuffer.data = [''];
        this.cursor.move({ row: 0, col: 0 }, this.textBuffer.data);
        this.selection.clear();
        this.history.saveState(this.textBuffer.data, this.cursor.pos);
        this.ensureCursorVisible();
    }

    ensureCursorVisible() {
        const cursorRow = this.cursor.pos.row;

        if (cursorRow < this.scrollOffset) {
            this.scrollOffset = cursorRow;
        }
        if (cursorRow >= this.scrollOffset + this.maxLines) {
            this.scrollOffset = cursorRow - this.maxLines + 1;
        }

        const currentLine = this.textBuffer.data[cursorRow];
        const cursorPixelX = this.cursor.preferredPixelX;
        const maxVisibleWidth = this.maxColumns * 8;

        const scrollPixelX = getPositionWidth(currentLine, this.horizontalScrollOffset);

        if (cursorPixelX < scrollPixelX) {
            this.horizontalScrollOffset = findCharPositionByWidth(currentLine, cursorPixelX);
        }
        else if (cursorPixelX >= scrollPixelX + maxVisibleWidth) {
            const targetPixelX = cursorPixelX - maxVisibleWidth + 16;
            this.horizontalScrollOffset = findCharPositionByWidth(currentLine, Math.max(0, targetPixelX));
        }
    }

    getVisibleLines() {
        const visibleLines = [];
        const startRow = this.scrollOffset;
        const endRow = Math.min(startRow + this.maxLines, this.textBuffer.data.length);

        for (let logicalRow = startRow; logicalRow < endRow; logicalRow++) {
            const line = this.textBuffer.data[logicalRow];
            const displayRow = logicalRow - startRow;

            visibleLines.push({
                logicalRow,
                displayRow,
                startCharIndex: this.horizontalScrollOffset,
                endCharIndex: this.horizontalScrollOffset + this.maxColumns,
                line: line
            });
        }

        return visibleLines;
    }

    getShiftedChar(key: string) { return this.shiftedChars.get(key) || key; }
}
