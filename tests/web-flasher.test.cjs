const assert = require('node:assert/strict');
const {execFileSync, spawnSync} = require('node:child_process');
const {webcrypto, createHash} = require('node:crypto');
const {mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync} = require('node:fs');
const {tmpdir} = require('node:os');
const {delimiter, join, resolve} = require('node:path');
const {pathToFileURL} = require('node:url');
const {after, test} = require('node:test');
const vm = require('node:vm');
const {inflateSync} = require('node:zlib');

const output = mkdtempSync(join(tmpdir(), 'm45-flasher-test-'));
const packager = resolve(__dirname, '../scripts/tools/package_web_flasher.py');
after(() => rmSync(output, {recursive: true, force: true}));
execFileSync('python3', ['-c', `
import importlib.util, pathlib, sys
spec = importlib.util.spec_from_file_location('packager', sys.argv[1])
packager = importlib.util.module_from_spec(spec)
spec.loader.exec_module(packager)
packager.write_index(pathlib.Path(sys.argv[2]), 'Gamma', {
    'version': 'test', 'flash_path': 'factory.bin', 'board_version': '602'
})
`, packager, output]);
const html = readFileSync(join(output, 'index.html'), 'utf8');
const script = html.match(/<script type="module">([\s\S]*?)<\/script>/)[1];
const config = JSON.parse(script.match(/const CONFIG = (.*);/)[1]);
const functions = script.slice(script.indexOf('function validateFactoryFirmware('), script.indexOf('select.addEventListener('));
function factoryImage(project = 'M45-Gamma-602') {
  const bytes = Uint8Array.from({length: 0x30000}, (_, i) => (i * 71 + (i >>> 8)) & 255);
  const buffer = Buffer.from(bytes.buffer);
  const app = config.factoryAppOffset;
  buffer[0] = buffer[app] = 0xE9;
  buffer.writeUInt16LE(config.chipId, 12);
  buffer.writeUInt16LE(config.chipId, app + 12);
  const table = config.partitionTableOffset;
  buffer.fill(0xFF, table, table + config.partitionTableSize);
  buffer.writeUInt32LE(0x020150AA, table);
  buffer.writeUInt32LE(config.nvsStart, table + 4);
  buffer.writeUInt32LE(config.nvsSize, table + 8);
  buffer.writeUInt32LE(0x000050AA, table + 32);
  buffer.writeUInt32LE(app, table + 36);
  buffer.writeUInt32LE(0x20000, table + 40);
  buffer.writeUInt32LE(0xABCD5432, app + config.appDescOffset);
  const name = app + config.appProjectOffset;
  buffer.fill(0, name, name + config.appProjectSize);
  buffer.write(project, name);
  return bytes;
}
const image = factoryImage();

test('flasher release selection keeps its board and accepts a legacy 602 manifest', () => {
  const normalize = script.slice(script.indexOf('function normalizeRelease('),
    script.indexOf('async function loadManifestReleases('));
  const legacy = {version: 'v1.0.0', flash_path: 'legacy.bin'};
  const gamma603 = {...legacy, board_version: '603'};
  const other = {...legacy, board_version: '601'};
  for (const board of ['602', '603']) {
    const ui = vm.createContext({CONFIG: {boardVersion: board}});
    vm.runInContext(normalize, ui);
    assert.equal(ui.normalizeRelease(other), null);
    assert.equal(ui.normalizeRelease(legacy)?.board_version, board === '602' ? '602' : undefined);
    assert.equal(ui.normalizeRelease(gamma603)?.board_version, board === '603' ? '603' : undefined);
  }
});

test('packaging rejects a mismatched board before replacing existing files', () => {
  const build = join(output, 'build');
  const dist = join(output, 'dist');
  mkdirSync(build);
  mkdirSync(dist);
  const app = Buffer.alloc(112);
  app[0] = 0xE9;
  app.writeUInt32LE(0xABCD5432, 32);
  app.write('M45-Board-603', 80);
  writeFileSync(join(build, 'app.bin'), app);
  writeFileSync(join(build, 'flasher_args.json'), JSON.stringify({app: {file: 'app.bin'}}));
  const existing = join(dist, 'existing');
  writeFileSync(existing, 'retain');

  const result = spawnSync('python3', [packager, '--build-dir', build,
    '--output', dist, '--board-version', '602', '--version', 'test'], {encoding: 'utf8'});
  assert.equal(result.status, 1);
  assert.match(result.stderr, /firmware targets board 603, expected 602/);
  assert.equal(readFileSync(existing, 'utf8'), 'retain');
});

test('factory preflight reads the application board and the NVS layout from the binary', () => {
  const ui = vm.createContext({CONFIG: config});
  vm.runInContext(functions, ui);
  ui.validateFactoryFirmware(image.buffer);
  assert.throws(() => ui.validateFactoryFirmware(factoryImage('M45-Board-603').buffer),
    /not for board 602/);
  assert.throws(() => ui.validateFactoryFirmware(image.buffer.slice(config.factoryAppOffset)),
    /partition layout/);
  const invalid = image.slice();
  new DataView(invalid.buffer).setUint32(config.partitionTableOffset + 8, 0x4000, true);
  assert.throws(() => ui.validateFactoryFirmware(invalid.buffer), /partition layout/);
  assert.throws(() => ui.validateFactoryFirmware(image.buffer.slice(0, -1)), /partition layout/);
});

test('downloads check size and SHA-256 and allow an older manifest without a digest', async () => {
  const download = script.slice(script.indexOf('async function calculateSHA256('),
    script.indexOf('function validateFactoryFirmware('));
  const ui = vm.createContext({crypto: webcrypto, fetch: async () => ({
    ok: true, arrayBuffer: async () => image.buffer,
  })});
  vm.runInContext(download, ui);
  const digest = 'sha256:' + createHash('sha256').update(image).digest('hex');
  const release = {path: 'factory.bin', digest, size: image.length};
  assert.equal(await ui.fetchFirmware(release), image.buffer);
  await assert.rejects(() => ui.fetchFirmware({...release, size: image.length - 1}), /unexpected size/);
  await assert.rejects(() => ui.fetchFirmware({...release, digest: 'sha256:' + '0'.repeat(64)}), /SHA256/);
  assert.equal(await ui.fetchFirmware({path: release.path}), image.buffer);
});

test('generated flash parts preserve NVS boundaries and every binary byte', () => {
  const ui = vm.createContext({CONFIG: config, NVS_END: config.nvsStart + config.nvsSize, Uint8Array});
  vm.runInContext(functions, ui);
  const parts = ui.flashParts(image, true);
  assert.equal(parts.length, 2);
  assert.ok(parts.every(part => part.data instanceof Uint8Array));
  assert.equal(parts[0].address, 0);
  assert.equal(parts[0].data.length, config.nvsStart);
  assert.equal(parts[1].address, config.nvsStart + config.nvsSize);
  assert.deepEqual(parts[0].data, image.slice(0, config.nvsStart));
  assert.deepEqual(parts[1].data, image.slice(parts[1].address));
  const full = ui.flashParts(image, false);
  assert.equal(full.length, 1);
  assert.equal(full[0].address, 0);
  assert.deepEqual(full[0].data, image);
});

test('actual esptool-js accepts and compresses generated flash data without touching preserved NVS',
  {skip: !process.env.M45_ESPTOOL_BUNDLE}, async () => {
  const {ESPLoader} = await import(pathToFileURL(resolve(process.env.M45_ESPTOOL_BUNDLE)).href);
  for (const {eraseSettings, targetChip, flashSize, data, error} of [
    {eraseSettings: false, targetChip: config.chipId, flashSize: '16MB', data: image},
    {eraseSettings: true, targetChip: config.chipId, flashSize: '16MB', data: image},
    {eraseSettings: false, targetChip: 0, flashSize: '16MB', data: image, error: /not an ESP32-S3/},
    {eraseSettings: true, targetChip: config.chipId, flashSize: '8MB', data: image, error: /16 MB/},
    {eraseSettings: true, targetChip: config.chipId, flashSize: '16MB',
      data: factoryImage('M45-Board-603'), error: /not for board 602/},
  ]) {
    const writes = [];
    let active, connected = false, disconnected = false, reset = false, status;
    class Transport {
      getInfo() { return 'offline test transport'; }
      async disconnect() { disconnected = true; }
    }
    class OfflineLoader extends ESPLoader {
      constructor(options) {
        super(options);
        this.chip = {BOOTLOADER_FLASH_OFFSET: 0, IMAGE_CHIP_ID: targetChip};
        this.IS_STUB = true;
      }
      async main() { connected = true; }
      async readFlashId() { return flashSize === '8MB' ? 0x1740EF : 0x1840EF; }
      async flashDeflBegin(size, compressedSize, address) {
        active = {size, address, chunks: []}; writes.push(active);
        return Math.ceil(compressedSize / this.FLASH_WRITE_SIZE);
      }
      async flashDeflBlock(bytes) { active.chunks.push(Buffer.from(bytes)); }
      async flashDeflFinish() {}
      async hardReset() { reset = true; }
    }
    const button = {}, select = {value: '0'}, erase = {checked: eraseSettings}, progress = {};
    const ui = vm.createContext({
      CONFIG: config, NVS_END: config.nvsStart + config.nvsSize, Uint8Array,
      navigator: {serial: {requestPort: async () => ({})}},
      Transport, ESPLoader: OfflineLoader, firmwareOptions: [config.bundledRelease],
      flashButton: button, select, eraseSettings: erase, progress,
      fetchFirmware: async () => data.buffer,
      setStatus: (message, kind) => { status = {message, kind}; },
      console: {debug() {}, warn() {}, error() {}},
    });
    vm.runInContext(functions, ui);
    await ui.flashFirmware();
    if (error) {
      assert.equal(status.kind, 'error');
      assert.match(status.message, error);
      assert.equal(writes.length, 0);
      assert.equal(connected, data === image);
      assert.equal(disconnected, connected);
      assert.equal(button.disabled, false);
      continue;
    }
    assert.equal(status.kind, 'ok', status.message);
    assert.ok(reset && disconnected);
    assert.equal(button.disabled, false);
    assert.equal(progress.value, 100);
    assert.equal(writes.length, eraseSettings ? 1 : 2);
    for (const write of writes) {
      const bytes = inflateSync(Buffer.concat(write.chunks));
      assert.equal(bytes.length, write.size);
      assert.deepEqual(bytes, Buffer.from(image.slice(write.address, write.address + write.size)));
      if (!eraseSettings) {
        assert.ok(write.address + bytes.length <= config.nvsStart ||
          write.address >= config.nvsStart + config.nvsSize);
      }
    }
  }
});

test('generated package page accepts its real factory binary and rejects a relabelled board',
  {skip: !process.env.M45_FLASH_PACKAGE_DIRS}, () => {
  for (const directory of process.env.M45_FLASH_PACKAGE_DIRS.split(delimiter)) {
    const {releases: [release]} = JSON.parse(readFileSync(join(directory, 'canonical-releases.json')));
    const page = readFileSync(join(directory, 'index.html'), 'utf8');
    const packageConfig = JSON.parse(page.match(/const CONFIG = (.*);/)[1]);
    const start = page.indexOf('function validateFactoryFirmware(');
    const expression = page.slice(start, page.indexOf('function flashParts(', start));
    const firmware = readFileSync(join(directory, release.flash_path));
    assert.equal(packageConfig.boardVersion, release.board_version);
    assert.equal(packageConfig.bundledRelease.digest, release.digest);
    assert.equal(firmware.length, release.size);
    assert.equal('sha256:' + createHash('sha256').update(firmware).digest('hex'), release.digest);
    const data = firmware.buffer.slice(firmware.byteOffset, firmware.byteOffset + firmware.byteLength);
    const ui = vm.createContext({CONFIG: packageConfig});
    vm.runInContext(expression, ui);
    ui.validateFactoryFirmware(data);
    packageConfig.boardVersion = release.board_version === '602' ? '1300' : '602';
    assert.throws(() => ui.validateFactoryFirmware(data), /not for board/);
  }
});
