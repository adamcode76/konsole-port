// SPDX-License-Identifier: GPL-2.0-or-later
// Obtain the exact binary package's source, never executing package code.
import fs from 'node:fs';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { cache, reports, load, json, forecast, sourceSet, sourceBase, gpg, hash, command } from './metadata.mjs';

const run = promisify(execFile);
const prefetch = process.argv.includes('--forecast'), offline = process.argv.includes('--offline');
const packages = prefetch ? forecast() : load(path.join(reports,'inventory.json')).packages;
const planned = sourceSet(packages);
if (prefetch) json(path.join(reports,'forecast-packages.json'),{packages});
const mirrors = ['https://us.mirrors.cicku.me/msys2/mingw/sources/', sourceBase, 'https://repo.msys2.org/mingw/sources/'];
fs.mkdirSync(cache, {recursive:true});
const results = [], failures = [];
const jobs = Math.max(1, Math.min(8, Number(process.env.SOURCE_JOBS) || 5));
const queue = planned.slice();

function verify(archive) {
    const out = command(gpg, ['--homedir','/etc/pacman.d/gnupg','--batch','--lock-never',
        '--no-auto-check-trustdb','--no-auto-key-retrieve','--no-auto-key-import','--status-fd','1',
        '--verify',archive+'.sig',archive], {cwd:cache});
    const fingerprint = out.match(/\[GNUPG:\] VALIDSIG ([A-F0-9]+)/)?.[1];
    if (!fingerprint || !/\[GNUPG:\] TRUST_(FULLY|ULTIMATE)/.test(out) || /\[GNUPG:\] (?:REVKEYSIG|EXPKEYSIG|EXPSIG|BADSIG)/.test(out))
        throw new Error('Signature or trust validation failed for ' + archive + '\n' + out);
    return fingerprint;
}
async function get(name) {
    if (!/^mingw-w64-[\w.~+-]+\.src\.tar\.zst(?:\.sig)?$/.test(name)) throw new Error('Unexpected source filename ' + name);
    const file = path.join(cache, name);
    if (fs.existsSync(file) && fs.statSync(file).size) return;
    if (offline) throw new Error('No cached copy of ' + name);
    let failure;
    for (const mirror of mirrors) {
        try {
            await run('curl.exe', ['--proto','=https','--proto-redir','=https','--silent','--show-error','--fail','--location',
                '--max-time','1200','--connect-timeout','15','--speed-limit','4096','--speed-time','40',
                '--output', name+'.part',mirror+name], {cwd:cache, windowsHide:true});
            fs.renameSync(file+'.part',file);
            return;
        } catch (error) { failure = error; }
    }
    throw failure;
}
async function worker() {
    while (queue.length) {
        const source = queue.shift();
        try {
            const file = path.join(cache,source.archive);
            await get(source.archive + '.sig');
            await get(source.archive);
            const fingerprint = verify(source.archive);
            const info = {...source, bytes:fs.statSync(file).size, sha256:hash(file), signatureSha256:hash(file+'.sig'), fingerprint};
            results.push(info);
            console.log('Verified ' + results.length + '/' + planned.length + '  ' + source.archive + '  ' + info.bytes);
        } catch (error) {
            failures.push({...source, error:error.message});
            console.error('Failed ' + source.archive + '\n' + error.message);
        }
    }
}
await Promise.all(Array.from({length:jobs},worker));
results.sort((a,b) => a.archive.localeCompare(b.archive));
const bytes = results.reduce((a,b) => a+b.bytes,0);
json(path.join(reports,prefetch?'forecast.json':'downloads.json'),{bytes,results,failures});
console.log(JSON.stringify({bytes,verified:results.length,failed:failures.length}));
if (failures.length) process.exitCode = 1;
