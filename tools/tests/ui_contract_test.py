"""对话页 UI 契约：所有交互入口都必须存在。"""
import sys

html = open('src/pages/ai/ai.vue', encoding='utf-8').read()

CHECKS = {
    '编辑用户消息': 'editUserMessage(' in html,
    '重新生成': 'regenerateMessage(' in html,
    '切换变体左': 'switchVariant(message.id, -1)' in html,
    '切换变体右': 'switchVariant(message.id, 1)' in html,
    '变体计数': 'getVariantInfo(' in html,
    '进入历史': 'openHistory' in html,
    '进入导航': 'openMessageNavigation' in html,
    '进入设置': 'openSettings' in html,
    '发送消息': 'sendMessage(' in html,
    '停止生成': 'stopGeneration' in html,
    '思考折叠': 'toggleThinking(' in html,
    '思考正文分界': 'divider' in html,
    '分界无文字': '>回答<' not in html,
    '加载更早': 'loadEarlier' in html,
    '正文折叠': 'displayedContent(' in html,
    '助手正文用 Markdown 渲染': 'markdown-view' in html,
    '用户消息仍是纯文本': 'msg-plain' in html,
    '思考折叠内容': 'thinkingFlow(' in html and 'thinking-body' in html,
    '工具调用行': 'thinkingFlow(' in html,
    '工具随思考折叠': 'hasThinkingArea(' in html,
    '折叠摘要': 'thinkingSummary(' in html,
    '提问面板其他入口': 'startAskAnswer' in html and 'ask-other-btn' in html and '其他' in html,
    '提问面板无跳过按钮': 'skipAskUser' not in html,
}

fail = 0
for name, ok in CHECKS.items():
    print(('PASS' if ok else 'FAIL'), name)
    if not ok:
        fail += 1
print()
print(f'通过 {len(CHECKS)-fail}/{len(CHECKS)}')
sys.exit(1 if fail else 0)
