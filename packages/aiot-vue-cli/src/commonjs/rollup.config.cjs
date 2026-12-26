/**
 * rollup打包配置生成
 */
const fs = require('fs')
const path = require('path');

const { nodeResolve } = require('@rollup/plugin-node-resolve');
const typescript = require('@rollup/plugin-typescript').default ?? require('@rollup/plugin-typescript');
// @rollup/plugin-alias 6.x 只发布 ESM 入口；这里保留同名工厂，调用方按旧签名使用。
const alias = (options) => {
  try {
    return require('@rollup/plugin-alias').alias(options)
  } catch (e) {
    return { name: 'alias', resolveId(source) { for (const entry of options?.entries ?? []) { const find = typeof entry.find === 'string' ? entry.find : entry.find instanceof RegExp ? entry.find : null; if (typeof find === 'string' && (source === find || source.startsWith(find + '/'))) return entry.replacement + source.slice(find.length) } return null } }
  }
};
const replace = require('@rollup/plugin-replace');
const commonjs = require('@rollup/plugin-commonjs');
const { terser } = require('rollup-plugin-terser');
const pluginJson = require('@rollup/plugin-json');
const pluginVirtual = require('@rollup/plugin-virtual')

const info = require('./appinfo.cjs');

const pickDefault = (m) => (typeof m === 'function' ? m : m?.default);
const pluginVue = pickDefault(require('../rollup-plugins/falcon-vue.js'));
const styleJson = pickDefault(require('../rollup-plugins/style-json.js'));
const assetPlugin = pickDefault(require('../rollup-plugins/asset.js'));
const pluginImage = pickDefault(require('../rollup-plugins/image.js'));
const pluginApp = pickDefault(require('../rollup-plugins/app.js'));
const pluginFalconModule = pickDefault(require('../rollup-plugins/falcon-module.js'));
// const pluginVue = require('../rollup-plugins/vue');
// const pluginVue = require('rollup-plugin-vue');
const {getThemeImportSource, getMockApi} = require('./common.cjs')

function getManualChunks(inputs) {
  return function (id, manualChunks) {
    //暂时不用处理
  }
}

function generateCommonConfig(appMetaOptions, options) {
  let styleOpts = appMetaOptions.style || {}
  let mockSources = {}
  if (options.mock === true) {
    mockSources = getMockApi()
    for (let key of Object.keys(mockSources)) {
      mockSources[key] = fs.readFileSync(mockSources[key], 'utf8')
    }
  }
  const customAlias = []
  if (appMetaOptions.alias) {
    for (let key of Object.keys(appMetaOptions.alias)) {
      customAlias.push({find: key, replacement: path.resolve(info.getAppRoot(), appMetaOptions.alias[key])})
    }
  }
  const replaceValues = {}
  if (options.env) {
    for (const item of options.env) {
      const slist = item.split('=')
      if (slist.length === 1) {
        replaceValues[slist[0].trim()] = 'true'
      } else if (slist.length > 1) {
        replaceValues[slist[0].trim()] = JSON.stringify(slist[1].trim())
      }
    }
  }
  // vue 只提供 defineComponent 等编译期辅助：页面最终会打成 render 函数，
  // 运行时不需要 vue 模块。把它指到本地 shim 让 tree-shaking 能整体消除。
  // vue 只提供 defineComponent 等编译期辅助，页面最终会打成 render 函数，
  // 运行时不需要 vue 模块。直接在 transform 阶段把这类导入改写成恒等实现，
  // 产物里就不会留下任何 vue 引用（qjsc 与运行时也就不会去找该模块）。
  const VUE_HELPERS = ['defineComponent', 'ref', 'reactive', 'computed', 'watch'];
  const vueRuntimeShim = {
    name: 'aiot-vue-runtime-shim',
    transform(code, id) {
      if (!/\.[jt]sx?$/.test(id) || !/from\s+['"]vue['"]/.test(code))
        return null;
      let output = code;
      for (const helper of VUE_HELPERS) {
        // 具名导入 -> 本地恒等实现
        output = output.replace(
          new RegExp(`import\\s*\\{[^}]*\\b${helper}\\b[^}]*\\}\\s*from\\s*['"]vue['"];?`, 'g'),
          `const ${helper} = (options) => options;`,
        );
      }
      // 其余 vue 导入（默认导入、剩余具名项）在打包期无害但运行期会缺模块，
      // 统一替换成空对象以保证没有悬空引用。
      output = output.replace(/import\s+[^;]*?from\s*['"]vue['"];?/g, 'const __vueRuntime = {};');
      return output === code ? null : { code: output, map: null };
    },
  };

  const input = {
    external: ['falcon-vue-render'],
    treeshake: {
      preset: 'smallest',
    },
    plugins: [
      pluginVirtual({
        ...getThemeImportSource(styleOpts),
        ...mockSources,
      }),
      vueRuntimeShim,
      nodeResolve(),
      commonjs(),
      pluginApp(),
      pluginImage(),
      assetPlugin(),
      styleJson(appMetaOptions, info.getAppRoot()),
      pluginJson(),
      // 页面与工具模块是 TypeScript 源码，交给 tsc 转译后再进入 Rollup。
      typescript({
        noEmitOnError: false,
        noForceEmit: false,
        sourceMap: false,
        declaration: false,
        inlineSources: false,
        compilerOptions: { target: 'es2020', module: 'esnext', moduleResolution: 'node', allowJs: true, isolatedModules: true, strict: false, noEmit: false, outDir: info.getFalconBuildDir(), typeRoots: [path.resolve(info.getAppRoot(), 'src/@types')], types: [] },
        include: [path.resolve(info.getAppRoot(), 'src/**/*.ts').replace(/\\/g, '/')],
        exclude: ['**/node_modules/**', '**/jsapi/**', '**/packages/**', '**/.falcon*/**', '**/dist/**'],
      }),
      pluginVue(),  //{ template: { optimizeSSR: false }, needMap: false, css: true }
      alias({
        entries: [
          { find: '@', replacement: path.resolve(info.getAppRoot(), 'src') },
          ...customAlias,
        ]
      }),
      replace({
        values: replaceValues,
        preventAssignment: true,
      }),

      pluginFalconModule() //把模块的插件放在最后,上面无法解析的import内容交给模块解析插件
    ]
  }

  const output = {
    format: 'es',
    dir: info.getFalconBuildDir(),
    exports: 'auto',
    assetFileNames: "assets/[name][extname]"
  }

  return { input, output }
}

module.exports = async function getConfig(options) {
  const appMeta = info.getAppMeta();
  const appMetaOptions = appMeta.options || {}

  const { input, output } = generateCommonConfig(appMetaOptions, options);

  input.input = info.getInputs();
  output.manualChunks = getManualChunks(input.input);

  if (options.minify) {
    input.plugins.push(terser());
  }

  return {
    input,
    output
  };
};

module.exports.generateCommonConfig = generateCommonConfig;
