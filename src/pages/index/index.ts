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
import { Anki, Brightness } from 'langningchen';

export type indexOptions = {};

const index = defineComponent({
    data() {
        return {
            $page: {} as FalconPage<indexOptions>,
        };
    },

    methods: {
        openAi() {
            $falcon.navTo("ai", {});
        },

        // Anki 背诵：先进牌组列表，由用户选牌组再进入背诵。
        openAnki() {
            $falcon.navTo("anki", {});
        },

        openDrawBoard() {
            $falcon.navTo("drawBoard", {});
        },

        openMarquee() {
            $falcon.navTo("marquee", {});
        },

        openExtremeDim() {
            $falcon.navTo("extremeDim", {});
        },

        openAudioTest() {
            $falcon.navTo("audioTest", {});
        },

        openRemotePower() {
            $falcon.navTo("remotePower", {});
        }
    },

    mounted() {
        // 应用重新打开时恢复已开启的极暗模式（系统重启可能把背光改回普通值）。
        try {
            const raw = Anki.storageGet('extremeDim');
            if (!raw) return;
            const stored = JSON.parse(raw) || {};
            if (stored.enabled === true) {
                const value = Number(stored.value);
                if (Number.isFinite(value) && value >= 1) {
                    Brightness.holdBrightness(Math.round(value));
                }
            }
        } catch (e) {
            // 忽略恢复失败，不影响首页使用
        }
    }
});

export default index;
