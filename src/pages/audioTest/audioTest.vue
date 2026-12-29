<!--
    Copyright (C) 2025 Langning Chen

    This file is part of miniapp.

    miniapp is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    miniapp is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with miniapp.  If not, see <https://www.gnu.org/licenses/>.
-->

<template>
    <div>
        <div class="memo-page">
            <div class="memo-head" :style="{ width: contentWidth + 'px' }">
                <text class="memo-title">语音备忘录</text>
                <text class="memo-state" :style="{ color: stateColor }">{{ stateText }}</text>
            </div>
            <div class="memo-actions" :style="{ width: contentWidth + 'px' }">
                <div class="memo-record-btn"
                    :class="{ 'memo-record-btn-active': recording && !cancelArmed, 'memo-record-btn-cancel': recording && cancelArmed, 'memo-record-btn-disabled': uploading }"
                    :style="{ width: recordBtnWidth + 'px' }"
                    @touchstart="onRecordStart" @touchmove="onRecordMove" @touchend="onRecordEnd" @touchcancel="onRecordCancel">
                    <text class="memo-btn-text">{{ recordLabel }}</text>
                </div>
            </div>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('audioTest.less');
</style>

<script>
import audioTest from './audioTest';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...audioTest,
    components: {
        ToastMessage,
    },
};
</script>
