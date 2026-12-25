// Tests for the page's ASIAIR key reader (SolarFinder/Page.h, apkKey), run on the Mac:   node tools/test_apkkey.mjs
// Makes pretend app files with a throwaway key made here; no real key and no ZWO file is used.
import { readFileSync, openAsBlob, writeFileSync, mkdtempSync, rmSync, openSync, writeSync, closeSync } from 'node:fs';
import { generateKeyPairSync } from 'node:crypto';
import { deflateRawSync } from 'node:zlib';
import { tmpdir } from 'node:os';
import { join, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

globalThis.window = globalThis;
const page = readFileSync(join(dirname(fileURLToPath(import.meta.url)), '../SolarFinder/Page.h'), 'utf8');
const src = page.slice(page.indexOf('let keyBusy=0;'), page.indexOf('async function airKeyUp('));
const { apkKey, PEMRE } = new Function(src + ';return {apkKey,PEMRE};')();

const KEY = generateKeyPairSync('rsa', { modulusLength: 2048 }).privateKey.export({ type: 'pkcs8', format: 'pem' }).trim();
const u16 = (n) => { const b = Buffer.alloc(2); b.writeUInt16LE(n); return b; }, u32 = (n) => { const b = Buffer.alloc(4); b.writeUInt32LE(n); return b; };
function zip(files, { gap = 0, comment = '' } = {}) {  // files: [name, bytes, deflate, extra]; gap: empty bytes before the first (returned apart)
  const parts = [], list = []; let at = gap;
  for (const [name, data, deflate, extra = 0] of files) {
    const d = deflate ? deflateRawSync(data) : data, n = Buffer.from(name), x = Buffer.alloc(extra), m = u16(deflate ? 8 : 0);
    const mid = Buffer.concat([m, u32(0), u32(0), u32(d.length), u32(data.length), u16(n.length)]);
    parts.push(Buffer.concat([Buffer.from('PK\x03\x04'), u16(20), u16(0), mid, u16(extra), n, x, d]));
    list.push(Buffer.concat([Buffer.from('PK\x01\x02'), u16(20), u16(20), u16(0), mid, u16(0), u16(0), u16(0), u16(0), u32(0), u32(at), n]));
    at += parts.at(-1).length;
  }
  const c = Buffer.concat(list), e = Buffer.from(comment);
  return Buffer.concat([...parts, c, Buffer.from('PK\x05\x06'), u16(0), u16(0), u16(list.length), u16(list.length), u32(c.length), u32(at), u16(e.length), e]);
}
const lib = (key) => Buffer.concat([Buffer.alloc(3e6, 7), Buffer.from('\0-----BEGIN PRIVATE KEY-----\0-----BEGIN CERTIFICATE-----\0' + key + '\n\0'), Buffer.alloc(3e6, 9)]);
const SO = 'lib/arm64-v8a/libopenssllib.so', other = ['classes.dex', Buffer.alloc(5000, 3), true];
let fails = 0;
const check = (ok, what) => { console.log((ok ? 'ok    ' : 'FAIL  ') + what); if (!ok) fails++; };
const get = async (b) => { try { return await apkKey(b instanceof Blob ? b : new Blob([b])); } catch (e) { return 'threw: ' + e.message; } };

const apk = zip([other, [SO, lib(KEY), false, 37]]);
check(await get(apk) === KEY, '.apk, library stored');
check(await get(zip([other, [SO, lib(KEY), true]])) === KEY, '.apk, library compressed');
check(await get(zip([[SO, lib(KEY), false]], { comment: 'x'.repeat(500) })) === KEY, '.apk with a comment at its end');
check(await get(zip([['lib/x86/libopenssllib.so', lib('nothing'), true], [SO, lib(KEY), true]])) === KEY, 'the key is only in the second library');
check(await get(zip([['icon.png', Buffer.alloc(99), false], ['com.zwo.asiair.apk', apk, false]])) === KEY, '.xapk, the .apk stored inside');
check(await get(zip([['com.zwo.asiair.apk', apk, true]])) === KEY, '.xapk, the .apk compressed inside');
check(await get(zip([other])) === '', 'another app: no key');
check(await get(zip([[SO, lib('nothing'), false]])) === '', 'the library without a key: no key');
check(await get(Buffer.alloc(100000, 1)) === '', 'not a zip: no key');
check(await get(Buffer.alloc(0)) === '', 'an empty file: no key');
const cut = await get(apk.subarray(0, apk.length - 2000)); check(cut === '' || cut.startsWith('threw'), 'an unfinished download: no key');
const bent = Buffer.from(apk); bent.writeUInt32LE(0xfffffff0, bent.length - 6); const b2 = await get(bent); check(b2 === '' || b2.startsWith('threw'), 'a damaged list: no key');
check(PEMRE.exec(KEY + '\n')?.[0] === KEY && !PEMRE.exec('-----BEGIN PUBLIC KEY-----\nAAAA\n-----END PUBLIC KEY-----'), 'a .pem file: the private key only');

// Full size (1.4 GB, mostly empty so it takes no real room): only a small part may be read.
const dir = mkdtempSync(join(tmpdir(), 'apkkey-'));
try {
  const f = join(dir, 'big.apk'), gap = 1.4e9, tail = zip([other, [SO, lib(KEY), false]], { gap }), fd = openSync(f, 'w');
  writeSync(fd, tail, 0, tail.length, gap); closeSync(fd);
  const blob = await openAsBlob(f); let read = 0;
  const real = Blob.prototype.arrayBuffer; Blob.prototype.arrayBuffer = function () { read += this.size; return real.call(this); };
  const t = Date.now(), k = await get(blob); Blob.prototype.arrayBuffer = real;
  check(k === KEY && read < 2e7, `1.4 GB .apk: ${(read / 1e6).toFixed(1)} MB read in ${Date.now() - t} ms`);
} finally { rmSync(dir, { recursive: true }); }
console.log(fails ? `\n${fails} FAILED` : '\nall passed'); process.exit(fails ? 1 : 0);
