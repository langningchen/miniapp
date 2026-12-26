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

import { defineComponent } from 'vue';
import { getViewportSize } from '../utils/viewport';
// QuickJS 环境没有 require，图片必须在构建期静态导入
import loading01 from '../../images/loading/01.png';
import loading02 from '../../images/loading/02.png';
import loading03 from '../../images/loading/03.png';
import loading04 from '../../images/loading/04.png';
import loading05 from '../../images/loading/05.png';
import loading06 from '../../images/loading/06.png';
import loading07 from '../../images/loading/07.png';
import loading08 from '../../images/loading/08.png';
import loading09 from '../../images/loading/09.png';
import loading10 from '../../images/loading/10.png';
import loading11 from '../../images/loading/11.png';
import loading12 from '../../images/loading/12.png';
import loading13 from '../../images/loading/13.png';
import loading14 from '../../images/loading/14.png';
import loading15 from '../../images/loading/15.png';
import loading16 from '../../images/loading/16.png';
import loading17 from '../../images/loading/17.png';
import loading18 from '../../images/loading/18.png';
import loading19 from '../../images/loading/19.png';
import loading20 from '../../images/loading/20.png';
import loading21 from '../../images/loading/21.png';
import loading22 from '../../images/loading/22.png';
import loading23 from '../../images/loading/23.png';
import loading24 from '../../images/loading/24.png';
import loading25 from '../../images/loading/25.png';
import loading26 from '../../images/loading/26.png';
import loading27 from '../../images/loading/27.png';

// 每个页面都有自己的 <Loading />。以前只保存一个全局实例，进入过设置页/
// 历史页/键盘页后，该全局引用会被替换成别的页面（或已销毁页面）的实例，
// 回到首页再同步时 showLoading() 就作用不到当前页面，转圈不再出现。
// 这里改成登记所有已挂载的实例，show/hide 时统一更新，页面缓存也不受影响。
const loadingInstances: any[] = [];

function removeLoadingInstance(instance: any) {
    const index = loadingInstances.indexOf(instance);
    if (index >= 0) loadingInstances.splice(index, 1);
}

export function showLoading() {
    for (let i = 0; i < loadingInstances.length; i++) {
        loadingInstances[i].show();
    }
}

export function hideLoading() {
    for (let i = 0; i < loadingInstances.length; i++) {
        loadingInstances[i].hide();
    }
}

const Loading = defineComponent({
    data() {
        return {
            isVisible: false,
            // 播放帧序列，交给 image-frame 自己轮播
            frames: [
                loading01,
                loading02,
                loading03,
                loading04,
                loading05,
                loading06,
                loading07,
                loading08,
                loading09,
                loading10,
                loading11,
                loading12,
                loading13,
                loading14,
                loading15,
                loading16,
                loading17,
                loading18,
                loading19,
                loading20,
                loading21,
                loading22,
                loading23,
                loading24,
                loading25,
                loading26,
                loading27,
            ],
        };
    },

    computed: {
        loadingStyle(): Record<string, string> {
            const size = getViewportSize();
            return { width: size.width + 'px', height: size.height + 'px' };
        },
        loadingImageStyle(): Record<string, string> {
            const size = getViewportSize();
            return {
                left: Math.round((size.width - 50) / 2) + 'px',
                top: Math.round((size.height - 50) / 2) + 'px',
            };
        },
    },

    mounted() {
        if (loadingInstances.indexOf(this) < 0) loadingInstances.push(this);
    },

    destroyed() { removeLoadingInstance(this); },
    unmounted() { removeLoadingInstance(this); },

    methods: {
        show() { this.isVisible = true; },
        hide() { this.isVisible = false; },
    }
});

export default Loading;
