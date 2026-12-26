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
import { Anki } from 'langningchen';
import { showError, showSuccess } from '../../components/ToastMessage';
import { hideLoading, showLoading } from '../../components/Loading';
import { openSoftKeyboard } from '../../utils/softKeyboardUtils';
import { ankiErrorText } from '../../utils/ankiUtils';


export type ankiSettingsOptions = {};

// Anki 官方默认同步服务器（与 anki 后端 SyncAuth.endpoint 为空时的默认值一致）。
// 服务器一栏留空即使用这个默认值，不再要求用户手填。
const DEFAULT_ANKI_SYNC_URL = 'https://sync.ankiweb.net/';

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<ankiSettingsOptions>,
            syncUrl: '',
            email: '',
            password: '',
            retention: 0.9,
            newSteps: '',
            relearnSteps: '',
            timerMaxSeconds: 60,
            loggedIn: false,
            loggingIn: false,
            downloading: false,
            loaded: false,
        };
    },

    computed: {
        retentionText(): string {
            return Math.round(this.retention * 100) + '%';
        },
        passwordText(): string {
            return this.password ? '已设置' : '未设置';
        },
        timerMaxText(): string {
            const seconds = this.timerMaxSeconds;
            if (!Number.isFinite(seconds) || seconds <= 0) return '不限';
            if (seconds % 60 === 0) return Math.floor(seconds / 60) + ' 分钟';
            return seconds + ' 秒';
        },
    },

    mounted() {
        this.loadSettings();
    },

    methods: {
        loadSettings() {
            try {
                const settings = Anki.getSyncSettings();
                if (settings) {
                    this.syncUrl = String(settings.url || '').trim() || DEFAULT_ANKI_SYNC_URL;
                    this.email = settings.email || '';
                    this.password = settings.password || '';
                } else {
                    this.syncUrl = DEFAULT_ANKI_SYNC_URL;
                }
            } catch (e) {
                showError(ankiErrorText(e, '读取同步设置失败'));
            }
            try {
                this.loggedIn = Anki.isLoggedIn();
            } catch (e) {
                this.loggedIn = false;
            }
            try {
                const r = Number(Anki.getDesiredRetention());
                if (Number.isFinite(r) && r > 0) this.retention = r;
            } catch (e) {
                showError(ankiErrorText(e, '读取保留率失败'));
            }
            try {
                this.newSteps = String(Anki.getNewSteps() || '');
            } catch (e) {
                showError(ankiErrorText(e, '读取新卡步长失败'));
            }
            try {
                this.relearnSteps = String(Anki.getRelearnSteps() || '');
            } catch (e) {
                showError(ankiErrorText(e, '读取重学步长失败'));
            }
            try {
                const maxSeconds = Number(Anki.getTimerMaxSeconds());
                this.timerMaxSeconds = Number.isFinite(maxSeconds) && maxSeconds >= 0 ? Math.floor(maxSeconds) : 60;
            } catch (e) {
                this.timerMaxSeconds = 60;
            }
            this.loaded = true;
            this.$forceUpdate();
        },

        editSyncUrl() {
            openSoftKeyboard(
                () => this.syncUrl,
                (value: string) => {
                    this.syncUrl = String(value || '').trim() || DEFAULT_ANKI_SYNC_URL;
                    this.$forceUpdate();
                }
            );
        },

        editEmail() {
            openSoftKeyboard(
                () => this.email,
                (value: string) => {
                    this.email = value;
                    this.$forceUpdate();
                }
            );
        },

        editPassword() {
            openSoftKeyboard(
                () => this.password,
                (value: string) => {
                    this.password = value;
                    this.$forceUpdate();
                }
            );
        },

        editNewSteps() {
            openSoftKeyboard(
                () => this.newSteps,
                (value: string) => {
                    this.newSteps = value;
                    this.$forceUpdate();
                }
            );
        },

        editRelearnSteps() {
            openSoftKeyboard(
                () => this.relearnSteps,
                (value: string) => {
                    this.relearnSteps = value;
                    this.$forceUpdate();
                }
            );
        },

        async login() {
            if (this.loggingIn || this.downloading) return;
            const url = String(this.syncUrl || '').trim() || DEFAULT_ANKI_SYNC_URL;
            if (!url || !this.email || !this.password) {
                showError('请填写完整的服务器信息');
                return;
            }
            this.loggingIn = true;
            showLoading();
            let ok = false;
            try {
                await Anki.syncLogin(url, this.email, this.password);
                ok = true;
            } catch (e) {
                showError(ankiErrorText(e, '登录失败'));
            } finally {
                this.loggingIn = false;
                hideLoading();
                this.$forceUpdate();
            }
            if (ok) {
                showSuccess('登录成功');
                this.$page.finish();
            }
        },

        async forceDownload() {
            if (this.loggingIn || this.downloading) return;
            this.downloading = true;
            showLoading();
            try {
                await Anki.syncForceDownload();
                showSuccess('强制下载完成');
            } catch (e) {
                showError(ankiErrorText(e, '强制下载失败'));
            } finally {
                this.downloading = false;
                hideLoading();
                this.$forceUpdate();
            }
        },

        decreaseRetention() {
            const next = Math.round((this.retention - 0.05) * 100) / 100;
            this.retention = Math.max(0.70, next);
            this.$forceUpdate();
        },

        increaseRetention() {
            const next = Math.round((this.retention + 0.05) * 100) / 100;
            this.retention = Math.min(0.99, next);
            this.$forceUpdate();
        },

        saveRetention() {
            try {
                Anki.setDesiredRetention(this.retention);
                showSuccess('保留率已保存');
            } catch (e) {
                showError(ankiErrorText(e, '保存保留率失败'));
            }
        },

        saveSteps() {
            try {
                Anki.setNewSteps(this.newSteps);
                Anki.setRelearnSteps(this.relearnSteps);
                showSuccess('步长已保存');
            } catch (e) {
                showError(ankiErrorText(e, '保存步长失败'));
            }
        },

        editTimerMax() {
            openSoftKeyboard(
                () => String(this.timerMaxSeconds),
                (value: string) => {
                    const n = Number(value.trim());
                    try {
                        const saved = Anki.setTimerMaxSeconds(n);
                        this.timerMaxSeconds = typeof saved === 'number' ? saved : n;
                        showSuccess('计时上限已保存');
                    } catch (e) {
                        showError(ankiErrorText(e, '保存计时上限失败'));
                    }
                    this.$forceUpdate();
                },
                (value: string) => {
                    const text = value.trim();
                    if (!/^\d+$/.test(text)) return '请输入整数秒数';
                    const n = Number(text);
                    if (!Number.isFinite(n) || n < 0 || n > 3600) return '请输入 0 到 3600 秒（0 为不限）';
                    return undefined;
                },
                { numeric: true }
            );
        },

        goBack() {
            this.$page.finish();
        },
    },
});
