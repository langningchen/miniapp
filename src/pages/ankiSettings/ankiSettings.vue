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
        <scroller class="container" scroll-direction="vertical" :show-scrollbar="true">
            <div class="section">
                <text class="section-title">学习</text>
                <div class="row">
                    <text class="row-label">计时上限</text>
                    <text class="row-value" @click="editTimerMax">{{ timerMaxText }}</text>
                </div>
            </div>
            <div class="section">
                <text class="section-title">同步</text>
                <div class="row">
                    <text class="row-label">服务器</text>
                    <text class="row-value" @click="editSyncUrl">{{ syncUrl || '点击设置' }}</text>
                </div>
                <div class="row">
                    <text class="row-label">账号</text>
                    <text class="row-value" @click="editEmail">{{ email || '点击设置' }}</text>
                </div>
                <div class="row">
                    <text class="row-label">密码</text>
                    <text class="row-value" @click="editPassword">{{ passwordText }}</text>
                </div>
                <div class="row">
                    <text class="row-label">状态</text>
                    <text :class="'row-value ' + (loggedIn ? 'is-ok' : 'is-warn')">{{ loggedIn ? '已登录' : '未登录' }}</text>
                </div>
                <div class="btn-row">
                    <text :class="'btn btn-primary' + (loggingIn || downloading ? ' btn-off' : '')" @click="login">登录</text>
                    <text :class="'btn btn-warning' + (loggingIn || downloading ? ' btn-off' : '')" @click="forceDownload">强制下载</text>
                </div>
            </div>

        </scroller>
        <Loading />
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('ankiSettings.less');
</style>

<script>
import ankiSettings from './ankiSettings';
import Loading from '../../components/Loading.vue';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...ankiSettings,
    components: {
        Loading,
        ToastMessage,
    }
};
</script>
