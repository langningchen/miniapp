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

import { showWarning } from '../components/ToastMessage';

export type SoftKeyboardOpenOptions = {
    /** 仅数字键盘：大号数字键 + 退格/清空/小数点/确定，不显示字母和中文候选 */
    numeric?: boolean;
};

// 平台桥接会把传给 navTo 的参数值转成字符串；如果调用方不小心传了对象/undefined，
// 对象会被 String() 成 "[object Object]" 显示在键盘里。这里统一做一次安全转换。
function normalizeKeyboardText(value: any): string {
    if (typeof value === 'string') return value === '[object Object]' ? '' : value;
    if (typeof value === 'number' || typeof value === 'boolean') return String(value);
    return '';
}

export function openSoftKeyboard(
    get: () => string,
    set: (value: string) => void,
    validate?: (value: string) => string | undefined,
    options?: SoftKeyboardOpenOptions
) {
    // 兼容把选项对象放在第三个参数的历史写法。
    if (validate && typeof validate !== 'function') {
        options = validate as any;
        validate = undefined;
    }
    let currentValue = '';
    try {
        currentValue = normalizeKeyboardText(get());
    } catch (e) {
        currentValue = '';
    }
    $falcon.navTo('softKeyboard', { data: currentValue, numeric: !!(options && options.numeric) });

    const handler = (e: any) => {
        const raw = e && typeof e === 'object' && 'data' in e ? e.data : e;
        const newValue = normalizeKeyboardText(raw);

        if (validate) {
            const validationError = validate(newValue);
            if (validationError) {
                showWarning(validationError);
                $falcon.off('softKeyboard', handler);
                return;
            }
        }

        set(newValue);
        $falcon.off('softKeyboard', handler);
    };

    $falcon.on<string>('softKeyboard', handler);
}
