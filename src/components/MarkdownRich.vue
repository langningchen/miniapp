<template>
    <div class="md-line">
        <text v-for="(run, index) in pieces" :key="'run-' + index"
            :style="run.style" :class="run.mono ? 'md-run md-mono' : 'md-run'">{{ run.text }}</text>
    </div>
</template>

<style lang="less" scoped>
@import url('./Markdown.less');
</style>

<script>
import MarkdownRich from './MarkdownRich';
export default MarkdownRich;
</script>
