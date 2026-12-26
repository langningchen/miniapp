<template>
    <div class="md-root">
        <div v-for="(block, index) in blocks" :key="'b-' + index" class="md-block">
            <div v-if="block.type === 'heading'" :class="'md-heading md-h' + block.level">
                <markdown-rich v-for="(line, lineIndex) in linesOf(block.runs)" :key="'h-' + lineIndex"
                    :runs="line"></markdown-rich>
            </div>

            <div v-else-if="block.type === 'paragraph'" class="md-paragraph">
                <markdown-rich v-for="(line, lineIndex) in linesOf(block.runs)" :key="'p-' + lineIndex"
                    :runs="line"></markdown-rich>
            </div>

            <div v-else-if="block.type === 'code'" class="md-code">
                <text v-if="block.lang" class="md-code-lang">{{ block.lang }}</text>
                <div v-for="(line, lineIndex) in block.lines" :key="'cl-' + lineIndex" class="md-code-line">
                    <text v-for="(run, runIndex) in line" :key="'ct-' + lineIndex + '-' + runIndex"
                        :style="run.style" class="md-run">{{ run.text }}</text>
                </div>
            </div>

            <div v-else-if="block.type === 'blockquote'" class="md-quote">
                <markdown-view :nodes="block.children" :nested="true"></markdown-view>
            </div>

            <div v-else-if="block.type === 'list'" class="md-list">
                <div v-for="(item, itemIndex) in block.items" :key="'li-' + itemIndex" class="md-li">
                    <text :class="item.markerMono ? 'md-li-marker md-mono' : 'md-li-marker'">{{ item.marker }}</text>
                    <div class="md-li-body">
                        <markdown-rich v-for="(line, lineIndex) in linesOf(item.runs)" :key="'li-' + lineIndex"
                            :runs="line"></markdown-rich>
                        <markdown-view v-if="item.children.length" :nodes="item.children" :nested="true"></markdown-view>
                    </div>
                </div>
            </div>

            <div v-else-if="block.type === 'table'" class="md-table">
                <div class="md-tr md-tr-head">
                    <div v-for="(cell, cellIndex) in block.header" :key="'th-' + cellIndex" class="md-td"
                        :style="cellStyle(block, cellIndex)">
                        <markdown-rich :runs="cell"></markdown-rich>
                    </div>
                </div>
                <div v-for="(row, rowIndex) in block.rows" :key="'tr-' + rowIndex" class="md-tr">
                    <div v-for="(cell, cellIndex) in row" :key="'td-' + rowIndex + '-' + cellIndex" class="md-td"
                        :style="cellStyle(block, cellIndex)">
                        <markdown-rich :runs="cell"></markdown-rich>
                    </div>
                </div>
            </div>

            <div v-else-if="block.type === 'hr'" class="md-hr"></div>

            <div v-else-if="block.type === 'image'" class="md-image-block">
                <text class="md-image-alt">[图片] {{ block.alt || '未命名' }}</text>
                <text v-if="block.src" class="md-image-src">{{ block.src }}</text>
            </div>
        </div>
    </div>
</template>

<style lang="less" scoped>
@import url('./Markdown.less');
</style>

<script>
import MarkdownView from './MarkdownView';
import MarkdownRich from './MarkdownRich.vue';
export default {
    ...MarkdownView,
    components: { MarkdownRich },
}
</script>
