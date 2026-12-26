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
                <text class="section-title">接口</text>

                <div class="row">
                    <text class="row-label">协议</text>
                    <text class="row-value row-flex" @click="toggleProtocol">{{ protocolLabel() }}</text>
                </div>

                <div class="row">
                    <text class="row-label">密钥</text>
                    <text class="row-value row-flex" @click="edit('apiKey')">{{ maskedApiKey || '未设置' }}</text>
                </div>

                <div class="row">
                    <text class="row-label">地址</text>
                    <text class="row-value row-flex" @click="edit('baseUrl')">{{ baseUrl || '未设置' }}</text>
                </div>

                <div class="row">
                    <text class="row-label">余额</text>
                    <text :class="'row-value row-flex ' + (balanceUnavailable ? 'is-warn' : 'is-ok')">{{
                        balanceUnavailable ? '不可用' : `¥${userBalance.toFixed(2)}`
                    }}</text>
                    <text class="mini" @click="refreshBalance">刷</text>
                </div>
            </div>

            <div class="section">
                <text class="section-title">模型参数</text>

                <div class="row">
                    <text class="row-label">模型</text>
                    <text class="row-value row-flex">{{ modelName || '未选择' }}</text>
                    <text class="mini" @click="refreshModels">刷</text>
                </div>

                <div class="models">
                    <text v-for="model in availableModels" :key="model" @click="selectModel(model)"
                        :class="'tag' + (modelName === model ? ' tag-on' : '')">{{ model }}</text>
                    <text v-if="availableModels.length === 0" class="hint">暂无模型</text>
                </div>

                <div class="row">
                    <text class="row-label">温度</text>
                    <text class="row-value row-flex" @click="edit('temperature')">{{
                        displayOptional(temperature, 1) }}</text>
                </div>

                <div class="row">
                    <text class="row-label">TopP</text>
                    <text class="row-value row-flex" @click="edit('topP')">{{
                        displayOptional(topP, 2) }}</text>
                </div>

                <div class="row">
                    <text class="row-label">长度</text>
                    <text class="row-value row-flex" @click="edit('maxTokens')">{{
                        displayOptional(maxTokens, 0) }}</text>
                </div>

                <div class="row">
                    <text class="row-label">思考</text>
                    <text class="row-value row-flex" @click="cycleEffort">{{ effortLabel() }}</text>
                </div>

                <div class="row">
                    <text class="row-label">联网</text>
                    <text :class="'row-value row-flex ' + (webSearchEnabled ? 'is-ok' : 'is-off')">{{
                        webSearchEnabled ? '开' : '关' }}</text>
                    <text :class="'mini ' + (webSearchEnabled ? 'mini-danger' : 'mini-ok')"
                        @click="toggleWebSearch">{{ webSearchEnabled ? '关' : '开' }}</text>
                </div>

                <div class="row">
                    <text class="row-label">时间</text>
                    <text :class="'row-value row-flex ' + (injectTime ? 'is-ok' : 'is-off')">{{
                        injectTime ? '注入' : '不注入' }}</text>
                    <text :class="'mini ' + (injectTime ? 'mini-danger' : 'mini-ok')"
                        @click="toggleInjectTime">{{ injectTime ? '关' : '开' }}</text>
                </div>

                <div class="row">
                    <text class="row-label">追问</text>
                    <text :class="'row-value row-flex ' + (askUserEnabled ? 'is-ok' : 'is-off')">{{
                        askUserEnabled ? '开' : '关' }}</text>
                    <text :class="'mini ' + (askUserEnabled ? 'mini-danger' : 'mini-ok')"
                        @click="toggleAskUser">{{ askUserEnabled ? '关' : '开' }}</text>
                </div>

                <text class="hint">温度 0~2 · TopP 0~1 · 长度 1~393216 · 留空用官方默认</text>
                <text class="hint">Messages 可实时显示检索过程，Chat 兼容性更好</text>
            </div>

            <div class="section">
                <text class="section-title">系统提示词</text>

                <text class="prompt" @click="edit('systemPrompt')">{{ systemPrompt || '点击设置' }}</text>
            </div>

            <div class="btn-area">
                <text @click="saveSettings" class="btn btn-primary">保存</text>
            </div>
        </scroller>
        <Loading />
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('aiSettings.less');
</style>

<script>
import aiSettings from './aiSettings';
import Loading from '../../components/Loading.vue';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...aiSettings,
    components: {
        Loading,
        ToastMessage
    }
};
</script>
