import { copyFileSync, existsSync, writeFileSync } from 'node:fs';
import { basename, resolve } from 'node:path';
import { appinfo } from '../libs/entry-shim.js';

interface Manifest {
  appName: string;
  version: string;
  appid: string;
  icon: string;
  quickjs?: Record<string, unknown>;
  props?: Record<string, unknown>;
  meta?: Record<string, unknown>;
}

export async function generate(): Promise<void> {
  const distDir = appinfo.getFalconBuildDir();
  const appPkg = appinfo.getAppPackageInfo();

  const manifest: Manifest = {
    appName: appPkg.appName,
    version: appPkg.version,
    appid: appPkg.appid,
    icon: basename(appPkg.icon),
  };
  // 平台的桌面/安装器会读这些字段：quickjs 决定运行时配置，
  // props.addDesktop 决定是否在桌面显示图标（Y09 需要显式打开）。
  if (appPkg.quickjs !== undefined) manifest.quickjs = appPkg.quickjs;
  if (appPkg.props !== undefined) manifest.props = appPkg.props;
  if (appPkg.meta !== undefined) manifest.meta = appPkg.meta;

  const src = appinfo.pathResolve(appPkg.icon);
  if (existsSync(src)) copyFileSync(src, resolve(distDir, manifest.icon));

  writeFileSync(resolve(distDir, 'manifest.json'), JSON.stringify(manifest, null, 2));
}
