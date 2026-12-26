// 用量与费用格式化：覆盖真实 usage 结构、边界值与坏数据。
import { readFileSync, writeFileSync, existsSync } from 'node:fs';
import { createRequire } from 'node:module';

const root = process.cwd();
const require_ = createRequire(root + '/package.json');
const tsCandidates = [
    `${root}/node_modules/typescript`,
    `${root}/node_modules/.pnpm/typescript@5.9.3/node_modules/typescript`,
    `${root}/packages/aiot-vue-cli/node_modules/typescript`,
];
const tsDir = tsCandidates.find((dir) => existsSync(dir));
if (!tsDir) {
    console.log('SKIP: 找不到 typescript');
    process.exit(0);
}
const ts = require_(tsDir);

// usageFormat.ts 只 import 类型，转译后可以直接裁掉 import 语句。
const source = readFileSync('src/utils/usageFormat.ts', 'utf8');
const { outputText } = ts.transpileModule(source, {
    compilerOptions: { target: ts.ScriptTarget.ES2020, module: ts.ModuleKind.ES2020 },
});
writeFileSync('/tmp/usageFormat.mjs',
    outputText.replace(/import \{[^}]*\} from '[^']*';/g, ''));

const mod = await import('/tmp/usageFormat.mjs');
const { parseUsage, hasUsage, describeUsage, formatTtft, formatTps, formatCost, formatTokenCount } = mod;

let pass = 0, fail = 0;
function check(name, actual, expected) {
    if (actual === expected) { pass++; console.log('PASS', name); }
    else { fail++; console.log('FAIL', name, '\n  expected:', JSON.stringify(expected), '\n  actual:  ', JSON.stringify(actual)); }
}

// ── 解析 ──────────────────────────────────────────────────
check('空字符串解析为 undefined', parseUsage(''), undefined);
check('坏 JSON 解析为 undefined', parseUsage('{oops'), undefined);
check('非对象解析为 undefined', parseUsage('[1,2]'), undefined);

const raw = JSON.stringify({
    inputTokens: 1200, cacheReadTokens: 960, cacheCreationTokens: 0,
    outputTokens: 260, toolSearch: 2, toolFetch: 0,
    ttftMs: 320, totalMs: 8600, outputChars: 240,
    tps: 31.4, inputCost: 0.00048, cacheReadCost: 0.0000384,
    outputCost: 0.00208, totalCost: 0.0025984,
});
const parsed = parseUsage(raw);
check('inputTokens 正确', parsed.inputTokens, 1200);
check('cacheReadTokens 正确', parsed.cacheReadTokens, 960);
check('outputTokens 正确', parsed.outputTokens, 260);
check('ttftMs 正确', parsed.ttftMs, 320);
check('totalCost 正确', parsed.totalCost, 0.0025984);

// 0 必须保留，不能被当成缺失值
const zero = parseUsage(JSON.stringify({ inputTokens: 0, outputTokens: 0, ttftMs: -1 }));
check('0 不被当成缺失', zero.inputTokens, 0);
check('ttft -1 保留', zero.ttftMs, -1);

// ── hasUsage ──────────────────────────────────────────────
check('无用量时 hasUsage 为假', hasUsage(undefined), false);
check('全 0 时 hasUsage 为假', hasUsage({ inputTokens: 0, outputTokens: 0 }), false);
check('有 token 时 hasUsage 为真', hasUsage({ inputTokens: 10, outputTokens: 0 }), true);

// ── 单位换算 ──────────────────────────────────────────────
check('小于 1000 用原数', formatTokenCount(960), '960');
check('千位用 K', formatTokenCount(1594), '1.6K');
check('整千不带小数', formatTokenCount(1000), '1K');
check('万位 K', formatTokenCount(15940), '15.9K');
check('百万位 M', formatTokenCount(1200000), '1.2M');
check('整百万不带小数', formatTokenCount(1000000), '1M');
check('0 显示 0', formatTokenCount(0), '0');

// ── 格式化细节 ────────────────────────────────────────────
check('首字延迟毫秒', formatTtft(320), '320ms');
check('首字延迟大值仍是毫秒', formatTtft(1500), '1500ms');
check('首字延迟未知为空', formatTtft(-1), '');
check('t/s 大数取整', formatTps(31.4), '31 t/s');
check('t/s 小数保留一位', formatTps(3.25), '3.3 t/s');
check('t/s 为 0 空', formatTps(0), '');
check('费用大于 1 两位小数', formatCost(1.234), '￥1.23');
check('费用分级三位小数', formatCost(0.0123), '￥0.012');
check('费用很小四位小数', formatCost(0.0025984), '￥0.0026');
check('费用为 0 空', formatCost(0), '');

// ── 整行说明：结构固定，命中率紧跟「缓」，不显示峰谷 ─────
check('完整一行', describeUsage(parsed),
    '31 t/s · 首 320ms · 入 1.2K · 缓 960 · 出 260 · ￥0.0026');
check('无缓存时缓为 0',
    describeUsage({ ...parsed, cacheReadTokens: 0 }),
    '31 t/s · 首 320ms · 入 1.2K · 缓 0 · 出 260 · ￥0.0026');
check('无首字延迟时省略该项',
    describeUsage({ ...parsed, ttftMs: -1 }),
    '31 t/s · 入 1.2K · 缓 960 · 出 260 · ￥0.0026');
check('无费用时省略该项',
    describeUsage({ ...parsed, totalCost: 0 }),
    '31 t/s · 首 320ms · 入 1.2K · 缓 960 · 出 260');
check('百万级输入',
    describeUsage({ ...parsed, inputTokens: 1200000, cacheReadTokens: 960000 }),
    '31 t/s · 首 320ms · 入 1.2M · 缓 960K · 出 260 · ￥0.0026');
check('无用量时整行为空', describeUsage(undefined), '');
check('全 0 时整行为空', describeUsage({ inputTokens: 0, outputTokens: 0 }), '');

console.log(`\n通过 ${pass}/${pass + fail}`);
if (fail > 0) { console.log('FAILED'); process.exit(1); }
console.log('ALL TESTS PASSED');
