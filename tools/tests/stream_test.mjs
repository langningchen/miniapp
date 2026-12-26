// 复刻 ai.ts 的 displayMessages / isThinkingExpanded 逻辑做单元验证
const ROLE = { USER: 0, ASSISTANT: 1, SYSTEM: 2 };
const STOP = { NONE: 6 };

function makeDisplay(messages, stream, isStreaming) {
  let list = messages.map(m => ({ ...m, childIds: [...(m.childIds||[])] }));
  if (!isStreaming) return list;
  const hasStream = !!(stream.content || stream.reasoning);
  if (!hasStream) return list;
  const last = list[list.length - 1];
  if (last && last.role === ROLE.ASSISTANT) {
    last.content = stream.content;
    last.reasoning = stream.reasoning;
    return list;
  }
  return [...list, {
    id: stream.nodeId || 'ph', role: ROLE.ASSISTANT,
    content: stream.content, reasoning: stream.reasoning,
    parentId: last ? last.id : '', childIds: [], timestamp: '0', stopReason: STOP.NONE,
  }];
}

function isExpanded(msg, explicit, isStreaming, isActive) {
  const v = explicit[msg.id];
  if (v !== undefined) return v;
  return isStreaming && isActive;
}

let fail = 0;
const ok = (name, cond) => { console.log((cond?'PASS':'FAIL')+' '+name); if(!cond) fail++; };

// T1: 流式增量叠到已有的末尾助手节点（不新增节点）
{
  const msgs = [{ id:'u1', role:ROLE.USER, content:'hi', childIds:[] },
                { id:'a1', role:ROLE.ASSISTANT, content:'', reasoning:'', childIds:[] }];
  const out = makeDisplay(msgs, { content:'答案', reasoning:'思考', nodeId:'a1' }, true);
  ok('T1 追加到末尾助手节点', out.length===2 && out[1].content==='答案' && out[1].reasoning==='思考');
}

// T2: 末尾是用户消息时补占位节点
{
  const msgs = [{ id:'u1', role:ROLE.USER, content:'hi', childIds:[] }];
  const out = makeDisplay(msgs, { content:'a', reasoning:'', nodeId:'p1' }, true);
  ok('T2 补占位助手节点', out.length===2 && out[1].role===ROLE.ASSISTANT && out[1].parentId==='u1');
}

// T3: 无增量时不添加空节点
{
  const msgs = [{ id:'u1', role:ROLE.USER, content:'hi', childIds:[] }];
  const out = makeDisplay(msgs, { content:'', reasoning:'', nodeId:'' }, true);
  ok('T3 无增量不造空节点', out.length===1);
}

// T4: 非流式状态下不被增量污染
{
  const msgs = [{ id:'a1', role:ROLE.ASSISTANT, content:'旧', reasoning:'r', childIds:[] }];
  const out = makeDisplay(msgs, { content:'新', reasoning:'x', nodeId:'a1' }, false);
  ok('T4 非流式不覆盖', out[0].content==='旧');
}

// T5: 生成中的当前消息 -> 默认展开（不依赖正文是否为空）
ok('T5 生成中默认展开', isExpanded({id:'a',content:'',reasoning:'t'}, {}, true, true)===true);
ok('T5b 生成中已有正文仍展开', isExpanded({id:'a',content:'答案',reasoning:'t'}, {}, true, true)===true);
ok('T5c 非当前消息在生成时不展开', isExpanded({id:'old',content:'旧',reasoning:'t'}, {}, true, false)===false);

// T6: 历史消息默认收起
ok('T6 历史默认收起', isExpanded({id:'a',content:'答案',reasoning:'t'}, {}, false, false)===false);

// T7: 用户显式展开优先于默认
ok('T7 显式状态优先', isExpanded({id:'a',content:'答案',reasoning:'t'}, {a:true}, false, false)===true);

// T8: 显式收起优先于生成中
ok('T8 显式收起优先', isExpanded({id:'a',content:'',reasoning:'t'}, {a:false}, true, true)===false);

// T9: 工具续答多轮期间 isStreaming 不翻转，思考区保持展开
{
  const states = [
    { content:'', reasoning:'工具前思考' },
    { content:'', reasoning:'工具前思考\n工具后思考' },
    { content:'答案', reasoning:'工具前思考\n工具后思考' },
  ];
  ok('T9 工具续答全程不折叠', states.every(s => isExpanded({id:'a', ...s}, {}, true, true) === true));
}

// T10: 追问面板待回答时，底部输入默认按新消息处理；点“其他”后才作为回答
{
  const routeAskInput = (hasAsk, answerMode) => (hasAsk && answerMode) ? 'answer' : 'new';
  ok('T10 忽略提问直接发新消息', routeAskInput(true, false) === 'new');
  ok('T10b 点其他后输入作为回答', routeAskInput(true, true) === 'answer');
  ok('T10c 没有提问时输入为新消息', routeAskInput(false, false) === 'new');
}

// T11: 对话 id 变化时才清理旧对话的界面状态
{
  const shouldResetConversation = (previous, current) => !!current && current !== previous;
  ok('T11 新建/切换对话清理旧状态', shouldResetConversation('a', 'b') === true);
  ok('T11b 同一对话返回不清理', shouldResetConversation('a', 'a') === false);
}

process.exit(fail ? 1 : 0);
