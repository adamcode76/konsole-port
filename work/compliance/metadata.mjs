// SPDX-License-Identifier: GPL-2.0-or-later
// Node.js 22+, Windows. Read pacman's local and sync DBs without executing PKGBUILDs.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';

export const here = path.dirname(fileURLToPath(import.meta.url));
export const work = path.resolve(process.env.KONSOLE_WORK || path.join(here, '..'));
export const sdk = path.resolve(process.env.KONSOLE_SDK || path.join(work, 'sdk'));
export const stage = path.resolve(process.env.KONSOLE_STAGE || path.join(work, 'stage'));
export const repo = process.env.MSYSTEM_REPO || 'ucrt64';
export const prefix = ({ucrt64: 'mingw-w64-ucrt-x86_64-', mingw64: 'mingw-w64-x86_64-'})[repo];
if (!prefix) throw new Error('Expected MSYSTEM_REPO=ucrt64 or mingw64');
export const sys = process.env.MSYS2_ROOT || 'C:/msys64';
export const tar = path.join(sys, 'usr/bin/bsdtar.exe');
export const gpg = path.join(sys, 'usr/bin/gpg.exe');
export const cache = path.join(here, 'cache');
export const reports = path.join(here, 'reports');
export const notices = path.join(here, 'notices');
export const dist = path.join(here, 'dependency-sources');
export const sourceBase = 'https://mirror.msys2.org/mingw/sources/';
export const short = pkg => pkg.name.startsWith(prefix) ? pkg.name.slice(prefix.length) : pkg.name;
export function command(exe, args, {cwd, encoding='utf8', input, maxBuffer = 192 * 1024 * 1024} = {}) {
    const result = spawnSync(exe, args, {cwd, encoding, input, maxBuffer, windowsHide: true});
    if (result.error) throw result.error;
    if (result.status !== 0) throw new Error([exe, ...args.slice(0, 12), String(result.stderr)].join(' '));
    return result.stdout;
}
export function write(file, contents) {
    fs.mkdirSync(path.dirname(file), {recursive:true});
    fs.writeFileSync(file, contents);
}
export const json = (file, data) => write(file, JSON.stringify(data, null, 2) + '\n');
export const load = file => JSON.parse(fs.readFileSync(file, 'utf8').replace(/^\uFEFF/, ''));
export function digest(bytes, algo='sha256') {
    return createHash(algo).update(bytes).digest('hex');
}
export function hash(file, algo='sha256') {
    const fd = fs.openSync(file, 'r');
    try {
        const h = createHash(algo), buf = Buffer.allocUnsafe(1024 * 1024);
        let n;
        while ((n = fs.readSync(fd, buf, 0, buf.length, null))) h.update(buf.subarray(0, n));
        return h.digest('hex');
    } finally { fs.closeSync(fd); }
}
export function* walk(root, dir = '') {
    if (!fs.existsSync(root)) return;
    for (const e of fs.readdirSync(path.join(root, dir), {withFileTypes:true})) {
        const rel = dir ? dir + '/' + e.name : e.name;
        if (e.isDirectory()) yield* walk(root, rel);
        else if (e.isFile()) yield rel;
    }
}
export function fields(text) {
    const obj = {};
    for (const part of text.trim().replaceAll('\r','').split(/\n\n+/)) {
        const [key, ...entries] = part.split('\n');
        if (/^%[A-Z0-9_]+%$/.test(key)) obj[key.slice(1,-1)] = entries.filter(Boolean);
    }
    return obj;
}
function normalize(row) {
    const name = row.NAME[0], base = row.BASE?.[0] || name.replace(prefix,'mingw-w64-');
    const version = row.VERSION[0], binary = row.FILENAME?.[0];
    const archive = base + '-' + version.replace(':','~') + '.src.tar.zst';
    return {name, base, version, description: row.DESC?.[0] || '', homepage: row.URL?.[0] || '',
        licenses: row.LICENSE || [], packagePage: 'https://packages.msys2.org/packages/' + name,
        recipePage: 'https://github.com/msys2/MINGW-packages/tree/master/' + base,
        sourceArchive: archive, sourceUrl: sourceBase + archive,
        binary, binaryUrl: binary && 'https://mirror.msys2.org/mingw/' + repo + '/' + binary,
        binarySha256: row.SHA256SUM?.[0], depends: row.DEPENDS || [], provides: row.PROVIDES || [],
        buildDate: row.BUILDDATE?.[0], packager: row.PACKAGER?.[0]};
}
export function syncPackages() {
    const db = path.join(sdk, 'var/lib/pacman/sync', repo + '.db');
    const rows = command(tar, ['-xOf', path.basename(db), '*/desc'], {cwd: path.dirname(db)}).replaceAll('\r','');
    const ret = new Map();
    for (const section of rows.split(/(?=^%FILENAME%$)/m)) {
        if (!section.trim()) continue;
        const p = normalize(fields(section));
        ret.set(p.name, p);
    }
    if (ret.size < 100) throw new Error('Unreadable package catalog ' + db);
    return ret;
}
export function installedPackages() {
    const db = path.join(sdk, 'var/lib/pacman/local'), synced = syncPackages(), installed = new Map();
    for (const entry of fs.readdirSync(db)) {
        if (!entry.startsWith(prefix)) continue;
        const dir = path.join(db, entry);
        const local = normalize(fields(fs.readFileSync(path.join(dir, 'desc'), 'utf8')));
        const matched = synced.get(local.name);
        if (matched?.version === local.version) Object.assign(local, matched);
        local.files = (fields(fs.readFileSync(path.join(dir, 'files'), 'utf8')).FILES || []).filter(f => f.startsWith(repo + '/') && !f.endsWith('/'));
        installed.set(local.name, local);
    }
    return installed;
}
export function sourceSet(packages) {
    const map = new Map();
    for (const p of packages) {
        if (!map.has(p.sourceArchive)) map.set(p.sourceArchive, {
            base:p.base, version:p.version, archive:p.sourceArchive, url:p.sourceUrl, packages:[]
        });
        map.get(p.sourceArchive).packages.push(p.name);
    }
    return [...map.values()].sort((a,b) => a.archive.localeCompare(b.archive));
}
export function forecast() {
    // Set up a prefetch while the original program is still compiling.
    // The final selection is driven exclusively by staged files.
    const all = syncPackages();
    const common = 'attica breeze breeze-icons brotli bzip2 dbus double-conversion expat freetype gettext-runtime glib2 graphite2 harfbuzz icu karchive kbookmarks kcodecs kcolorscheme kcompletion kconfig kconfigwidgets kcoreaddons kcrash kdbusaddons kglobalaccel kguiaddons ki18n kiconthemes kio kirigami kitemviews kjobwidgets knewstuff knotifications knotifyconfig kpackage kparts kservice ktextwidgets kwidgetsaddons kwindowsystem kxmlgui libb2 libffi libgcc libiconv libjpeg-turbo libpng libssh libstdc++ libwinpthread libxml2 md4c openssl pcre2 qt6-5compat qt6-base qt6-declarative qt6-multimedia qt6-shadertools qt6-svg solid sonnet sqlite syndication vulkan-loader xz zlib zstd';
    const extras = 'kcmutils kitemmodels qcoro qt6-translations qt6-speech qt6-multimedia-wmf qt6-websockets syntax-highlighting phonon libarchive libxslt tzdata libidn2 libunistring libssh2 nsis';
    return (common + ' ' + extras).split(' ').map(n => {
        const p = all.get(prefix + n);
        if (!p) throw new Error('Missing forecast package ' + n);
        return p;
    });
}
