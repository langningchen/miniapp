// 字数统计纯函数测试。直接 import TS：node 24 自带 --experimental-strip-types。
import { checkLength, countText, summarizeTextStats } from '../../src/utils/textStats.ts';

let fail = 0;
const ok = (name, cond, extra = '') => {
  console.log((cond ? 'PASS' : 'FAIL') + ' ' + name + (cond ? '' : ' ' + extra));
  if (!cond) fail++;
};

ok('空串', JSON.stringify(countText('')) === JSON.stringify({
  chars: 0, charsNoWhitespace: 0, cjk: 0, latinWords: 0, digits: 0, lines: 0, paragraphs: 0,
}));

const zh = countText('你好，世界！');
ok('中文按字计数', zh.chars === 6, JSON.stringify(zh));
ok('中文不含空白', zh.charsNoWhitespace === 6);
ok('汉字数', zh.cjk === 4, `cjk=${zh.cjk}`);
ok('单行单段', zh.lines === 1 && zh.paragraphs === 1);

const mixed = countText('Hello world 123');
ok('英文与数字', mixed.chars === 15 && mixed.charsNoWhitespace === 13, JSON.stringify(mixed));
ok('英文单词数', mixed.latinWords === 2, `words=${mixed.latinWords}`);
ok('数字字符数', mixed.digits === 3);

const multi = countText('第一段\n还有一行\n\n第二段');
ok('行数', multi.lines === 4, `lines=${multi.lines}`);
ok('段落数', multi.paragraphs === 2, `paragraphs=${multi.paragraphs}`);
ok('换行不计空白', multi.charsNoWhitespace === Array.from('第一段还有一行第二段').length);

const emoji = countText('😀a');
ok('代理对算一个字', emoji.chars === 2, `chars=${emoji.chars}`);
ok('emoji 不算空白', emoji.charsNoWhitespace === 2);
ok('emoji 不算汉字', emoji.cjk === 0);

// 摘要里的数字必须与 JSON 字段一致
const summary = summarizeTextStats(zh);
ok('摘要引用总字数', summary.includes('共 6 字'), summary);
ok('摘要引用汉字数', summary.includes('汉字 4 个'), summary);

// ── 字数上限/下限：模型写“50 字以内”时靠它自检 ──────────
const under = checkLength(zh, 10, null);
ok('上限内 fitsMax', under.fitsMax === true && under.overBy === 0, JSON.stringify(under));
const over = checkLength(zh, 4, null);
ok('超上限', over.fitsMax === false && over.overBy === 2, JSON.stringify(over));
const short = checkLength(zh, null, 10);
ok('不足下限', short.fitsMin === false && short.shortBy === 4, JSON.stringify(short));
const enough = checkLength(zh, null, 4);
ok('达到下限', enough.fitsMin === true && enough.shortBy === 0, JSON.stringify(enough));
const ignored = checkLength(zh, null, null);
ok('不传限制不产生字段', Object.keys(ignored).length === 0, JSON.stringify(ignored));

process.exit(fail ? 1 : 0);
