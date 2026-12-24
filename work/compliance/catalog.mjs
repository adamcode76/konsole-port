// SPDX-License-Identifier: GPL-2.0-or-later
// Read the exact signed repository catalog used to resolve the build.
import fs from 'node:fs';
import path from 'node:path';
import {sdk, work, reports, repo, json, hash, syncPackages} from './metadata.mjs';
const dir = path.join(sdk,'var/cache/pacman/pkg');
const root = path.join(sdk,'var/lib/pacman/sync',repo+'.db');
const extra = path.join(work,'fast/extra');
const packages = [...syncPackages().values()].filter(p => p.binary && [dir,extra].some(folder => fs.existsSync(path.join(folder,p.binary))));
if (!packages.length) throw new Error('No downloaded packages in ' + dir);
json(path.join(reports,'catalog.json'), {repo, binaryDatabaseSha256:hash(root), packages});
console.log('Indexed ' + packages.length + ' binary package candidates.');
