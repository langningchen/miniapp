import { log } from '@clack/prompts';
import type { Plugin, RollupError } from 'rollup';
import { appinfo as appInfo } from '../libs/entry-shim.js';
import { share } from '../libs/entry-shim.js';

const JSAPI_RE = /^\$jsapi\/(.*)/;
// 由宿主框架在运行时提供的模块，编译期只保留引用。
const RUNTIME_MODULES = new Set(['vue', 'falcon-vue-render']);
const MODULE_NAME_RE = /^[0-9a-zA-Z_]+$/;

function formatError(err: RollupError): string {
  const lines: string[] = [`Build failed: ${err.message}`];
  if (err.plugin) lines.push(`  Plugin: ${err.plugin}`);
  if (err.id) lines.push(`  File: ${err.id}`);
  if (err.frame)
    lines.push(
      err.frame
        .split(/\r?\n/)
        .map((l) => `  ${l}`)
        .join('\n'),
    );
  if (err.stack)
    lines.push(
      err.stack
        .split('\n')
        .filter((l) => /^\s*at/.test(l))
        .map((l) => `  ${l}`)
        .join('\n'),
    );
  return lines.join('\n');
}

function falconModule(): Plugin {
  const internalModules = new Set<string>();

  return {
    name: 'aiot-falcon-module',

    resolveId(id, importer) {
      if (!importer) return null;
      if (JSAPI_RE.test(id)) return id;
      if (id.startsWith('.') || id.startsWith('/')) return null;

      // 框架注入的运行时依赖：保持外部引用，但不参与内置模块静态链接，
      // 否则 qjsc 会尝试在编译期解析它们。
      if (RUNTIME_MODULES.has(id)) return { id, external: true };

      internalModules.add(id);
      return { id, external: true };
    },

    load(id) {
      const match = JSAPI_RE.exec(id);
      if (!match) return null;

      const moduleName = match[1];
      if (moduleName && MODULE_NAME_RE.test(moduleName)) {
        return `export default $falcon.jsapi['${moduleName}']`;
      }

      log.error(`Invalid module name: ${moduleName}`);
      return `export default undefined`;
    },

    buildEnd(error) {
      if (error) {
        try {
          log.error(formatError(error));
        } catch {
          log.error(String(error));
        }
      }

      share.state.internalModules = [...internalModules];

      const deps = appInfo.getAppPackageInfo().dependencies ?? {};
      const externals = appInfo.getAppJsonInfo().options?.external ?? [];
      const required = [...internalModules].filter((m) => m in deps);
      const optional = [...internalModules].filter((m) => !(m in deps) && !externals.includes(m));

      if (required.length > 0) {
        const msg = `Please install the following dependencies: ${required.join(', ')}`;
        log.error(msg);
        throw new Error(msg);
      }
      if (optional.length > 0) {
        const msg = `The following modules are not found: ${optional.join(', ')}`;
        log.error(msg);
        throw new Error(msg);
      }
    },
  };
}

export default falconModule;
