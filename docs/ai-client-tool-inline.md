# AI 客户端工具（count_text）内联到思考流

## 现象

模型调用 `count_text`（统计字数）后，思考过程被割裂成两条 assistant 消息：第一段是调用前的思考 + 工具行，第二段是拿到 tool_result 后的续答，界面上出现两个思考折叠区和两个气泡。服务端 `deepseek_web_search` 不会这样，因为它一直在同一条流里。

## 根因

- 客户端工具走 `assistant(tool_use) -> user(tool_result) -> assistant` 往返：第一轮流以 `stop_reason=tool_use` 结束后，`AI::submitToolResults()` 把 tool_result 追加到当前 assistant 节点的 `rawBlocks` 转录里。
- 前端 `submitToolResultsAndContinue()` 随后再次调用 `generateResponse()`；原生层按普通新一轮处理，在 `currentNodeId`（即上一轮 assistant 节点）下新建了一条 assistant 节点，导致思考和正文分到两条消息。
- 即使原生层复用节点，前端 `generateResponse()` 开头会把流式状态清空为 `emptyStream()`；`messages()` 在流式期间用流式状态覆盖最后一条消息，会让第一段思考/工具行在续答期间消失。

## 修复

- 原生层在 `generateResponse()` 开头判断当前节点是否是「等待客户端工具续答的 assistant」：节点角色为 assistant，且 `raw_blocks` 是 transcript 对象、最后一条消息 role=user（tool_result）。
- 续答时沿用该节点 `assistantNodeId`，预加载已有的 `content/reasoning/toolCalls/citations`，`responseStarted=true`，工具 step 从已有最大值继续；结束时把本轮 `rawContentBlocks` 作为新的 assistant 消息追加到 transcript 的 `messages` 末尾，而不是覆盖整个 `raw_blocks`。
- 这样 `reasoningAt` 仍是累计思考字数，前端 `thinkingFlow()` 自然把工具行插在两段思考之间；多次工具调用也会一直累加在同一节点。
- 前端 `submitToolResultsAndContinue()` 用 `generateResponse(true)` 续答：从最后一条 assistant 节点初始化 `stream.content/reasoning/tools`，再接住原生增量事件。

## 验证与注意

- 已有历史里被拆成两条的旧消息不会自动合并；只影响新生成的续答。
- `raw_blocks` 必须保留每条 assistant 消息的 thinking signature 与 tool_use/tool_result 配对，续答后仍由 `BuiltinTools::replayMessages()` 逐条回放。

## 续答期间界面不跳动

- 自动工具（`count_text` 等）的往返在 `generateResponse()` 的同一个循环里完成，全程保持 `isStreaming=true`；不要在每轮结束先置 false、续答再置 true，否则思考折叠区会先收起再展开，e-ink 上表现为突然 Shift。
- 流式首包到达时用 `getCurrentPath()` 把原生刚建好的 assistant 节点读进来并记下真实节点 id（`attachStreamingNode()`）。否则首轮用占位 id，续答/收尾刷新后 id 变化，`expandedThinking` 中记录的手动折叠状态会丢失并重新展开。
- 生成中的当前助手消息默认展开，不再检查 `content` 是否为空；正文开始流式时不再把思考区折叠。历史消息仍默认收起。
- 思考超过 `REASONING_CHUNK` 被截断时，`buildThinkingFlow()` 中 `reasoningAt` 落在隐藏尾段（含截断边界）的工具行也一起隐藏，点“展开全部”后再显示；不要把这些工具行统一堆在已显示文本末尾。
