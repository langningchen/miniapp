/**
 * Parse `<style>` code to a JSON Object and log errors & warnings
 *
 * @param {string} code
 * @param {function} done which will be called with
 * - err:Error
 * - data.jsonStyle{}: `classname.propname.value`-like object
 * - data.log[{line, column, reason}]
 */
export function parse(code: string, done: Function): void;
/**
 * Validate a JSON Object and log errors & warnings
 *
 * @param {object} json
 * @param {function} done which will be called with
 * - err:Error
 * - data.jsonStyle{}: `classname.propname.value`-like object
 * - data.log[{reason}]
 */
export function validate(json: object, done: Function): void;
import validateItem_1 = require("./lib/validator");
import validateItem = validateItem_1.validate;
import util = require("./lib/util");
export { validateItem, util };
//# sourceMappingURL=index.d.ts.map