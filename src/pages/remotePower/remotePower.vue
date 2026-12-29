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
        <div class="rp-page">
            <div class="rp-head" :style="{ width: contentWidth + 'px' }">
                <text class="rp-title">远程开关机</text>
                <div class="rp-head-right">
                    <text v-if="authText" class="rp-auth" :style="{ color: authColor }">{{ authText }}</text>
                    <text class="rp-refresh" @click="onRefresh">刷新</text>
                </div>
            </div>
            <text v-if="lastError" class="rp-message rp-message-error" :style="{ width: contentWidth + 'px' }">{{ lastError }}</text>
            <scroller class="rp-list" :style="{ width: contentWidth + 'px', height: listHeight + 'px' }" scroll-direction="vertical" :show-scrollbar="true">
                <div>
                    <div v-for="device in devices" :key="device.slug" class="rp-row" :style="{ width: contentWidth + 'px' }">
                        <div class="rp-info">
                            <text class="rp-name">{{ device.name }}</text>
                            <text class="rp-status" :style="{ color: statusColor(device) }">{{ device.statusText }}</text>
                        </div>
                        <div class="rp-btns">
                            <text :class="wakeBtnClass(device)" @click="onWake(device)">{{ wakeLabel(device) }}</text>
                            <text :class="shutdownBtnClass(device)" @click="onShutdown(device)">关机</text>
                        </div>
                    </div>
                </div>
            </scroller>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('remotePower.less');
</style>

<script>
import remotePower from './remotePower';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...remotePower,
    components: {
        ToastMessage,
    },
};
</script>
