// Copies the CommonJS build helpers next to the compiled CLI so the ESM shim can require() them.
import { copyFileSync, mkdirSync, readdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';

const pkgDir = process.cwd();
const src = join(pkgDir, 'src', 'commonjs');
const dst = join(pkgDir, 'dist', 'commonjs');
mkdirSync(dst, { recursive: true });
let count = 0;
for (const file of readdirSync(src)) {
  if (!file.endsWith('.cjs')) continue;
  copyFileSync(join(src, file), join(dst, file));
  count++;
}
// Emitted CLI files are ES modules; the helpers stay CommonJS. Explicit authority documents
// keep both loaders independent of the parent package "type" field.
writeFileSync(join(dst, 'package.json'), JSON.stringify({ type: 'commonjs' }, null, 2) + '\n');
writeFileSync(join(pkgDir, 'dist', 'package.json'), JSON.stringify({ type: 'module' }, null, 2) + '\n');
console.log(`[postbuild] copied ${count} CommonJS helpers to dist/commonjs`);
