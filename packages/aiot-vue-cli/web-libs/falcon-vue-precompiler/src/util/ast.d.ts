export function genPropNode(k: any, v: any): {
    type: string;
    key: {
        type: string;
        name: any;
    };
    computed: boolean;
    value: {
        type: string;
        value: any;
    };
    kind: string;
    method: boolean;
    shorthand: boolean;
};
export function parseAst(val: any): any;
export function parseFor(exp: any): {
    for: any;
    alias: any;
    iterator1: any;
    iterator2: any;
} | undefined;
//# sourceMappingURL=ast.d.ts.map