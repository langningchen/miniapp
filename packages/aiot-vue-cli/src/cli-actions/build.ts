import { existsSync } from 'node:fs';
import { mkdir, rm } from 'node:fs/promises';
import { build } from '../steps/build.js';
import { generate } from '../steps/manifest.js';
import { pack } from '../steps/pack.js';
import qjscAll from '../steps/qjsc.js';
import { appinfo } from '../libs/entry-shim.js';
import { share } from '../libs/entry-shim.js';
import type { BuildOptions } from '../libs/entry-shim.js';

export const deviceBuild = async ({ mock, env }: BuildOptions) => {
  const falconBuildDir = appinfo.getFalconBuildDir();
  await rm(falconBuildDir, { recursive: true, force: true });
  await mkdir(falconBuildDir);

  const tmpFileDir = appinfo.getBuildTempFileDir();
  await rm(tmpFileDir, { recursive: true, force: true });
  await mkdir(tmpFileDir);

  const amrFile = appinfo.getAmrPath();
  if (existsSync(amrFile)) await rm(amrFile);

  await build({ mock, env });
  await qjscAll(share.state.internalModules || []);
  await generate();
  await pack();
};
