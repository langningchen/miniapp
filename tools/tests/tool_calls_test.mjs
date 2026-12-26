// 工具调用解析与描述：覆盖服务端真实返回结构和各种坏数据。
import { readFileSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { existsSync } from 'node:fs';

// 以项目根目录为基准解析依赖（脚本位于 tools/tests/）
const require_ = createRequire(process.cwd() + '/package.json');
// typescript 是 aiot-vue-cli 的依赖，从工作区里定位
const root = process.cwd();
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

const source = readFileSync('src/utils/toolCallFormat.ts', 'utf8');
const { outputText } = ts.transpileModule(source, {
  compilerOptions: { target: ts.ScriptTarget.ES2020, module: ts.ModuleKind.ES2020 },
});
const final = `
const TOOL_MARK = { TOOL_MARK_SEARCH:0, TOOL_MARK_OPEN:1, TOOL_MARK_READ:2, TOOL_MARK_RUN:3, TOOL_MARK_OTHER:4 };
${outputText.replace(/import \{[^}]*\} from '[^']*';/g, '')}
`;
writeFileSync('/tmp/toolCallFormat.mjs', final);

const mod = await import('/tmp/toolCallFormat.mjs');

let fail = 0;
const total = 24;
const ok = (name, cond, extra = '') => {
  console.log((cond ? 'PASS' : 'FAIL') + ' ' + name + (cond ? '' : ' ' + extra));
  if (!cond) fail++;
};

const real = JSON.stringify([
  { step: 0, mark: 0, title: '北京2026年8月2日天气', url: '', done: true, sources: 6 },
]);
const parsed = mod.parseToolCalls(real);
ok('解析真实结构', parsed.length === 1 && parsed[0].sources === 6 && parsed[0].mark === 0);

ok('空字符串', mod.parseToolCalls('').length === 0);
ok('undefined', mod.parseToolCalls(undefined).length === 0);
ok('非法 JSON', mod.parseToolCalls('{oops').length === 0);
ok('非数组', mod.parseToolCalls('{"a":1}').length === 0);
ok('数组含 null', mod.parseToolCalls('[null,{"step":1}]').length === 1);

ok('搜索完成带来源', mod.describeToolCall(parsed[0]) === '搜索 北京2026年8月2日天气（6 条）',
   '-> ' + mod.describeToolCall(parsed[0]));
ok('搜索进行中', mod.describeToolCall({ mark:0, title:'abc', done:false, sources:0, url:'', step:0 }) === '搜索 abc');
ok('无查询词', mod.describeToolCall({ mark:0, title:'', done:true, sources:0, url:'', step:0 }) === '搜索完成');
ok('打开页面', mod.describeToolCall({ mark:1, title:'某页', done:true, sources:0, url:'', step:0 }) === '已打开 某页');
ok('读取页面', mod.describeToolCall({ mark:2, title:'', done:true, sources:0, url:'https://x', step:0 }) === '已读取 https://x');
ok('未知类型', mod.describeToolCall({ mark:4, title:'', done:true, sources:0, url:'', step:0 }) === '其他操作');

// 动作名不能当查询词展示
ok('过滤动作名 Read', mod.describeToolCall({ mark:0, title:'Read', done:true, sources:2, url:'', step:0 }) === '搜索完成（2 条结果）');
ok('过滤动作名 open', mod.describeToolCall({ mark:0, title:'open', done:false, sources:0, url:'', step:0 }) === '搜索中');

// 长查询词截断
const longTitle = 'a'.repeat(50);
const cut = mod.describeToolCall({ mark:0, title:longTitle, done:true, sources:0, url:'', step:0 });
ok('查询词截断', cut.includes('…') && cut.length <= 40, cut);

// 已打开条目：不展示 URL，只展示标题
ok('打开条目优先标题',
   mod.describeToolCall({mark:1, title:'某新闻标题', url:'https://x.com/a', done:true, sources:0, order:0, reasoningAt:0})
   === '已打开 某新闻标题');
ok('无标题时用 URL 临时替代',
   mod.describeToolCall({mark:1, title:'', url:'https://x.com/a', done:true, sources:0, order:0, reasoningAt:0})
   === '已打开 https://x.com/a');
ok('标题是 URL 时也退化为 URL',
   mod.describeToolCall({mark:1, title:'https://x.com/a', url:'https://x.com/a', done:true, sources:0, order:0, reasoningAt:0})
   === '已打开 https://x.com/a');
ok('有标题时优先标题',
   mod.describeToolCall({mark:1, title:'真标题', url:'https://x.com/a', done:true, sources:0, order:0, reasoningAt:0})
   === '已打开 真标题');
ok('长标题不被过早截断',
   mod.describeToolCall({mark:1, title:'一二三四五六七八九十', url:'', done:true, sources:0, order:0, reasoningAt:0})
   === '已打开 一二三四五六七八九十');

ok('搜索符号', mod.toolGlyph(0) === '搜');
ok('默认符号', mod.toolGlyph(99) === '·');
ok('来源摘要', mod.summarizeSources(parsed[0]) === '6 个来源');
ok('单来源', mod.summarizeSources({ mark:0, sources:1, title:'', url:'', done:true, step:0 }) === '1 个来源');

console.log('\n通过 ' + (total - fail) + '/' + total);
process.exit(fail ? 1 : 0);
