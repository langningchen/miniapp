// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.

// 字数统计：纯函数，不依赖原生层，方便主机上直接跑单测。
// 口径与界面一致：按 Unicode 码点计数，中文一字算一个，不按字节。

export interface TextStats {
    // 字符总数（含空格与换行）。
    chars: number;
    // 去掉空白后的字符数。中文语境下“字数”通常指这个。
    charsNoWhitespace: number;
    // 汉字个数。
    cjk: number;
    // 英文单词个数（纯数字不算单词）。
    latinWords: number;
    // 数字字符个数。
    digits: number;
    lines: number;
    paragraphs: number;
}

const WHITESPACE = /[\s\u3000]/;
const CJK = /[\u3400-\u4DBF\u4E00-\u9FFF\uF900-\uFAFF]/;
const DIGIT = /[0-9]/;
const LATIN_WORD = /[A-Za-z][A-Za-z0-9]*(?:['’\-][A-Za-z0-9]+)*/g;

export function countText(raw: string): TextStats {
    const text = raw || '';
    // Array.from 按码点拆分：emoji 等代理对不会被算成两个字。
    const characters = Array.from(text);

    let charsNoWhitespace = 0;
    let cjk = 0;
    let digits = 0;
    for (const character of characters) {
        if (!WHITESPACE.test(character)) charsNoWhitespace++;
        if (CJK.test(character)) cjk++;
        if (DIGIT.test(character)) digits++;
    }

    const latinWords = (text.match(LATIN_WORD) || []).length;
    const lines = text.length === 0 ? 0 : text.split('\n').length;
    const trimmed = text.trim();
    const paragraphs = trimmed.length === 0
        ? 0
        : trimmed.split(/\n\s*\n/).filter((part) => part.trim().length > 0).length;

    return {
        chars: characters.length,
        charsNoWhitespace,
        cjk,
        latinWords,
        digits,
        lines,
        paragraphs,
    };
}

/** 给模型看的一行摘要，数字与 JSON 字段完全一致。 */
export function summarizeTextStats(stats: TextStats): string {
    return `共 ${stats.chars} 字（不含空白 ${stats.charsNoWhitespace}），`
        + `其中汉字 ${stats.cjk} 个、英文单词 ${stats.latinWords} 个、数字 ${stats.digits} 个；`
        + `${stats.lines} 行、${stats.paragraphs} 段。`;
}

export interface LengthCheck {
    maxChars?: number;
    fitsMax?: boolean;
    overBy?: number;
    minChars?: number;
    fitsMin?: boolean;
    shortBy?: number;
}

/**
 * 字数上限/下限核对。按 charsNoWhitespace 计算：
 * 中文写作里空格和换行不算字，标点算。
 */
export function checkLength(stats: TextStats, maxChars: number | null, minChars: number | null): LengthCheck {
    const result: LengthCheck = {};
    if (maxChars !== null) {
        result.maxChars = maxChars;
        result.fitsMax = stats.charsNoWhitespace <= maxChars;
        result.overBy = Math.max(0, stats.charsNoWhitespace - maxChars);
    }
    if (minChars !== null) {
        result.minChars = minChars;
        result.fitsMin = stats.charsNoWhitespace >= minChars;
        result.shortBy = Math.max(0, minChars - stats.charsNoWhitespace);
    }
    return result;
}
