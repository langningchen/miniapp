export = Cn;
declare function Cn(t: any): void;
declare class Cn {
    constructor(t: any);
    get $isServer(): any;
    get $ssrContext(): any;
    __patch__: (t: any, o: any, i: any, a: any) => any;
    $mount(t: any, e: any): this;
}
declare namespace Cn {
    let FunctionalRenderContext: typeof Ee;
    let version: string;
    namespace config {
        export function mustUseProp(t: any, e: any, n: any): any;
        export { qn as isReservedTag };
        export { En as isReservedAttr };
        export function getTagNamespace(t: any): "svg" | "math" | undefined;
        export function isUnknownElement(t: any): any;
    }
}
declare function Ee(e: any, n: any, o: any, i: any, a: any): void;
declare class Ee {
    constructor(e: any, n: any, o: any, i: any, a: any);
    data: any;
    props: any;
    children: any;
    parent: any;
    listeners: any;
    injections: any;
    slots: () => any;
    $options: any;
    $slots: any;
    $scopedSlots: any;
    _c: (t: any, e: any, n: any, r: any) => any;
}
declare function qn(t: any): any;
declare function En(t: any): any;
//# sourceMappingURL=vue.runtime.common.prod.d.ts.map