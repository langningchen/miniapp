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
import { AudioTest } from 'langningchen';
import { AudioTestState } from '../../@types/langningchen';
import { showError } from '../../components/ToastMessage';
import { getViewportWidth } from '../../utils/viewport';

export type audioTestOptions = {};

// 按住按钮上滑超过该距离（按钮局部 pageY）进入取消发送状态。
const SWIPE_CANCEL_THRESHOLD = 30;

function firstTouch(e: any, preferChanged: boolean): any {
    if (!e) return null;
    if (preferChanged && e.changedTouches && e.changedTouches.length) return e.changedTouches[0];
    if (e.touches && e.touches.length) return e.touches[0];
    if (e.changedTouches && e.changedTouches.length) return e.changedTouches[0];
    return null;
}

function touchY(t: any): number | null {
    if (!t) return null;
    let raw: any = null;
    if (t.pageY != null) raw = t.pageY;
    else if (t.clientY != null) raw = t.clientY;
    else if (t.y != null) raw = t.y;
    else if (t.screenY != null) raw = t.screenY;
    if (raw == null) return null;
    const value = Number(raw);
    return Number.isFinite(value) ? value : null;
}

function errorText(e: any, fallback: string): string {
    if (e && typeof e === 'object' && e.message) return String(e.message);
    if (typeof e === 'string' && e) return e;
    return fallback;
}

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<audioTestOptions>,
            recording: false,
            cancelArmed: false,
            uploading: false,
            uploadState: 'idle' as 'idle' | 'uploading' | 'sent' | 'failed',
            errorText: '',
            touchStartY: -1,
            pollTimer: null as ReturnType<typeof setInterval> | null,
            pageDestroyed: false,
        };
    },

    computed: {
        contentWidth(): number {
            return Math.max(320, getViewportWidth() - 24);
        },
        recordBtnWidth(): number {
            return Math.max(260, Math.min(460, Math.round(this.contentWidth * 0.8)));
        },
        stateText(): string {
            if (this.recording) return this.cancelArmed ? '松开取消' : '录音中';
            if (this.uploading) return '上传中';
            if (this.uploadState === 'sent') return '已发送';
            if (this.uploadState === 'failed' || this.errorText) return '失败';
            return '未录音';
        },
        stateColor(): string {
            if (this.recording) return this.cancelArmed ? '#ffc107' : '#ff5252';
            if (this.uploading) return '#ffc107';
            if (this.uploadState === 'sent') return '#4caf50';
            if (this.uploadState === 'failed' || this.errorText) return '#ff6b6b';
            return '#888888';
        },
        recordLabel(): string {
            if (this.uploading) return '上传中';
            if (this.recording) return this.cancelArmed ? '松开取消' : '松开发送';
            return '按住说话';
        },
    },

    mounted() {
        this.pageDestroyed = false;
        if (this.$page && typeof this.$page.on === 'function') {
            this.$page.on('show', this.refreshState);
        }
        this.refreshState();
    },

    destroyed() {
        this.pageDestroyed = true;
        this.cancelArmed = false;
        this.touchStartY = -1;
        this.stopPolling();
        if (this.$page && typeof this.$page.off === 'function') {
            this.$page.off('show', this.refreshState);
        }
        try {
            if (this.recording) AudioTest.stopRecord();
        } catch (e) {
            // 页面退出时的清理失败无需提示
        }
    },

    methods: {
        applyState(state: AudioTestState, notify: boolean = false) {
            if (!state) return;
            this.recording = !!state.recording;
            const err = state.error ? String(state.error) : '';
            this.errorText = err;
            if (notify && err) showError(err);
            if (!this.recording) {
                this.cancelArmed = false;
                this.touchStartY = -1;
            }
            this.$forceUpdate();
            if (this.recording) {
                this.ensurePolling();
            } else {
                this.stopPolling();
            }
        },

        ensurePolling() {
            if (this.pollTimer !== null) return;
            this.pollTimer = setInterval(() => {
                try {
                    this.applyState(AudioTest.getState(), true);
                } catch (e) {
                    this.stopPolling();
                }
            }, 200);
        },

        stopPolling() {
            if (this.pollTimer !== null) {
                clearInterval(this.pollTimer);
                this.pollTimer = null;
            }
        },

        refreshState() {
            try {
                this.applyState(AudioTest.getState(), false);
            } catch (e) {
                this.errorText = errorText(e, '读取失败');
                this.$forceUpdate();
            }
        },

        updateSwipeCancel(e: any, preferChanged: boolean) {
            if (!this.recording || this.touchStartY < 0) return;
            const y = touchY(firstTouch(e, preferChanged));
            if (y == null) return;
            const armed = this.touchStartY - y >= SWIPE_CANCEL_THRESHOLD;
            if (armed !== this.cancelArmed) {
                this.cancelArmed = armed;
                this.$forceUpdate();
            }
        },

        onRecordStart(e: any) {
            if (this.recording || this.uploading) return;
            const y = touchY(firstTouch(e, false));
            this.touchStartY = y == null ? -1 : y;
            this.cancelArmed = false;
            this.errorText = '';
            this.uploadState = 'idle';
            try {
                const state = AudioTest.startRecord();
                this.applyState(state, false);
                if (!state.ok) {
                    showError(state.error || '录音失败');
                }
            } catch (err) {
                this.recording = false;
                this.touchStartY = -1;
                this.stopPolling();
                const text = errorText(err, '录音失败');
                this.errorText = text;
                showError(text);
                this.$forceUpdate();
            }
        },

        onRecordMove(e: any) {
            this.updateSwipeCancel(e, false);
        },

        onRecordEnd(e: any) {
            if (!this.recording) return;
            this.updateSwipeCancel(e, true);
            this.finishRecord(this.cancelArmed);
        },

        onRecordCancel() {
            if (!this.recording) return;
            this.finishRecord(true);
        },

        finishRecord(discard: boolean) {
            if (!this.recording) return;
            let state: AudioTestState | null = null;
            try {
                state = AudioTest.stopRecord();
                this.applyState(state, false);
            } catch (e) {
                this.recording = false;
                this.cancelArmed = false;
                this.touchStartY = -1;
                this.stopPolling();
                const text = errorText(e, '停止失败');
                this.errorText = text;
                showError(text);
                this.$forceUpdate();
                return;
            }
            this.cancelArmed = false;
            this.touchStartY = -1;
            if (discard) {
                this.uploadState = 'idle';
                this.errorText = '';
                this.$forceUpdate();
                return;
            }
            if (!state || !state.ok) {
                this.uploadState = 'failed';
                const msg = state && state.error ? state.error : '录音失败';
                this.errorText = msg;
                showError(msg);
                this.$forceUpdate();
                return;
            }
            this.beginUpload();
        },

        beginUpload() {
            if (this.uploading) return;
            this.uploading = true;
            this.uploadState = 'uploading';
            this.errorText = '';
            this.$forceUpdate();
            try {
                AudioTest.uploadRecording().then(() => {
                    if (this.pageDestroyed) return;
                    this.uploading = false;
                    this.uploadState = 'sent';
                    this.errorText = '';
                    this.$forceUpdate();
                }).catch((e: any) => {
                    if (this.pageDestroyed) return;
                    this.uploading = false;
                    this.uploadState = 'failed';
                    const text = errorText(e, '发送失败');
                    this.errorText = text;
                    showError(text);
                    this.$forceUpdate();
                });
            } catch (e) {
                this.uploading = false;
                this.uploadState = 'failed';
                const text = errorText(e, '发送失败');
                this.errorText = text;
                showError(text);
                this.$forceUpdate();
            }
        },
    },
});
