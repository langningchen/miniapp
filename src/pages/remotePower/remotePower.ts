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
import { Gatekeeper } from 'langningchen';
import { showError, showInfo, showSuccess, showWarning } from '../../components/ToastMessage';
import { getViewportHeight, getViewportWidth } from '../../utils/viewport';

export type remotePowerOptions = {};

type Device = {
    slug: string;
    name: string;
    online: boolean | null;
    state: string;
    statusText: string;
    waking: boolean;
    onlineSince: number;
    lastStatusAt: number;
    lastWakeAt: number;
    statusBusy: boolean;
    actionBusy: boolean;
};

function makeDevice(slug: string, name: string): Device {
    return {
        slug: slug,
        name: name,
        online: null,
        state: 'unknown',
        statusText: '查询中',
        waking: false,
        onlineSince: 0,
        lastStatusAt: 0,
        lastWakeAt: 0,
        statusBusy: false,
        actionBusy: false,
    };
}

function errorText(e: any, fallback: string): string {
    if (e && typeof e === 'object' && e.message) return String(e.message);
    if (typeof e === 'string' && e) return e;
    return fallback;
}

const STATUS_INTERVAL_MS = 3000;
const WAKING_STATUS_INTERVAL_MS = 900;
const WAKE_INTERVAL_MS = 5000;
const ONLINE_CONFIRM_MS = 10000;

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<remotePowerOptions>,
            devices: [
                makeDevice('powerhp', 'PowerHP'),
                makeDevice('dell7060', 'DELL7060'),
                makeDevice('nas', 'NAS'),
            ] as Device[],
            authPending: false,
            authOk: false,
            lastError: '',
            tickTimer: null as ReturnType<typeof setInterval> | null,
            loginPromise: null as any,
            pageDestroyed: false,
        };
    },

    computed: {
        contentWidth(): number {
            return Math.max(320, getViewportWidth() - 24);
        },
        listHeight(): number {
            return Math.max(60, getViewportHeight() - 46);
        },
        authText(): string {
            if (this.authPending) return '登录中';
            if (this.authOk) return '';
            return '未登录';
        },
        authColor(): string {
            if (this.authPending) return '#ffc107';
            return this.authOk ? '#4caf50' : '#ff6b6b';
        },
    },

    mounted() {
        this.pageDestroyed = false;
        if (this.$page && typeof this.$page.on === 'function') {
            this.$page.on('show', this.onPageShow);
        }
        this.start();
    },

    destroyed() {
        this.pageDestroyed = true;
        if (this.tickTimer !== null) {
            clearInterval(this.tickTimer);
            this.tickTimer = null;
        }
        for (let i = 0; i < this.devices.length; ++i) {
            this.devices[i].waking = false;
        }
        if (this.$page && typeof this.$page.off === 'function') {
            this.$page.off('show', this.onPageShow);
        }
    },

    methods: {
        onPageShow() {
            if (this.pageDestroyed) return;
            this.start();
        },

        start() {
            this.onRefresh();
        },

        onRefresh() {
            if (this.pageDestroyed) return;
            this.authPending = true;
            this.authOk = false;
            this.lastError = '';
            this.$forceUpdate();
            this.loginOnce().then(() => {
                if (this.pageDestroyed) return;
                this.authPending = false;
                this.authOk = true;
            }, (e: any) => {
                if (this.pageDestroyed) return;
                this.authPending = false;
                this.authOk = false;
                this.lastError = errorText(e, 'GateKeeper 登录失败');
            }).then(() => {
                if (this.pageDestroyed) return;
                this.refreshAllStatuses();
                this.startTimer();
                this.$forceUpdate();
            });
        },

        startTimer() {
            if (this.tickTimer !== null) return;
            this.tickTimer = setInterval(() => this.onTick(), 1000);
        },

        loginOnce(): Promise<any> {
            if (this.loginPromise) return this.loginPromise;
            const p = Gatekeeper.login();
            this.loginPromise = p;
            p.then(() => {
                this.loginPromise = null;
                if (!this.pageDestroyed) {
                    this.authOk = true;
                    this.authPending = false;
                }
            }, () => {
                this.loginPromise = null;
                if (!this.pageDestroyed) {
                    this.authOk = false;
                    this.authPending = false;
                }
            });
            return p;
        },

        withAuthRetry(run: () => Promise<any>, retried: boolean = false): Promise<any> {
            return run().catch((e: any) => {
                const msg = errorText(e, '');
                if (!retried && (msg.indexOf('未授权') >= 0 || msg.indexOf('登录过期') >= 0)) {
                    return this.loginOnce().then(() => {
                        if (!this.pageDestroyed) {
                            this.authOk = true;
                            this.authPending = false;
                            this.$forceUpdate();
                        }
                        return run();
                    });
                }
                return Promise.reject(e);
            });
        },

        refreshAllStatuses() {
            for (let i = 0; i < this.devices.length; ++i) {
                this.queryStatus(this.devices[i]);
            }
        },

        onTick() {
            if (this.pageDestroyed) return;
            const now = Date.now();
            for (let i = 0; i < this.devices.length; ++i) {
                const device = this.devices[i];
                if (device.waking) {
                    if (!device.statusBusy && now - device.lastStatusAt >= WAKING_STATUS_INTERVAL_MS) {
                        this.queryStatus(device);
                    }
                    if (!device.actionBusy && now - device.lastWakeAt >= WAKE_INTERVAL_MS) {
                        this.sendWake(device);
                    }
                    const previousText = device.statusText;
                    this.updateWakingStatus(device, now);
                    if (previousText !== device.statusText) this.$forceUpdate();
                } else if (!device.statusBusy && now - device.lastStatusAt >= STATUS_INTERVAL_MS) {
                    this.queryStatus(device);
                }
            }
        },

        // 与 GateKeeper 网页端一致：开机过程中显示已连续在线时长（满 10 秒才算完全打开）。
        updateWakingStatus(device: Device, now?: number) {
            const current = typeof now === 'number' ? now : Date.now();
            if (device.onlineSince > 0) {
                const seconds = Math.max(0, current - device.onlineSince) / 1000;
                device.statusText = '在线 ' + seconds.toFixed(1) + 's/10s';
            } else {
                device.statusText = device.online === false ? '离线重试' : '开机中';
            }
        },

        queryStatus(device: Device) {
            if (this.pageDestroyed || device.statusBusy) return;
            device.statusBusy = true;
            device.lastStatusAt = Date.now();
            this.withAuthRetry(() => Gatekeeper.action(device.slug, 'status')).then((res: any) => {
                device.statusBusy = false;
                if (this.pageDestroyed) return;
                const online = !!(res && res.online === true);
                device.online = online;
                if (device.waking) {
                    if (online) {
                        if (!device.onlineSince) device.onlineSince = Date.now();
                        if (Date.now() - device.onlineSince >= ONLINE_CONFIRM_MS) {
                            this.finishWaking(device);
                            return;
                        }
                    } else {
                        device.onlineSince = 0;
                    }
                    device.state = 'waking';
                    this.updateWakingStatus(device);
                    this.lastError = '';
                    this.$forceUpdate();
                    return;
                }
                if (device.state === 'woke' && online) {
                    device.state = 'woke';
                    device.statusText = '已打开';
                } else {
                    device.state = online ? 'online' : 'offline';
                    device.statusText = online ? '在线' : '离线';
                }
                this.lastError = '';
                this.$forceUpdate();
            }, (e: any) => {
                device.statusBusy = false;
                if (this.pageDestroyed) return;
                const msg = errorText(e, '查询状态失败');
                if (device.waking) {
                    device.onlineSince = 0;
                    device.state = 'waking';
                    device.statusText = '开机中';
                    this.lastError = msg;
                } else {
                    device.state = 'error';
                    device.statusText = '错误';
                    this.lastError = msg;
                }
                this.$forceUpdate();
            });
        },

        finishWaking(device: Device) {
            device.waking = false;
            device.onlineSince = 0;
            device.online = true;
            device.state = 'woke';
            device.statusText = '已打开';
            this.lastError = '';
            this.$forceUpdate();
            showSuccess(device.name + ' 已打开');
        },

        sendWake(device: Device) {
            if (this.pageDestroyed || !device.waking || device.actionBusy) return;
            device.actionBusy = true;
            device.lastWakeAt = Date.now();
            this.withAuthRetry(() => Gatekeeper.action(device.slug, 'wake_once')).then(() => {
                device.actionBusy = false;
                if (this.pageDestroyed || !device.waking) return;
                this.$forceUpdate();
            }, (e: any) => {
                device.actionBusy = false;
                if (this.pageDestroyed || !device.waking) return;
                this.lastError = errorText(e, '发送开机指令失败');
                this.$forceUpdate();
            });
        },

        onWake(device: Device) {
            if (this.pageDestroyed) return;
            if (device.waking) {
                this.cancelWaking(device);
                return;
            }
            if (device.actionBusy) {
                showWarning('请稍候，正在处理请求');
                return;
            }
            if (device.online === true) {
                device.state = 'woke';
                device.statusText = '已打开';
                this.lastError = '';
                this.$forceUpdate();
                showInfo(device.name + ' 已在线');
                return;
            }
            device.waking = true;
            device.onlineSince = 0;
            device.state = 'waking';
            device.statusText = '开机中';
            device.lastWakeAt = 0;
            this.lastError = '';
            this.$forceUpdate();
            this.sendWake(device);
        },

        cancelWaking(device: Device) {
            if (!device.waking) return;
            device.waking = false;
            device.onlineSince = 0;
            if (device.online === true) {
                device.state = 'woke';
                device.statusText = '已打开';
            } else if (device.online === false) {
                device.state = 'offline';
                device.statusText = '离线';
            } else {
                device.state = 'unknown';
                device.statusText = '未知';
            }
            this.lastError = '';
            this.$forceUpdate();
            showInfo(device.name + ' 已取消开机');
        },

        onShutdown(device: Device) {
            if (this.pageDestroyed) return;
            if (device.waking) {
                showWarning('正在开机，请先取消开机');
                return;
            }
            if (device.actionBusy) {
                return;
            }
            device.actionBusy = true;
            this.$forceUpdate();
            this.withAuthRetry(() => Gatekeeper.action(device.slug, 'shutdown')).then(() => {
                device.actionBusy = false;
                if (this.pageDestroyed) return;
                this.$forceUpdate();
                showSuccess('关机指令已发送');
            }, (e: any) => {
                device.actionBusy = false;
                if (this.pageDestroyed) return;
                const msg = errorText(e, '发送关机指令失败');
                this.lastError = msg;
                this.$forceUpdate();
                showError(msg);
            });
        },

        statusColor(device: Device): string {
            if (device.state === 'waking') return '#ffc107';
            if (device.state === 'woke' || device.state === 'online') return '#8bc34a';
            if (device.state === 'error') return '#ff6b6b';
            if (device.state === 'offline') return '#888888';
            return '#aaaaaa';
        },

        wakeLabel(device: Device): string {
            return device.waking ? '取消' : '开机';
        },

        wakeBtnClass(device: Device): string {
            if (device.waking) return 'rp-btn rp-btn-cancel';
            if (device.actionBusy) return 'rp-btn rp-btn-on rp-btn-disabled';
            return 'rp-btn rp-btn-on';
        },

        shutdownBtnClass(device: Device): string {
            if (device.waking || device.actionBusy) {
                return 'rp-btn rp-btn-off rp-btn-disabled';
            }
            return 'rp-btn rp-btn-off';
        },
    },
});
