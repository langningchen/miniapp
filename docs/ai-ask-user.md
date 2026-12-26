# AI 追问（ask_user）交互约定

## 追问回答气泡

- 追问回答是独立的用户节点（`role=user` 且带 `toolCalls`），界面仍用 `isAskAnswer()` 识别并保留绿色背景与普通用户消息区分。
- 字体、行高、内边距与最大宽度必须和普通用户消息一致（16px / 20px / 3px 7px / 88%），不要用固定 `max-width: 150px` 或 14px 字号，否则回复会显得又小又窄。

## 忽略提问直接发新消息

- 有待回答的 `ask_user` 时，底部输入框默认是**新消息**：发送后收起提问面板并正常 `addUserMessage()`，不能调用 `submitAskUser()` 把它当答案。
- 历史里上一轮 assistant 的 `tool_use` 没有对应 `tool_result` 时，原生 `BuiltinTools::repairToolUsePairs()` 会补上“用户未作答，直接开始了新的请求。”并把新用户文本保留在同一条 user 消息里，所以不会 400。
- 只有显式交互才回传回答：点选项，或点追问面板选项右下角的“其他”按钮唤起键盘后发送自由文本（`askAnswerMode=true`）。不再提供“跳过”按钮。

## 切换/新建对话

- AI 页在 `show` 时读取 `AI.getCurrentConversationId()`；对话 id 变化说明从历史页新建或切换了对话，必须调用 `resetConversationState()` 清掉上一对话的 `askUser`、`askAnswerMode`、`askUserSelected`、pending 工具队列、流式状态、展开态和滚动窗口，否则旧对话的追问问答面板会留在新对话里。
