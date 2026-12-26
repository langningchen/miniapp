import { existsSync } from 'node:fs';
import { cp, readFile, writeFile } from 'node:fs/promises';
import { resolve } from 'node:path';
import { spinner } from '@clack/prompts';
import { rollup as _rollup } from 'rollup';
import { appinfo } from '../libs/entry-shim.js';
import { getConfig } from '../libs/rollup-config-bridge.js';
import { share } from '../libs/entry-shim.js';
import type { BuildOptions } from '../libs/entry-shim.js';

export const build = async (opt: BuildOptions) => {
  const s = spinner();
  s.start('Building...');
  const options = await getConfig(opt);

  s.message('Bundling...');
  const appBundle = await _rollup(options.input);

  s.message('Writing bundle...');
  await appBundle.write(options.output);
  // 把关键帧写回应用入口供下一次构建打包。之前是直接 appendFile，导致每次构建
  // 都往 src/app.js 追加一行，源码和打包体积无限增长；这里先清掉旧行再写入本
  // 次的结果。
  const entryFile = appinfo.getAppEntryFile();
  const entrySource = await readFile(entryFile, 'utf8');
  const cleanedSource = entrySource.replace(/^\$falcon\.__KEYFRAMES = .*;\r?\n?/gm, '').trimEnd();
  await writeFile(
    entryFile,
    `${cleanedSource}\n$falcon.__KEYFRAMES = ${JSON.stringify(share.state.keyframes)};\n`,
  );

  s.message('Copying additional files...');
  await copyDir('libs');
  await copyDir('jsworkers');
  await copyDir('assets');

  s.stop('Build completed');
};

const copyDir = async (dirName: string) => {
  const src = resolve(appinfo.getAppRoot(), dirName);
  const dst = resolve(appinfo.getFalconBuildDir(), dirName);
  if (existsSync(src)) await cp(src, dst, { recursive: true });
};
