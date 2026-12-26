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

import { openSoftKeyboard } from '../utils/softKeyboardUtils';

// 设置页里每个可编辑字段都是同一套流程：取当前值 -> 弹键盘 -> 校验 -> 写回 -> 刷新。
// 这里把它收敛成声明式描述，页面只声明“字段怎么读、怎么写、怎么校验”。
export type FieldSpec<T> = {
    /** 字段在页面 data 里的键名 */
    key: keyof T & string;
    /** 送进键盘的文本 */
    format: (value: T[keyof T]) => string;
    /** 键盘返回的文本如何写回字段 */
    parse: (text: string) => T[keyof T];
    /** 可选校验，返回提示文案表示不合法 */
    validate?: (text: string) => string | undefined;
    /** 纯数字输入，使用数字键盘 */
    numeric?: boolean;
};

export type NumericConstraints = {
    min?: number;
    max?: number;
    integer?: boolean;
    label: string;
};

export function numberField<T>(key: keyof T & string, constraints: NumericConstraints): FieldSpec<T> {
    return {
        key,
        numeric: true,
        format: (value) => String(value),
        parse: (text) => Number(text) as T[keyof T],
        validate: (text) => {
            const parsed = constraints.integer ? parseInt(text, 10) : parseFloat(text);
            if (isNaN(parsed)) return '请输入有效的数字';
            if (constraints.integer && !/^-?\d+$/.test(text.trim())) return '请输入整数';
            if (constraints.min !== undefined && parsed < constraints.min)
                return `${constraints.label}不能小于 ${constraints.min}`;
            if (constraints.max !== undefined && parsed > constraints.max)
                return `${constraints.label}不能大于 ${constraints.max}`;
            return undefined;
        },
    };
}

export function textField<T>(
    key: keyof T & string,
    transform?: (text: string) => string
): FieldSpec<T> {
    return {
        key,
        format: (value) => String(value ?? ''),
        parse: (text) => (transform ? transform(text) : text) as T[keyof T],
    };
}

/**
 * 组件侧执行入口：所有设置页的字段编辑都走这里。
 */
export function editField<T extends Record<string, any>>(
    component: Record<string, any> & { $forceUpdate: () => void },
    spec: FieldSpec<T>
) {
    const current = component[spec.key] as T[keyof T];
    openSoftKeyboard(
        () => spec.format(current),
        (text) => {
            component[spec.key] = spec.parse(text);
            component.$forceUpdate();
        },
        spec.validate,
        { numeric: !!spec.numeric }
    );
}
