/**
 * Translates the list format produced by css-loader into something
 * easier to manipulate.
 */
export default function listToStyles(parentId: any, list: any): {
    id: any;
    parts: {
        id: string;
        css: any;
        media: any;
        sourceMap: any;
    }[];
}[];
//# sourceMappingURL=listToStyles.d.ts.map