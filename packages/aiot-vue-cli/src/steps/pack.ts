import { createWriteStream, readdirSync } from 'node:fs';
import { resolve as pathResolve } from 'node:path';
import { pipeline } from 'node:stream/promises';
import { log } from '@clack/prompts';
import { zip } from 'compressing';
import { appinfo } from '../libs/entry-shim.js';

export async function pack(): Promise<void> {
  const distDir = appinfo.getFalconBuildDir();
  const distFile = appinfo.getAmrPath();

  const zipStream = new zip.Stream();
  const destStream = createWriteStream(distFile);

  readdirSync(distDir).forEach((file) => {
    zipStream.addEntry(pathResolve(distDir, file));
  });

  await pipeline(zipStream, destStream);
  log.success(`Package created at ${distFile}`);
}
