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
import { showError, showInfo } from '../../components/ToastMessage';
import { drawBoardPreview, nextBoardNumber, readBoards, writeBoards, SavedBoard } from '../../utils/drawBoardStore';
import { getViewportHeight } from '../../utils/viewport';

export type drawBoardListOptions = { currentId?: number | string };
const PREVIEW_W = 132;
const PREVIEW_H = 43;

export default defineComponent({
    data() {
        return {
            $page: {} as FalconPage<drawBoardListOptions>,
            boards: [] as SavedBoard[],
            currentId: null as number | null,
            previewContexts: {} as { [key: string]: any },
        };
    },

    mounted() {
        this.load();
    },

    computed: {
        // 560x170 时 140；更高屏幕（172）列表区铺满到屏幕底部。
        scrollerHeight(): number {
            return Math.max(80, getViewportHeight() - 30);
        },
    },

    methods: {
        load() {
            const store = readBoards();
            const raw: any = this.$page.loadOptions || {};
            let current = store.currentId;
            if (raw && raw.currentId != null) {
                const n = Number(raw.currentId);
                if (Number.isFinite(n)) current = n;
            }
            this.boards = store.boards;
            this.currentId = current;
            this.$forceUpdate();
            setTimeout(() => this.drawPreviews(), 80);
        },

        previewRef(id: number): any {
            const refs: any = (this as any).$refs || {};
            let ref = refs['preview' + id];
            if (Array.isArray(ref)) ref = ref[0];
            return ref || null;
        },

        drawPreviews() {
            if (typeof (globalThis as any).createCanvasContext !== 'function') return;
            const contexts: { [key: string]: any } = {};
            for (let i = 0; i < this.boards.length; i++) {
                const board = this.boards[i];
                const ref = this.previewRef(board.id);
                if (!ref) continue;
                try {
                    const ctx = (globalThis as any).createCanvasContext(ref, PREVIEW_W, PREVIEW_H);
                    if (!ctx) continue;
                    contexts[board.id] = ctx;
                    drawBoardPreview(ctx, board.strokes, PREVIEW_W, PREVIEW_H);
                } catch (e) {
                    // 单个预览失败不影响列表
                }
            }
            this.previewContexts = contexts;
        },

        openBoard(id: number) {
            this.currentId = id;
            try {
                writeBoards(this.boards, id);
            } catch (e) {
                showError('保存画板选择失败');
            }
            $falcon.trigger<any>('drawBoardList', { currentId: id });
            this.$page.finish();
        },

        newBoard() {
            const now = Date.now();
            const board: SavedBoard = {
                id: now,
                name: '画板 ' + nextBoardNumber(this.boards),
                strokes: [],
                updatedAt: now,
            };
            const nextBoards = this.boards.slice();
            nextBoards.push(board);
            this.boards = nextBoards;
            this.currentId = now;
            try {
                writeBoards(this.boards, now);
            } catch (e) {
                showError('新建画板失败');
                return;
            }
            $falcon.trigger<any>('drawBoardList', { currentId: now });
            this.$page.finish();
        },

        deleteBoard(id: number) {
            let target: SavedBoard | null = null;
            const nextBoards: SavedBoard[] = [];
            for (let i = 0; i < this.boards.length; i++) {
                if (this.boards[i].id === id) target = this.boards[i];
                else nextBoards.push(this.boards[i]);
            }
            this.boards = nextBoards;
            if (this.currentId === id) {
                this.currentId = nextBoards.length ? nextBoards[0].id : null;
            }
            try {
                writeBoards(this.boards, this.currentId);
            } catch (e) {
                showError('删除画板失败');
                return;
            }
            $falcon.trigger<any>('drawBoardList', { currentId: this.currentId });
            showInfo('已删除 ' + (target ? target.name : '画板'));
            this.$forceUpdate();
            setTimeout(() => this.drawPreviews(), 60);
        },
    },
});
