// ── 桩：模拟框架全局与原生 AI 模块 ──────────────────────────────
let initCount = 0;
let lastSettings = null;
const shown = [];

globalThis.$falcon = { on(){}, off(){}, navTo(){}, trigger(){} };

const AI = {
  initialize() { initCount++; if (initCount > 1) throw new Error('REBUILT'); },
  getCurrentPath() { return [{ id:'a', role:1, content:'hi', reasoning:'think', childIds:['x'] }]; },
  getSettings() { return { apiKey:'k', baseUrl:'https://api/', modelName:'m', maxTokens:100, temperature:0.5, topP:1, systemPrompt:'s', webSearchEnabled:true }; },
  setSettings(...a) { lastSettings = a; },
};

// 把 import 目标换成桩
import { createRequire } from 'node:module';
const req = createRequire(import.meta.url);

// 手动加载转译后的模块（把 import 语句改写成用桩）
const fs = await import('node:fs');
let code = fs.readFileSync('/tmp/ut/aiService.mjs','utf8');
code = code.replace("import { AI } from 'langningchen';", "const AI = globalThis.__AI_STUB__;")
           .replace(/import \{ showError \} from '.*';/, "const showError = (m) => globalThis.__SHOWN__.push(m);");
fs.writeFileSync('/tmp/ut/aiService.patched.mjs', code);

globalThis.__AI_STUB__ = AI;
globalThis.__SHOWN__ = shown;

const svc = await import('/tmp/ut/aiService.patched.mjs');

// ── 测试 1：多次 ensureAI 只初始化一次 ──────────────────────────
svc.ensureAI(); svc.ensureAI(); svc.ensureAI();
console.log('T1 幂等初始化:', initCount === 1 ? 'PASS' : `FAIL(${initCount})`);

// ── 测试 2：getMessagePath 补齐缺失字段 ─────────────────────────
const path = svc.getMessagePath();
console.log('T2 路径补全:', path[0].reasoning === 'think' && Array.isArray(path[0].childIds) ? 'PASS' : 'FAIL');

// ── 测试 3：saveSettings 透传 8 个参数 ─────────────────────────
svc.saveSettings({ apiKey:'k', baseUrl:'u', modelName:'m', maxTokens:1,
                   temperature:0.1, topP:0.2, systemPrompt:'p', webSearchEnabled:false });
console.log('T3 设置透传:', lastSettings && lastSettings.length === 8 && lastSettings[7] === false ? 'PASS' : `FAIL(${JSON.stringify(lastSettings)})`);

// ── 测试 4：normalizeError 收敛异常 ────────────────────────────
const cases = [
  ['字符串错误', svc.normalizeError('后端报错','兜底'), '后端报错'],
  ['Error 对象', svc.normalizeError(new Error('boom'),'兜底'), 'boom'],
  ['空值兜底', svc.normalizeError(undefined,'兜底'), '兜底'],
  ['空串兜底', svc.normalizeError('   ','兜底'), '兜底'],
];
const t4 = cases.every(([_, got, want]) => got === want);
console.log('T4 错误规范化:', t4 ? 'PASS' : 'FAIL ' + JSON.stringify(cases));

// ── 测试 5：withAI 捕获异常并提示 ───────────────────────────────
shown.length = 0;
const bad = svc.withAI(() => { throw '数据库炸了'; }, '兜底');
console.log('T5 异常收敛:', bad === undefined && shown[0] === '数据库炸了' ? 'PASS' : `FAIL(${JSON.stringify(shown)})`);
