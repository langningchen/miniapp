// 图片资源在构建期被 aiot-vue-cli 转成 data URI/路径字符串，
// 这里补一个通配声明，避免 tsc 报 TS2307。
declare module '*.png' {
    const src: string;
    export default src;
}
declare module '*.jpg' {
    const src: string;
    export default src;
}
declare module '*.jpeg' {
    const src: string;
    export default src;
}
declare module '*.svg' {
    const src: string;
    export default src;
}
