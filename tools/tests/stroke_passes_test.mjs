// 半透明笔迹分段纯逻辑测试。直接 import TS：node 24 自带 --experimental-strip-types。
import { appendStrokePoint, createStrokePassState, splitStrokePasses } from '../../src/utils/strokePasses.ts';

let fail = 0;
const ok = (name, cond, extra = '') => {
  console.log((cond ? 'PASS' : 'FAIL') + ' ' + name + (cond ? '' : ' ' + extra));
  if (!cond) fail++;
};

function linePoints(x0, x1, step) {
  const pts = [];
  const dir = x1 >= x0 ? 1 : -1;
  for (let x = x0; dir > 0 ? x <= x1 : x >= x1; x += dir * step) pts.push({ x, y: 50 });
  return pts;
}

// 直线采样密集（1.2px）不能误判成重访。
const straight = linePoints(0, 120, 1.2);
ok('直线只有一段', splitStrokePasses(straight, 4).length === 1, 'passes=' + splitStrokePasses(straight, 4).length);

// 长线段（单步大于排除距离）不能把起点自己误判成重访。
const sparse = [{ x: 0, y: 50 }, { x: 40, y: 50 }, { x: 80, y: 50 }, { x: 120, y: 50 }];
ok('稀疏直线只有一段', splitStrokePasses(sparse, 4).length === 1, 'passes=' + splitStrokePasses(sparse, 4).length);
const sparseThick = [{ x: 0, y: 50 }, { x: 60, y: 50 }, { x: 120, y: 50 }];
ok('粗笔稀疏直线只有一段', splitStrokePasses(sparseThick, 32).length === 1, 'passes=' + splitStrokePasses(sparseThick, 32).length);

// 一笔内沿原路返回：返回的一段应另起一段，从而叠加颜色。
const back = [...linePoints(0, 100, 2), ...linePoints(100, 0, 2)];
const backPasses = splitStrokePasses(back, 6);
ok('来回涂会分段', backPasses.length >= 2, 'passes=' + backPasses.length);
ok('分段覆盖完整', backPasses.reduce((n, p) => n + p.length, 0) >= back.length, 'total=' + backPasses.reduce((n, p) => n + p.length, 0) + '/' + back.length);
ok('段间切点共用', backPasses[0][backPasses[0].length - 1].x === backPasses[1][0].x
  && backPasses[0][backPasses[0].length - 1].y === backPasses[1][0].y, 'cut mismatch');
const cut = backPasses[0][backPasses[0].length - 1];
ok('切点落在原线段上', Math.abs(cut.y - 50) < 1e-6 && cut.x >= 0 && cut.x <= 100, JSON.stringify(cut));

// 同一方向绕圈两遍：第二圈应另起一段。
const circle = [];
for (let round = 0; round < 2; round++) {
  for (let i = 0; i < 80; i++) {
    const a = (i / 80) * Math.PI * 2;
    circle.push({ x: 100 + Math.cos(a) * 40, y: 80 + Math.sin(a) * 40 });
  }
}
ok('同向绕两圈会分段', splitStrokePasses(circle, 6).length >= 2, 'passes=' + splitStrokePasses(circle, 6).length);

// 十字交叉：交叉点附近应另起一段。
const cross = [];
for (let x = 0; x <= 100; x += 2) cross.push({ x, y: 50 });
for (let y = 0; y <= 100; y += 2) cross.push({ x: 50, y });
ok('折返成十字会分段', splitStrokePasses(cross, 4).length >= 2, 'passes=' + splitStrokePasses(cross, 4).length);

// 单点与空输入边界。
ok('单点一段', splitStrokePasses([{ x: 1, y: 2 }], 4).length === 1);
ok('空输入无段', splitStrokePasses([], 4).length === 0);

// 增量追加与整条切分结果一致。
const pts = back;
const state = createStrokePassState([pts[0]], 6);
let splits = 0;
for (let i = 1; i < pts.length; i++) if (appendStrokePoint(state, pts[i])) splits++;
const full = splitStrokePasses(pts, 6);
ok('增量与整条一致', state.passes.length === full.length && splits === full.length - 1, 'inc=' + state.passes.length + ' full=' + full.length + ' splits=' + splits);

if (fail) {
  console.log('FAILED ' + fail);
  process.exit(1);
}
console.log('ALL STROKE PASS TESTS PASSED');
