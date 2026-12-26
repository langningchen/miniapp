// 屏幕分辨率适配（560x170 -> 640x172）纯逻辑测试。
// 参数：编译后的目录（包含 viewport.js）。
import { createRequire } from 'node:module';
import { join } from 'node:path';

const require = createRequire(import.meta.url);
const dir = process.argv[2];
if (!dir) {
    console.log('FAIL 缺少编译目录');
    process.exit(1);
}
const v = require(join(dir, 'viewport.js'));

let fail = 0;
const ok = (name, cond, extra = '') => {
    console.log((cond ? 'PASS' : 'FAIL ') + name + (cond ? '' : ' ' + extra));
    if (!cond) fail++;
};
const eq = (a, b) => JSON.stringify(a) === JSON.stringify(b);

function withEnv(env, fn) {
    globalThis.$falcon = env ? { env } : undefined;
    globalThis.WXEnvironment = undefined;
    try {
        return fn();
    } finally {
        globalThis.$falcon = undefined;
        globalThis.WXEnvironment = undefined;
    }
}

// ── 视口宽度来源与 560 兜底 ──────────────────────────────────
withEnv(null, () => {
    ok('无 env 兜底 560x170', eq(v.getViewportSize(), { width: 560, height: 170 }), JSON.stringify(v.getViewportSize()));
    const c = v.getColorPickerLayout();
    ok('560 取色器偏移 0', c.offset === 0, JSON.stringify(c));
    ok('560 取色器原坐标 216/360/382/216', c.left === 216 && c.labelLeft === 360 && c.inputLeft === 382 && c.alphaLeft === 216, JSON.stringify(c));
    ok('560 取色容器 boxLeft=211 boxTop=16', c.boxLeft === 211 && c.boxTop === 16, JSON.stringify(c));
    ok('560 画布不偏移 0,0', v.getBaseCanvasLeft() === 0 && v.getBaseCanvasTop() === 0);
    ok('560 readPortraitAware 不换序', eq(withEnv({ deviceWidth: 560, deviceHeight: 170 }, () => v.getViewportSize()), { width: 560, height: 170 }));
});

// ── Y09 640x172 ─────────────────────────────────────────────
withEnv({ deviceWidth: 640, deviceHeight: 172 }, () => {
    ok('Y09 视口 640x172', eq(v.getViewportSize(), { width: 640, height: 172 }), JSON.stringify(v.getViewportSize()));
    const c = v.getColorPickerLayout();
    ok('640 取色器整体居中偏移 93', c.offset === 93, JSON.stringify(c));
    ok('640 取色器 309/453/475/309', c.left === 309 && c.labelLeft === 453 && c.inputLeft === 475 && c.alphaLeft === 309, JSON.stringify(c));
    ok('640 取色容器 boxLeft=304 boxTop=16', c.boxLeft === 304 && c.boxTop === 16, JSON.stringify(c));
    ok('640 528 画布居中 56,1', v.getBaseCanvasLeft() === 56 && v.getBaseCanvasTop() === 1, v.getBaseCanvasLeft() + ',' + v.getBaseCanvasTop());

    // 绝对坐标与局部坐标两种 touch 坐标约定都能解析到方形局部坐标
    ok('640 绝对坐标 (370,80)->(61,59)', eq(v.resolveColorSquarePoint(370, 80, c), { x: 61, y: 59 }), JSON.stringify(v.resolveColorSquarePoint(370, 80, c)));
    ok('640 局部坐标 (69,69)->(64,64)', eq(v.resolveColorSquarePoint(69, 69, c), { x: 64, y: 64 }), JSON.stringify(v.resolveColorSquarePoint(69, 69, c)));
    ok('640 局部边界 (0,0)->(0,0)', eq(v.resolveColorSquarePoint(0, 0, c), { x: 0, y: 0 }), JSON.stringify(v.resolveColorSquarePoint(0, 0, c)));
    ok('640 局部边界 (138,138)->(128,128)', eq(v.resolveColorSquarePoint(138, 138, c), { x: 128, y: 128 }), JSON.stringify(v.resolveColorSquarePoint(138, 138, c)));
    ok('640 方形外 (200,100)->null', v.resolveColorSquarePoint(200, 100, c) === null, JSON.stringify(v.resolveColorSquarePoint(200, 100, c)));
    ok('640 方形外 (500,80)->null', v.resolveColorSquarePoint(500, 80, c) === null, JSON.stringify(v.resolveColorSquarePoint(500, 80, c)));
});

withEnv({ deviceWidth: 560, deviceHeight: 170 }, () => {
    const c = v.getColorPickerLayout();
    ok('560 绝对坐标 (280,80)->(64,59)', eq(v.resolveColorSquarePoint(280, 80, c), { x: 64, y: 59 }), JSON.stringify(v.resolveColorSquarePoint(280, 80, c)));
    ok('560 局部坐标 (69,69)->(64,64)', eq(v.resolveColorSquarePoint(69, 69, c), { x: 64, y: 64 }));
    ok('560 局部边界 (0,0)->(0,0)', eq(v.resolveColorSquarePoint(0, 0, c), { x: 0, y: 0 }));
    ok('560 局部边界 (138,138)->(128,128)', eq(v.resolveColorSquarePoint(138, 138, c), { x: 128, y: 128 }));
    ok('560 容器外 (139,10)->null', v.resolveColorSquarePoint(139, 10, c) === null);
    ok('560 方形外 (100,160)->null', v.resolveColorSquarePoint(100, 160, c) === null, JSON.stringify(v.resolveColorSquarePoint(100, 160, c)));
});

// ── 旋转 / 异常 env 兜底 ────────────────────────────────────
ok('竖屏 170x560 归一到 560x170', eq(withEnv({ deviceWidth: 170, deviceHeight: 560 }, () => v.getViewportSize()), { width: 560, height: 170 }));
ok('竖屏 172x640 归一到 640x172', eq(withEnv({ deviceWidth: 172, deviceHeight: 640 }, () => v.getViewportSize()), { width: 640, height: 172 }));
ok('物理 fb 172x1120 不误当视口', eq(withEnv({ deviceWidth: 172, deviceHeight: 1120 }, () => v.getViewportSize()), { width: 560, height: 170 }));
ok('字符串宽度 640x172', eq(withEnv({ deviceWidth: '640', deviceHeight: '172' }, () => v.getViewportSize()), { width: 640, height: 172 }));

// WXEnvironment 兜底
globalThis.$falcon = undefined;
globalThis.WXEnvironment = { deviceWidth: 640, deviceHeight: 172 };
ok('WXEnvironment 兜底 640x172', eq(v.getViewportSize(), { width: 640, height: 172 }), JSON.stringify(v.getViewportSize()));
globalThis.WXEnvironment = undefined;

// ── 画板坐标 clamp（528x170）────────────────────────────────
ok('画板 clamp 左下溢', eq(v.clampCanvasPoint(-5, 200), { x: 0, y: 170 }), JSON.stringify(v.clampCanvasPoint(-5, 200)));
ok('画板 clamp 右上溢', eq(v.clampCanvasPoint(600, -3), { x: 528, y: 0 }), JSON.stringify(v.clampCanvasPoint(600, -3)));
ok('画板内部坐标不变', eq(v.clampCanvasPoint(100, 50), { x: 100, y: 50 }));
ok('画板边界坐标不变', eq(v.clampCanvasPoint(528, 170), { x: 528, y: 170 }));

if (fail) {
    console.log('FAILED ' + fail);
    process.exit(1);
}
console.log('ALL UI ADAPT TESTS PASSED');
