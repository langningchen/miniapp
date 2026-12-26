// 导航定位与消息窗口化逻辑（与 aiNav.ts / ai.ts 保持一致）。
const ROLE = { USER: 0, ASSISTANT: 1, SYSTEM: 2 };

// —— 导航：点到助手回复时，落到该轮的用户提问 ——
function resolveTurnStart(messages, messageId) {
  const index = messages.findIndex((m) => m.id === messageId);
  if (index === -1) return messageId;
  for (let i = index; i >= 0; i--) {
    if (messages[i].role === ROLE.USER) return messages[i].id;
  }
  return messageId;
}

// —— 对话页：只渲染最近 N 轮 ——
function visibleWindow(all, visibleTurns) {
  if (visibleTurns <= 0) return all;
  let seen = 0, start = 0;
  for (let i = all.length - 1; i >= 0; i--) {
    if (all[i].role === ROLE.USER) {
      seen++;
      if (seen === visibleTurns) { start = i; break; }
    }
  }
  return start > 0 ? all.slice(start) : all;
}

let fail = 0;
const total = 34;
const ok = (name, cond, extra = '') => {
  console.log((cond ? 'PASS' : 'FAIL') + ' ' + name + (cond ? '' : ' ' + extra));
  if (!cond) fail++;
};

const convo = [
  { id: 's', role: ROLE.SYSTEM },
  { id: 'u1', role: ROLE.USER },
  { id: 'a1', role: ROLE.ASSISTANT },
  { id: 'u2', role: ROLE.USER },
  { id: 'a2', role: ROLE.ASSISTANT },
  { id: 'u3', role: ROLE.USER },
  { id: 'a3', role: ROLE.ASSISTANT },
];

// 导航定位
ok('点助手回复 -> 该轮提问', resolveTurnStart(convo, 'a2') === 'u2');
ok('点助手回复(最新) -> 该轮提问', resolveTurnStart(convo, 'a3') === 'u3');
ok('点用户消息 -> 原样', resolveTurnStart(convo, 'u1') === 'u1');
ok('点系统消息 -> 退回到自己', resolveTurnStart(convo, 's') === 's');
ok('未知 id -> 原样', resolveTurnStart(convo, 'nope') === 'nope');

// 窗口化
ok('3轮全部可见', visibleWindow(convo, 6).length === convo.length);
ok('只留最近1轮', visibleWindow(convo, 1).map(m => m.id).join(',') === 'u3,a3',
   visibleWindow(convo, 1).map(m => m.id).join(','));
ok('只留最近2轮', visibleWindow(convo, 2).map(m => m.id).join(',') === 'u2,a2,u3,a3',
   visibleWindow(convo, 2).map(m => m.id).join(','));
ok('窗口从用户消息开始', visibleWindow(convo, 2)[0].role === ROLE.USER);
ok('窗口不含系统消息', !visibleWindow(convo, 2).some(m => m.role === ROLE.SYSTEM));
ok('0 表示不限制', visibleWindow(convo, 0).length === convo.length);
ok('空对话不崩溃', visibleWindow([], 2).length === 0);

// —— 折叠摘要：把工具调用压成一行 ——
function thinkingSummary(message, parseCalls, TOOL_SEARCH) {
  const calls = parseCalls(message.toolCalls);
  const parts = [];
  const searches = calls.filter((c) => c.mark === TOOL_SEARCH);
  const others = calls.length - searches.length;
  if (searches.length > 0) {
    const first = searches[0].title || '联网搜索';
    const extra = searches.length > 1 ? ` 等${searches.length}次` : '';
    parts.push(`搜索「${first}」${extra}`);
  }
  if (others > 0) parts.push(`其他操作 ${others} 次`);
  if (message.reasoning) parts.push(`思考 ${message.reasoning.length} 字`);
  return parts.length ? parts.join(' · ') : '过程';
}

const SEARCH = 0;
const parse = (raw) => (raw ? JSON.parse(raw) : []);
ok('摘要只含搜索', thinkingSummary({ toolCalls: JSON.stringify([{mark:0,title:'北京天气'}]) }, parse, SEARCH) === '搜索「北京天气」');
ok('摘要含思考字数',
   thinkingSummary({ toolCalls: JSON.stringify([{mark:0,title:'x'}]), reasoning:'abcde' }, parse, SEARCH) === '搜索「x」 · 思考 5 字');
ok('多次搜索合并',
   thinkingSummary({ toolCalls: JSON.stringify([{mark:0,title:'a'},{mark:0,title:'b'}]) }, parse, SEARCH) === '搜索「a」 等2次');
ok('只有思考', thinkingSummary({ toolCalls:'', reasoning:'abcd' }, parse, SEARCH) === '思考 4 字');
ok('混合操作',
   thinkingSummary({ toolCalls: JSON.stringify([{mark:0,title:'a'},{mark:1,title:'p'}]) }, parse, SEARCH) === '搜索「a」 · 其他操作 1 次');

// —— 工具明细合并：只列前几条，其余合并 ——
// 以动作类型（mark）为去重键，与 ai.ts 的 toolSummaryLines 保持一致
function toolLines(items, limit = 3) {
  if (!items.length) return [];
  const lines = [], seen = new Set();
  for (const it of items) {
    const key = String(it.mark);
    if (seen.has(key)) continue;
    seen.add(key);
    lines.push(it.text);
    if (lines.length >= limit) break;
  }
  const hidden = items.length - lines.length;
  if (hidden > 0) lines.push(`…另有 ${hidden} 项操作`);
  return lines;
}

const mk = (n, mark, text) => Array.from({length:n}, (_,i)=>({mark, text: text + i}));

ok('12条同类调用压成2行', toolLines(mk(12, 1, '已打开 页面')) .length === 2,
   JSON.stringify(toolLines(mk(12, 1, '已打开 页面'))));
ok('不同动作各占一行',
   toolLines([{mark:0,text:'搜索 x'},{mark:1,text:'已打开 y'}]).length === 2);
ok('同类只留首条',
   toolLines([{mark:1,text:'已打开 A'},{mark:1,text:'已打开 B'}])[0] === '已打开 A');
ok('少于上限不加省略', toolLines([{mark:0,text:'搜索 a'}]).length === 1);
ok('空数组', toolLines([]).length === 0);

// —— 思考流：工具调用按 reasoningAt 穿插进推理文本 ——
function thinkingFlow(reasoning, calls, describe, folded = false) {
  const flow = [];
  if (!calls.length) { if (reasoning) flow.push({kind:'text', text:reasoning}); return flow; }
  // reasoningAt 决定插入位置（原生层按字符计数，与 slice 单位一致）
  const positioned = calls
    .map((c, i) => ({call:c, at: c.reasoningAt >= 0 ? c.reasoningAt : 0,
                     index:i, seq: c.order >= 0 ? c.order : i}))
    .sort((a,b) => (a.at - b.at) || (a.seq - b.seq) || (a.index - b.index));
  let cursor = 0;
  for (const item of positioned) {
    // 思考被折叠时，落在隐藏部分（含边界）的工具调用也一起折叠
    if (folded && item.at >= reasoning.length) continue;
    const cut = Math.min(reasoning.length, Math.max(item.at, cursor));
    if (cut > cursor) { flow.push({kind:'text', text:reasoning.slice(cursor, cut)}); cursor = cut; }
    flow.push({kind:'tool', text:describe(item.call)});
  }
  if (cursor < reasoning.length) flow.push({kind:'text', text:reasoning.slice(cursor)});
  return flow;
}
const desc = (c) => c.label;

ok('多条调用各自一行不合并',
   thinkingFlow('x', [{reasoningAt:0,label:'搜索 A'},{reasoningAt:0,label:'搜索 B'},{reasoningAt:0,label:'搜索 C'}], desc)
     .filter(i=>i.kind==='tool').length === 3);
ok('无工具时只有文本',
   JSON.stringify(thinkingFlow('只有思考', [], desc)) === JSON.stringify([{kind:'text',text:'只有思考'}]));

// 边界：验证插入位置本身是否正确，而不只是"不崩溃"
const r10 = '0123456789';
// 乱序输入必须按 reasoningAt 归位
ok('推理中途插入',
   JSON.stringify(thinkingFlow('甲乙丙丁', [{reasoningAt:2, label:'T'}], desc))
   === JSON.stringify([{kind:'text',text:'甲乙'},{kind:'tool',text:'T'},{kind:'text',text:'丙丁'}]));
ok('插在最前', thinkingFlow(r10, [{reasoningAt:0,label:'T'}], desc)[0].kind === 'tool');
ok('插在最后',
   (() => { const f = thinkingFlow(r10, [{reasoningAt:10,label:'T'}], desc);
            return f[0].kind==='text' && f[f.length-1].kind==='tool'; })());
ok('乱序输入按位置归位',
   (() => { const f = thinkingFlow(r10, [
       {reasoningAt:7, label:'后'}, {reasoningAt:2, label:'前'}], desc);
     const t = f.filter(i=>i.kind==='tool').map(i=>i.text);
     return t[0]==='前' && t[1]==='后'; })());
ok('同位置按 order 保持顺序',
   JSON.stringify(thinkingFlow(r10, [
       {reasoningAt:5,order:1,label:'B'},{reasoningAt:5,order:0,label:'A'}], desc)
     .filter(i=>i.kind==='tool').map(i=>i.text)) === JSON.stringify(['A','B']));
ok('同 order 保持原顺序',
   JSON.stringify(thinkingFlow(r10, [
       {order:5,label:'A'},{order:5,label:'B'}], desc)
     .filter(i=>i.kind==='tool').map(i=>i.text)) === JSON.stringify(['A','B']));
ok('缺 order 退回下标',
   JSON.stringify(thinkingFlow(r10, [
       {label:'X'},{label:'Y'}], desc).filter(i=>i.kind==='tool').map(i=>i.text))
   === JSON.stringify(['X','Y']));
ok('文本完整不丢字',
   (() => { const f = thinkingFlow(r10, [{order:0,label:'A'},{order:1,label:'B'}], desc);
            return f.filter(i=>i.kind==='text').map(i=>i.text).join('') === r10; })());
ok('思考为空时工具全在前面',
   (() => { const f = thinkingFlow('', [{order:0,label:'A'},{order:1,label:'B'}], desc);
     return f[0].kind === 'tool' && f[1].kind === 'tool'; })());

ok('推理为空仍列出工具',
   JSON.stringify(thinkingFlow('', [{reasoningAt:0, label:'T'}], desc))
   === JSON.stringify([{kind:'tool',text:'T'}]));

// —— 长思考折叠时隐藏区里的工具调用也一起折叠 ——
ok('折叠区内的工具一并隐藏',
   (() => { const f = thinkingFlow('01234', [
       {reasoningAt:2, label:'前'}, {reasoningAt:7, label:'后'}], desc, true);
     return JSON.stringify(f.filter(i=>i.kind==='tool').map(i=>i.text)) === JSON.stringify(['前']); })());
ok('折叠边界上的工具也隐藏',
   (() => { const f = thinkingFlow(r10, [{reasoningAt:10, label:'边界'}], desc, true);
     return f.every(i=>i.kind==='text') && f.map(i=>i.text).join('') === r10; })());
ok('展开后恢复隐藏区工具',
   (() => { const full = r10 + '后续推理';
     const f = thinkingFlow(full, [{reasoningAt:7, label:'后'}], desc, false);
     return f.filter(i=>i.kind==='tool').map(i=>i.text)[0] === '后'; })());

console.log('\n通过 ' + (total - fail) + '/' + total);
process.exit(fail ? 1 : 0);
