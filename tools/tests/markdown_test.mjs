// Markdown AST 与渲染模型测试。
// 参数：编译后的目录（包含 parser.js / render.js）。
import { createRequire } from 'node:module';
import { join } from 'node:path';

const require = createRequire(import.meta.url);

const dir = process.argv[2];
if (!dir) {
    console.log('FAIL 缺少编译目录');
    process.exit(1);
}
const { parseMarkdown } = require(join(dir, 'parser.js'));
const { renderMarkdown } = require(join(dir, 'render.js'));

let fail = 0;
const ok = (name, cond, extra = '') => {
    console.log((cond ? 'PASS' : 'FAIL') + ' ' + name + (cond ? '' : ' ' + extra));
    if (!cond) fail++;
};
const textOf = (nodes) => nodes.map((n) => n.type === 'text' ? n.text : '').join('');

// ── 块级 ──────────────────────────────────────────────────────
const md = [
    '# H1',
    '## H2',
    '### H3',
    '',
    '普通段落 **粗体** *斜体* ~~删除~~ `code` [链接](https://example.com)。',
    '',
    '- 一',
    '  - 一.A',
    '- 二',
    '',
    '1. 甲',
    '2. 乙',
    '',
    '- [x] 完成',
    '- [ ] 未完成',
    '',
    '> 引用 **加粗**',
    '',
    '```js',
    'const a = 1;',
    '```',
    '',
    '| A | B |',
    '| :--- | ---: |',
    '| 1 | 2 |',
    '',
    '---',
    '',
    '![图](https://example.com/a.png "标题")',
    '',
    'Setext',
    '======',
].join('\n');

const blocks = parseMarkdown(md);
ok('标题数量', blocks.filter((b) => b.type === 'heading').length === 4, JSON.stringify(blocks.map((b) => b.type)));
ok('H1 级别', blocks[0].type === 'heading' && blocks[0].level === 1);
ok('Setext 标题', blocks[blocks.length - 1].type === 'heading' && blocks[blocks.length - 1].level === 1,
    JSON.stringify(blocks[blocks.length - 1]));

const para = blocks.find((b) => b.type === 'paragraph');
ok('段落存在', !!para);
if (para) {
    const types = para.inlines.map((n) => n.type);
    ok('行内加粗', types.includes('strong'));
    ok('行内斜体', types.includes('em'));
    ok('行内删除线', types.includes('del'));
    ok('行内代码', types.includes('code'));
    ok('行内链接', types.includes('link'));
}

const list = blocks.filter((b) => b.type === 'list');
ok('三个列表', list.length === 3, String(list.length));
if (list[0]) {
    ok('无序列表', list[0].ordered === false && list[0].items.length === 2);
    ok('嵌套列表', list[0].items[0].children.length === 1 && list[0].items[0].children[0].type === 'list');
}
if (list[1]) ok('有序列表', list[1].ordered === true && list[1].start === 1);
if (list[2]) {
    ok('任务列表完成态', list[2].items[0].task === true && list[2].items[0].checked === true);
    ok('任务列表未完成态', list[2].items[1].task === true && list[2].items[1].checked === false);
}

const quote = blocks.find((b) => b.type === 'blockquote');
ok('引用块', !!quote && quote.children.length === 1);

const code = blocks.find((b) => b.type === 'code');
ok('代码块', !!code && code.lang === 'js' && code.text.includes('const a = 1'));

const table = blocks.find((b) => b.type === 'table');
ok('表格', !!table && table.header.length === 2 && table.rows.length === 1);
if (table) ok('表格对齐', table.align[0] === 'left' && table.align[1] === 'right', JSON.stringify(table.align));

ok('分隔线', blocks.some((b) => b.type === 'hr'));

const imagePara = blocks.find((b) => b.type === 'paragraph' && b.inlines.some((n) => n.type === 'image'));
ok('图片节点', !!imagePara);

// ── 渲染模型 ──────────────────────────────────────────────────
const rendered = renderMarkdown(md);
const h1 = rendered.find((b) => b.type === 'heading' && b.level === 1);
ok('渲染 H1', !!h1 && h1.runs[0].style.fontSize === '20px');

const rpara = rendered.find((b) => b.type === 'paragraph');
ok('渲染段落 run', !!rpara && rpara.runs.length >= 4, String(rpara && rpara.runs.length));
const boldRun = rpara && rpara.runs.find((r) => r.style.fontWeight === 'bold');
ok('渲染粗体样式', !!boldRun);
const linkRun = rpara && rpara.runs.find((r) => r.href);
ok('渲染链接 href', !!linkRun && linkRun.href === 'https://example.com');

const rlist = rendered.filter((b) => b.type === 'list');
ok('渲染列表 marker', !!rlist[0] && rlist[0].items[0].marker === '•');
ok('渲染有序 marker', !!rlist[1] && rlist[1].items[1].marker === '2.');
ok('渲染任务 marker', !!rlist[2] && rlist[2].items[0].marker === '[x]' && rlist[2].items[1].marker === '[ ]');

const rtable = rendered.find((b) => b.type === 'table');
ok('渲染表格', !!rtable && rtable.header[0][0].style.fontWeight === 'bold');
ok('渲染表格对齐', !!rtable && rtable.align[0] === 'left' && rtable.align[1] === 'right');

const rimage = rendered.find((b) => b.type === 'image');
ok('渲染图片块', !!rimage && rimage.alt === '图' && rimage.src.includes('a.png'));

// 合并相邻同样式 run，避免 richtext span 数量爆炸
const merged = renderMarkdown('a**b**c')[0];
ok('相邻同样式合并', merged.runs.length === 3, JSON.stringify(merged.runs));

// ── 裸链接 / 链接 URL / 嵌套引用 / 长列表 ────────────────────
{
    const inline = parseMarkdown('普通：https://example.com/path。')[0];
    ok('中文标点后的裸链接', inline.inlines.some((n) => n.type === 'link' && n.href === 'https://example.com/path'),
        JSON.stringify(inline.inlines));
}
{
    const renderedLink = renderMarkdown('[标签](https://example.com/x)')[0];
    const texts = renderedLink.runs.map((r) => r.text).join('');
    ok('链接后附带 URL', texts.includes('https://example.com/x'), texts);
}
{
    const nested = parseMarkdown('> 外层\n> > 内层\n> > - 引用里的列表')[0];
    const inner = nested.type === 'blockquote' ? nested.children.find((b) => b.type === 'blockquote') : null;
    ok('嵌套引用', !!inner && inner.children.length >= 1, JSON.stringify(nested));
}
{
    const longText = '这是一个非常长的列表项'.repeat(8);
    const longList = parseMarkdown('- ' + longText)[0];
    ok('超长列表项', longList.type === 'list' && longList.items[0].inlines.length > 0,
        JSON.stringify(longList).slice(0, 160));
}

// 长表格：短列 + 长列，长单元格内容必须完整保留（设备上验证会在单元格内换行）
{
    const longCell = '这是一个很长的单元格内容'.repeat(10);
    const tableMd = '| 短 | 长 |\n| :--- | :--- |\n| 短 | ' + longCell + ' |';
    const tb = parseMarkdown(tableMd).find((b) => b.type === 'table');
    ok('长表格解析', !!tb && tb.rows.length === 1 && tb.rows[0].length === 2);
    const rt = renderMarkdown(tableMd).find((b) => b.type === 'table');
    const cellText = rt && rt.rows[0][1].map((r) => r.text).join('');
    ok('长单元格内容完整', cellText === longCell, String(cellText && cellText.length));
}

// ── 表格列宽按内容缩放 ──────────────────────────────────────
{
    const md = '| 列 | 说明 |\n| :--- | :--- |\n| 短 | 这是一个非常长的单元格内容 |';
    const parsed = parseMarkdown(md).find((b) => b.type === 'table');
    ok('表格宽度估算', !!parsed && parsed.widths.length === 2 && parsed.widths[1] > parsed.widths[0],
        JSON.stringify(parsed && parsed.widths));

    const rendered2 = renderMarkdown(md).find((b) => b.type === 'table');
    ok('列宽按内容分配', !!rendered2 && rendered2.widths[1] > rendered2.widths[0] * 2,
        JSON.stringify(rendered2 && rendered2.widths));
    const total = rendered2.widths.reduce((a, b) => a + b, 0);
    ok('列宽之和接近可用宽度', Math.abs(total - 520) <= 2, String(total));
    ok('短列不小于下限', rendered2.widths[0] >= 40, String(rendered2.widths[0]));
}

// ── 代码高亮 ────────────────────────────────────────────────
{
    const md = '```js\n// 注释\nconst a = "文字";\nfunction f(x) { return x + 1; }\n```';
    const code = renderMarkdown(md).find((b) => b.type === 'code');
    ok('代码块带行', !!code && Array.isArray(code.lines) && code.lines.length === 3,
        String(code && code.lines && code.lines.length));
    const flat = code.lines.map((line) => line.map((r) => r.text).join('')).join('\n');
    ok('代码内容不丢字符', flat === '// 注释\nconst a = "文字";\nfunction f(x) { return x + 1; }', flat);

    const colors = new Set(code.lines.flat().map((r) => r.style.color));
    ok('关键字与注释上色', colors.size >= 3, JSON.stringify([...colors]));

    const py = renderMarkdown('```python\ndef f():\n    return 1\n```').find((b) => b.type === 'code');
    const pyText = py.lines.map((l) => l.map((r) => r.text).join('')).join('\n');
    ok('python 高亮保留内容', pyText === 'def f():\n    return 1', pyText);
    ok('python 关键字有颜色', py.lines[0].some((r) => r.style.color !== '#d4d4d4'));

    const plain = renderMarkdown('```text\n普通文本\n```').find((b) => b.type === 'code');
    ok('纯文本语言单色', plain.lines[0].every((r) => r.style.color === '#d4d4d4'));
}

process.exit(fail ? 1 : 0);
