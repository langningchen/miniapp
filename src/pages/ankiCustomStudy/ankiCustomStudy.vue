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
        <div class="container cs-page">
            <div class="topbar">
                <text class="title">自定义学习</text>
                <text class="deck">{{ deckName }}</text>
                <text class="close-btn" @click="goBack">返</text>
            </div>
            <scroller class="body" scroll-direction="vertical" :show-scrollbar="true">
                <div v-if="loaded && deckId" class="content">
                    <div class="options">
                        <text v-for="opt in options" :key="opt.key" :class="'opt-btn' + (selected === opt.key ? ' opt-on' : '')" :style="{ width: optBtnWidth + 'px' }" @click="selectOption(opt.key)">{{ opt.label }}</text>
                    </div>
                    <div class="panel">
                        <template v-if="selected === 'newLimit'">
                            <div class="panel-row">
                                <text class="panel-label">今日新卡上限增加</text>
                                <text class="value-box" @click="editNumber('newDelta', 1, 10000)">{{ newDelta }}</text>
                                <text class="panel-unit">张</text>
                            </div>
                        </template>
                        <template v-else-if="selected === 'reviewLimit'">
                            <div class="panel-row">
                                <text class="panel-label">今日复习上限增加</text>
                                <text class="value-box" @click="editNumber('reviewDelta', 1, 10000)">{{ reviewDelta }}</text>
                                <text class="panel-unit">张</text>
                            </div>
                        </template>
                        <template v-else-if="selected === 'forgot'">
                            <div class="panel-row">
                                <text class="panel-label">复习最近</text>
                                <text class="value-box" @click="editNumber('forgotDays', 1, 365)">{{ forgotDays }}</text>
                                <text class="panel-unit">天内忘记的卡片</text>
                            </div>
                        </template>
                        <template v-else-if="selected === 'ahead'">
                            <div class="panel-row">
                                <text class="panel-label">提前复习</text>
                                <text class="value-box" @click="editNumber('aheadDays', 1, 365)">{{ aheadDays }}</text>
                                <text class="panel-unit">天内到期的卡片</text>
                            </div>
                        </template>
                        <template v-else-if="selected === 'preview'">
                            <div class="panel-row">
                                <text class="panel-label">预览最近</text>
                                <text class="value-box" @click="editNumber('previewDays', 1, 365)">{{ previewDays }}</text>
                                <text class="panel-unit">天内添加的新卡</text>
                            </div>
                        </template>
                        <template v-else-if="selected === 'cram'">
                            <div class="state-row">
                                <text v-for="st in cramStates" :key="st.key" :class="'state-btn' + (cramState === st.key ? ' state-on' : '')" @click="setCramState(st.key)">{{ st.label }}</text>
                            </div>
                            <div class="panel-row">
                                <text class="panel-label">标签(可选)</text>
                                <text class="value-box value-wide" :style="{ width: valueWideWidth + 'px' }" @click="editTag">{{ cramTag || '无' }}</text>
                            </div>
                            <div class="panel-row">
                                <text class="panel-label">数量</text>
                                <text class="value-box" @click="editNumber('cramLimit', 1, 100000)">{{ cramLimit }}</text>
                                <text class="panel-unit">张</text>
                            </div>
                        </template>
                        <div class="panel-actions">
                            <text :class="'btn-start' + (busy ? ' btn-disabled' : '')" @click="submit">开始</text>
                            <text class="btn-cancel" @click="goBack">取消</text>
                        </div>
                    </div>
                </div>
                <div v-else class="empty">
                    <text class="empty-text">没有找到牌组</text>
                </div>
            </scroller>
        </div>
        <ToastMessage />
    </div>
</template>

<style lang="less" scoped>
@import url('ankiCustomStudy.less');
</style>

<script>
import ankiCustomStudy from './ankiCustomStudy';
import ToastMessage from '../../components/ToastMessage.vue';
export default {
    ...ankiCustomStudy,
    components: {
        ToastMessage,
    }
};
</script>
