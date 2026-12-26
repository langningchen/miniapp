import { readdirSync, unlinkSync } from 'node:fs';
import { extname, resolve as pathResolve } from 'node:path';
import { progress } from '@clack/prompts';
import { compileJs as qjsCompile } from 'aiot-qjsc-tool/libs/qjsc.js';
import { appinfo } from '../libs/entry-shim.js';


// 这些模块由打包阶段内联或由 falcon 运行时注入，不需要 qjsc 的 -M 声明。
const INLINED_MODULES = new Set(['vue', 'falcon-vue-render']);

export default async function compileAll(internalModules: string[]): Promise<void> {
  const buildDir = appinfo.getFalconBuildDir();
  const files = (readdirSync(buildDir, { recursive: true }) as string[])
    .map((f) => pathResolve(buildDir, f))
    .filter((f) => extname(f) === '.js');

  const progressBar = progress({ size: files.length });
  progressBar.start(`Compiling ${files.length} JS files...`);

  const compiled: string[] = [];
  for (const inputFile of files) {
    const outputFile = `${inputFile}.bin`;
    const success = await qjsCompile(inputFile, outputFile, {
      version: '20200705',
      bigNum: false,
      module: true,
      // 已由 bundle 内联的辅助模块不再声明为内置 C 模块；否则字节码会在运行时
      // 去找并不存在的模块，表现为页面黑屏并报 "could not load module filename"。
      internal: internalModules.filter((name) => !INLINED_MODULES.has(name)),
    });

    if (!success) {
      progressBar.stop();
      throw new Error(`Failed to compile ${inputFile}`);
    }

    compiled.push(inputFile);
    progressBar.advance(1, `Compiled ${inputFile} to ${outputFile}`);
  }
  progressBar.message(`Cleaning up...`);
  compiled.forEach((f) => {
    unlinkSync(f);
  });
  progressBar.stop(`Compiled`);
}
