export namespace BASIC_COLOR_KEYWORDS {
    let black: string;
    let silver: string;
    let gray: string;
    let white: string;
    let maroon: string;
    let red: string;
    let purple: string;
    let fuchsia: string;
    let green: string;
    let lime: string;
    let olive: string;
    let yellow: string;
    let navy: string;
    let blue: string;
    let teal: string;
    let aqua: string;
}
export namespace EXTENDED_COLOR_KEYWORDS {
    export let aliceblue: string;
    export let antiquewhite: string;
    let aqua_1: string;
    export { aqua_1 as aqua };
    export let aquamarine: string;
    export let azure: string;
    export let beige: string;
    export let bisque: string;
    let black_1: string;
    export { black_1 as black };
    export let blanchedalmond: string;
    let blue_1: string;
    export { blue_1 as blue };
    export let blueviolet: string;
    export let brown: string;
    export let burlywood: string;
    export let cadetblue: string;
    export let chartreuse: string;
    export let chocolate: string;
    export let coral: string;
    export let cornflowerblue: string;
    export let cornsilk: string;
    export let crimson: string;
    export let cyan: string;
    export let darkblue: string;
    export let darkcyan: string;
    export let darkgoldenrod: string;
    export let darkgray: string;
    export let darkgreen: string;
    export let darkgrey: string;
    export let darkkhaki: string;
    export let darkmagenta: string;
    export let darkolivegreen: string;
    export let darkorange: string;
    export let darkorchid: string;
    export let darkred: string;
    export let darksalmon: string;
    export let darkseagreen: string;
    export let darkslateblue: string;
    export let darkslategray: string;
    export let darkslategrey: string;
    export let darkturquoise: string;
    export let darkviolet: string;
    export let deeppink: string;
    export let deepskyblue: string;
    export let dimgray: string;
    export let dimgrey: string;
    export let dodgerblue: string;
    export let firebrick: string;
    export let floralwhite: string;
    export let forestgreen: string;
    let fuchsia_1: string;
    export { fuchsia_1 as fuchsia };
    export let gainsboro: string;
    export let ghostwhite: string;
    export let gold: string;
    export let goldenrod: string;
    let gray_1: string;
    export { gray_1 as gray };
    let green_1: string;
    export { green_1 as green };
    export let greenyellow: string;
    export let grey: string;
    export let honeydew: string;
    export let hotpink: string;
    export let indianred: string;
    export let indigo: string;
    export let ivory: string;
    export let khaki: string;
    export let lavender: string;
    export let lavenderblush: string;
    export let lawngreen: string;
    export let lemonchiffon: string;
    export let lightblue: string;
    export let lightcoral: string;
    export let lightcyan: string;
    export let lightgoldenrodyellow: string;
    export let lightgray: string;
    export let lightgreen: string;
    export let lightgrey: string;
    export let lightpink: string;
    export let lightsalmon: string;
    export let lightseagreen: string;
    export let lightskyblue: string;
    export let lightslategray: string;
    export let lightslategrey: string;
    export let lightsteelblue: string;
    export let lightyellow: string;
    let lime_1: string;
    export { lime_1 as lime };
    export let limegreen: string;
    export let linen: string;
    export let magenta: string;
    let maroon_1: string;
    export { maroon_1 as maroon };
    export let mediumaquamarine: string;
    export let mediumblue: string;
    export let mediumorchid: string;
    export let mediumpurple: string;
    export let mediumseagreen: string;
    export let mediumslateblue: string;
    export let mediumspringgreen: string;
    export let mediumturquoise: string;
    export let mediumvioletred: string;
    export let midnightblue: string;
    export let mintcream: string;
    export let mistyrose: string;
    export let moccasin: string;
    export let navajowhite: string;
    let navy_1: string;
    export { navy_1 as navy };
    export let oldlace: string;
    let olive_1: string;
    export { olive_1 as olive };
    export let olivedrab: string;
    export let orange: string;
    export let orangered: string;
    export let orchid: string;
    export let palegoldenrod: string;
    export let palegreen: string;
    export let paleturquoise: string;
    export let palevioletred: string;
    export let papayawhip: string;
    export let peachpuff: string;
    export let peru: string;
    export let pink: string;
    export let plum: string;
    export let powderblue: string;
    let purple_1: string;
    export { purple_1 as purple };
    let red_1: string;
    export { red_1 as red };
    export let rosybrown: string;
    export let royalblue: string;
    export let saddlebrown: string;
    export let salmon: string;
    export let sandybrown: string;
    export let seagreen: string;
    export let seashell: string;
    export let sienna: string;
    let silver_1: string;
    export { silver_1 as silver };
    export let skyblue: string;
    export let slateblue: string;
    export let slategray: string;
    export let slategrey: string;
    export let snow: string;
    export let springgreen: string;
    export let steelblue: string;
    export let tan: string;
    let teal_1: string;
    export { teal_1 as teal };
    export let thistle: string;
    export let tomato: string;
    export let turquoise: string;
    export let violet: string;
    export let wheat: string;
    let white_1: string;
    export { white_1 as white };
    export let whitesmoke: string;
    let yellow_1: string;
    export { yellow_1 as yellow };
    export let yellowgreen: string;
}
/**
 * the values below is valid
 * - number
 * - number + 'px'
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: number|null
 * - reason(k, v, result)
 */
export function LENGTH_VALIDATOR(v: string): Function;
/**
 * the values below is valid
 * - hex color value (#xxxxxx or #xxx)
 * - basic and extended color keywords in CSS spec
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: string|null
 * - reason(k, v, result)
 */
export function COLOR_VALIDATOR(v: string): Function;
/**
 * only integer or float value is valid
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: number|null
 * - reason(k, v, result)
 */
export function NUMBER_VALIDATOR(v: string): Function;
/**
 * only integer value is valid
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: number|null
 * - reason(k, v, result)
 */
export function INTEGER_VALIDATOR(v: string): Function;
/**
 * generate a function to check whether a value is in `list`
 * - first value: default, could be removed
 * - not in `list`: error
 *
 * @param  {Array} list
 * @return {function} a function(v) which returns a function to return
 * - value: string|null
 * - reason(k, v, result)
 */
export function genEnumValidator(list: any[]): Function;
/**
 * transition-property: only css property is valid
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: string|null
 * - reason(k, v, result)
 */
export function TRANSITION_PROPERTY_VALIDATOR(v: string): Function;
/**
 * transition-duration & transition-delay: only number of seconds or milliseconds is valid
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: number|null
 * - reason(k, v, result)
 */
declare function TRANSITION_INTERVAL_VALIDATOR(v: string): Function;
/**
 * transition-timing-function: only linear|ease|ease-in|ease-out|ease-in-out|cubic-bezier(n,n,n,n) is valid
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: linear|ease|ease-in|ease-out|ease-in-out|cubic-bezier(n,n,n,n)|null
 * - reason(k, v, result)
 */
export function TRANSITION_TIMING_FUNCTION_VALIDATOR(v: string): Function;
export namespace PROP_NAME_GROUPS {
    namespace boxModel {
        export { LENGTH_VALIDATOR as width };
        export { LENGTH_VALIDATOR as height };
        export { LENGTH_VALIDATOR as minWidth };
        export { LENGTH_VALIDATOR as minHeight };
        export { LENGTH_VALIDATOR as maxWidth };
        export { LENGTH_VALIDATOR as maxHeight };
        export let overflow: Function;
        export { SHORTHAND_LENGTH_VALIDATOR as padding };
        export { LENGTH_VALIDATOR as paddingLeft };
        export { LENGTH_VALIDATOR as paddingRight };
        export { LENGTH_VALIDATOR as paddingTop };
        export { LENGTH_VALIDATOR as paddingBottom };
        export { SHORTHAND_LENGTH_VALIDATOR as margin };
        export { LENGTH_VALIDATOR as marginLeft };
        export { LENGTH_VALIDATOR as marginRight };
        export { LENGTH_VALIDATOR as marginTop };
        export { LENGTH_VALIDATOR as marginBottom };
        export { LENGTH_VALIDATOR as borderWidth };
        export { LENGTH_VALIDATOR as borderLeftWidth };
        export { LENGTH_VALIDATOR as borderTopWidth };
        export { LENGTH_VALIDATOR as borderRightWidth };
        export { LENGTH_VALIDATOR as borderBottomWidth };
        export { COLOR_VALIDATOR as borderColor };
        export { COLOR_VALIDATOR as borderLeftColor };
        export { COLOR_VALIDATOR as borderTopColor };
        export { COLOR_VALIDATOR as borderRightColor };
        export { COLOR_VALIDATOR as borderBottomColor };
        export let borderStyle: Function;
        export let borderTopStyle: Function;
        export let borderRightStyle: Function;
        export let borderBottomStyle: Function;
        export let borderLeftStyle: Function;
        export { LENGTH_VALIDATOR as borderRadius };
        export { LENGTH_VALIDATOR as borderBottomLeftRadius };
        export { LENGTH_VALIDATOR as borderBottomRightRadius };
        export { LENGTH_VALIDATOR as borderTopLeftRadius };
        export { LENGTH_VALIDATOR as borderTopRightRadius };
        export let boxSizing: Function;
        export let display: Function;
        export { BOX_SHADOW_VALIDATOR as boxShadow };
    }
    namespace flexbox {
        export { FLEX_VALIDATOR as flex };
        export { NUMBER_VALIDATOR as flexGrow };
        export { NUMBER_VALIDATOR as flexShrink };
        export { LENGTH_VALIDATOR as flexBasis };
        export let flexWrap: Function;
        export let flexDirection: Function;
        export let justifyContent: Function;
        export let alignItems: Function;
        export let alignSelf: Function;
        export let alignContent: Function;
        export { LENGTH_VALIDATOR as gap };
        export { LENGTH_VALIDATOR as rowGap };
        export { LENGTH_VALIDATOR as columnGap };
    }
    namespace position {
        let position_1: Function;
        export { position_1 as position };
        export { LENGTH_VALIDATOR as top };
        export { LENGTH_VALIDATOR as bottom };
        export { LENGTH_VALIDATOR as left };
        export { LENGTH_VALIDATOR as right };
        export { INTEGER_VALIDATOR as zIndex };
    }
    namespace common {
        export { NUMBER_VALIDATOR as opacity };
        export { COLOR_VALIDATOR as backgroundColor };
        export { ANYTHING_VALIDATOR as backgroundImage };
        export let backgroundRepeat: Function;
        export let backgroundSize: Function;
        export { BACKGROUND_SIZE_VALIDATOR as backgroundPosition };
    }
    namespace text {
        export { INTEGER_VALIDATOR as lines };
        export { COLOR_VALIDATOR as color };
        export { LENGTH_VALIDATOR as fontSize };
        export let fontStyle: Function;
        export { ANYTHING_VALIDATOR as fontFamily };
        export let fontWeight: Function;
        export let textDecoration: Function;
        export let textAlign: Function;
        export let textOverflow: Function;
        export { LENGTH_VALIDATOR as lineHeight };
        export { LENGTH_VALIDATOR as letterSpacing };
    }
    namespace transition {
        export { TRANSITION_PROPERTY_VALIDATOR as transitionProperty };
        export { TRANSITION_INTERVAL_VALIDATOR as transitionDuration };
        export { TRANSITION_INTERVAL_VALIDATOR as transitionDelay };
        export { TRANSITION_TIMING_FUNCTION_VALIDATOR as transitionTimingFunction };
    }
    namespace transform {
        export { TRANSFORM_VALIDATOR as transform };
        export { SHORTHAND_LENGTH_VALIDATOR as transformOrigin };
    }
    namespace animation {
        export { DEFAULT_VALIDATOR as animationName };
        export { TRANSITION_INTERVAL_VALIDATOR as animationDelay };
        export { TRANSITION_INTERVAL_VALIDATOR as animationDuration };
        export let animationDirection: Function;
        export { ANIMATION_ITERATION_VALIDATOR as animationIterationCount };
        export { TRANSITION_TIMING_FUNCTION_VALIDATOR as animationTimingFunction };
        export let animationFillMode: Function;
    }
    namespace customized {
        export { LENGTH_VALIDATOR as itemSize };
        export { COLOR_VALIDATOR as itemColor };
        export { COLOR_VALIDATOR as itemSelectedColor };
        export { COLOR_VALIDATOR as textColor };
        export { COLOR_VALIDATOR as timeColor };
        export { COLOR_VALIDATOR as textHighlightColor };
    }
}
declare var validatorMap: {};
/**
 * validate a CSS name/value pair
 *
 * @param  {string} name   camel cased
 * @param  {string} value
 * @return {object}
 * - value:string or null
 * - log:{reason:string} or undefined
 */
export function validate(name: string, value: string): object;
/**
 * the values below is valid
 * - number {1,4}
 * - number + 'px' {1,4}
 *
 * @param {string} v
 * @return {function} a function to return
 * - value: number|null
 * - reason(k, v, result)
 */
declare function SHORTHAND_LENGTH_VALIDATOR(v: string): Function;
declare function BOX_SHADOW_VALIDATOR(v: any): {
    value: string;
} | {
    value: null;
    reason: (k: any, v: any, result: any) => string;
} | {
    value: never;
    reason: any;
};
declare function FLEX_VALIDATOR(v: any): {
    value: any;
    reason?: never;
} | {
    value: null;
    reason: (k: any, v: any, result: any) => string;
};
declare function ANYTHING_VALIDATOR(v: any): {
    value: any;
};
declare function BACKGROUND_SIZE_VALIDATOR(value: any): {
    value: any;
    reason?: never;
} | {
    value: null;
    reason: (k: any, v: any, result: any) => string;
};
declare function TRANSFORM_VALIDATOR(v: any): {
    value: any;
};
declare function DEFAULT_VALIDATOR(v: any): {
    value: any;
};
declare function ANIMATION_ITERATION_VALIDATOR(value: any): Function | {
    value: any;
};
export { TRANSITION_INTERVAL_VALIDATOR as TRANSITION_DURATION_VALIDATOR, TRANSITION_INTERVAL_VALIDATOR as TRANSITION_DELAY_VALIDATOR, validatorMap as map };
//# sourceMappingURL=validator.d.ts.map