#!/usr/bin/env python3
import argparse
import hashlib
import html
import json
import pathlib
import re
import shutil
import subprocess
import sys


DEFAULT_NAME = "M45 Gamma Firmware"
DEFAULT_BOARD_VERSION = "602"
REPO_URL = "https://github.com/M45-Software/M45-Gamma-Firmware"
ESPTOOL_JS_URL = "https://unpkg.com/esptool-js@0.7.1/bundle.js"
NVS_START = 0x9000
NVS_SIZE = 0x6000
PARTITION_TABLE_OFFSET = 0x8000
PARTITION_TABLE_SIZE = 0xC00
PARTITION_TABLE_MAGIC = b"\xaa\x50"
FACTORY_APP_OFFSET = 0x10000
FLASH_SIZE = 16 * 1024 * 1024
ESP32S3_CHIP_ID = 9
ESP_APP_MAGIC = b"\xe9"
ESP_APP_DESC_OFFSET = 32
ESP_APP_DESC_MAGIC = b"\x32\x54\xcd\xab"
ESP_APP_PROJECT_OFFSET = 48
ESP_APP_PROJECT_SIZE = 32
OTA_FIRMWARE_NAME = "esp-miner.bin"


def die(message):
    print(f"error: {message}", file=sys.stderr)
    return 1


def git_text(args, default):
    try:
        return subprocess.check_output(["git", *args], text=True).strip() or default
    except (OSError, subprocess.CalledProcessError):
        return default


def default_version():
    version = git_text(["describe", "--tags", "--always"], "dev")
    dirty = git_text(["status", "--porcelain"], "")
    return f"{version}-dirty" if dirty else version


def filename_version(version):
    return version.replace("/", "-").replace("\\", "-")


def default_firmware_name(board_version, version):
    return f"esp-miner-factory-{board_version}-{filename_version(version)}.bin"


def load_flash_args(build_dir):
    path = build_dir / "flasher_args.json"
    if not path.exists():
        raise FileNotFoundError(f"{path} does not exist; build firmware first")
    return json.loads(path.read_text())


def sorted_flash_files(flash_files):
    return sorted(flash_files.items(), key=lambda item: int(item[0], 0))


def flash_setting(flasher_args, name, default):
    return flasher_args.get("flash_settings", {}).get(name, default)


def merge_command(esptool, chip, flasher_args, output_path, parts):
    # Mirrors ESP-Miner merge_bin.sh: factory image starts at 0x0 and is flashed as one file.
    args = [
        *esptool,
        "--chip",
        chip,
        "merge_bin",
        "--flash_mode",
        flash_setting(flasher_args, "flash_mode", "dio"),
        "--flash_size",
        flash_setting(flasher_args, "flash_size", "16MB"),
        "--flash_freq",
        flash_setting(flasher_args, "flash_freq", "80m"),
    ]
    for part in parts:
        args.extend([f"0x{part['offset']:x}", str(part["source"])])
    args.extend(["-o", str(output_path)])
    return args


def run_merge(chip, flasher_args, output_path, parts):
    attempts = []
    if shutil.which("esptool.py"):
        attempts.append(["esptool.py"])
    attempts.append([sys.executable, "-m", "esptool"])

    last = None
    for esptool in attempts:
        command = merge_command(esptool, chip, flasher_args, output_path, parts)
        result = subprocess.run(
            command,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        if result.returncode == 0:
            if result.stdout.strip():
                print(result.stdout.rstrip())
            return
        last = result
    if last and last.stdout:
        print(last.stdout.rstrip(), file=sys.stderr)
    raise subprocess.CalledProcessError(last.returncode if last else 1, last.args if last else attempts[-1])


def validate_factory_image(path):
    if path.stat().st_size <= PARTITION_TABLE_OFFSET + len(PARTITION_TABLE_MAGIC):
        raise ValueError(f"{path} is too small to be a merged factory image")
    with path.open("rb") as firmware:
        firmware.seek(PARTITION_TABLE_OFFSET)
        magic = firmware.read(len(PARTITION_TABLE_MAGIC))
    if magic != PARTITION_TABLE_MAGIC:
        raise ValueError(f"{path} does not contain a partition table at 0x{PARTITION_TABLE_OFFSET:x}")
    if path.stat().st_size > FLASH_SIZE:
        raise ValueError(f"{path} exceeds the 16 MB factory flash layout")


def read_app_board_version(source):
    with source.open("rb") as app:
        if app.read(1) != ESP_APP_MAGIC:
            raise ValueError(f"{source} is not an ESP application image")
        app.seek(ESP_APP_DESC_OFFSET)
        descriptor = app.read(ESP_APP_PROJECT_OFFSET + ESP_APP_PROJECT_SIZE)
    if (len(descriptor) != ESP_APP_PROJECT_OFFSET + ESP_APP_PROJECT_SIZE
            or not descriptor.startswith(ESP_APP_DESC_MAGIC)):
        raise ValueError(f"{source} does not have an ESP application descriptor")
    name, terminator, _ = descriptor[ESP_APP_PROJECT_OFFSET:].partition(b"\0")
    if terminator and name == b"M45-Gamma-602":
        return DEFAULT_BOARD_VERSION
    match = re.fullmatch(rb"M45-Board-([0-9]+(?:\.[0-9]+)?)", name)
    if terminator and match and match[1] != b"602":
        return match[1].decode("ascii")
    raise ValueError(f"{source} does not identify an M45 board")


def copy_ota_image(source, output_dir):
    destination = output_dir / OTA_FIRMWARE_NAME
    shutil.copy2(source, destination)
    return destination


def merge_flash_parts(build_dir, output_dir, firmware_name, flasher_args):
    app_filename = flasher_args["app"]["file"]
    chip = flasher_args.get("extra_esptool_args", {}).get("chip", "esp32s3")
    parts = []
    app_seen = False

    for offset, filename in sorted_flash_files(flasher_args["flash_files"]):
        source = build_dir / filename
        if not source.exists():
            raise FileNotFoundError(f"missing flash part: {source}")
        app_seen = app_seen or filename == app_filename
        parts.append(
            {
                "source": source,
                "offset": int(offset, 0),
                "size": source.stat().st_size,
            }
        )

    if not app_seen:
        raise FileNotFoundError(f"app firmware '{app_filename}' not found in flash files")
    if not parts or parts[0]["offset"] != 0:
        raise ValueError("merged factory image requires a flash part at offset 0x0")

    firmware = output_dir / firmware_name
    run_merge(chip, flasher_args, firmware, parts)
    validate_factory_image(firmware)
    app = (build_dir / app_filename).read_bytes()
    with firmware.open("rb") as factory:
        factory.seek(FACTORY_APP_OFFSET)
        if factory.read(len(app)) != app:
            raise ValueError("factory image does not contain the selected OTA app at 0x10000")
    return firmware


def write_index(output_dir, name, release):
    board_version = release["board_version"]
    config = {
        "boardVersion": board_version,
        "nvsStart": NVS_START,
        "nvsSize": NVS_SIZE,
        "partitionTableOffset": PARTITION_TABLE_OFFSET,
        "partitionTableSize": PARTITION_TABLE_SIZE,
        "factoryAppOffset": FACTORY_APP_OFFSET,
        "flashSize": FLASH_SIZE,
        "chipId": ESP32S3_CHIP_ID,
        "appDescOffset": ESP_APP_DESC_OFFSET,
        "appProjectOffset": ESP_APP_DESC_OFFSET + ESP_APP_PROJECT_OFFSET,
        "appProjectSize": ESP_APP_PROJECT_SIZE,
        "bundledRelease": {
            **release,
            "name": f"{release['version']} bundled build",
            "source": "bundled",
        },
    }
    page = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>__TITLE__ Web Flasher</title>
<style>
:root { color-scheme: dark; --bg: #101214; --panel: #181d21; --text: #eef3f6; --muted: #9aa7b1; --line: #303941; --accent: #58a6ff; --accent-strong: #1f6feb; --danger: #ff7b72; }
* { box-sizing: border-box; }
body { margin: 0; min-height: 100vh; font: 16px/1.5 system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif; background: var(--bg); color: var(--text); }
main { width: min(760px, 100%); margin: 0 auto; padding: 32px 18px 46px; }
.top { display: flex; align-items: center; justify-content: space-between; gap: 12px; margin-bottom: 26px; color: var(--muted); font-size: 14px; }
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
h1 { margin: 0; font-size: clamp(30px, 7vw, 50px); line-height: 1.05; letter-spacing: 0; }
.lead { margin: 14px 0 24px; color: var(--muted); font-size: 18px; }
.panel { border: 1px solid var(--line); background: var(--panel); border-radius: 8px; padding: 18px; margin-top: 16px; }
.field { display: grid; gap: 7px; margin-bottom: 14px; }
label, .label { color: var(--muted); font-size: 13px; font-weight: 700; text-transform: uppercase; letter-spacing: 0; }
select { width: 100%; min-height: 44px; border: 1px solid var(--line); border-radius: 7px; background: #101418; color: var(--text); padding: 0 12px; font: inherit; }
.check { display: flex; align-items: flex-start; gap: 10px; margin: 14px 0 18px; color: var(--text); text-transform: none; font-size: 15px; font-weight: 600; }
.check input { margin-top: 4px; }
.check small { display: block; margin-top: 2px; color: var(--muted); font-size: 13px; font-weight: 500; }
button { min-height: 44px; border: 1px solid #4287d7; border-radius: 7px; background: var(--accent-strong); color: white; padding: 0 18px; font: inherit; font-weight: 760; cursor: pointer; }
button:hover { background: #2b7ddd; }
button:disabled { cursor: not-allowed; opacity: .58; }
progress { display: block; width: 100%; height: 12px; margin: 16px 0 10px; accent-color: var(--accent); }
.status { min-height: 24px; color: var(--muted); }
.status.error { color: var(--danger); }
.status.ok { color: #7ee787; }
.meta { color: var(--muted); font-size: 13px; margin-top: 10px; overflow-wrap: anywhere; }
.warning { border-color: #5b4326; background: #211b13; }
ul { margin: 8px 0 0; padding-left: 20px; color: var(--muted); }
code { background: #111518; border: 1px solid var(--line); border-radius: 5px; padding: 1px 5px; }
</style>
</head>
<body>
<main>
<div class="top"><a href="__REPO_URL__">M45 Firmware</a><span>Board __BOARD_VERSION__</span></div>
<h1>__NAME__</h1>
<p class="lead">Flash firmware over USB from Chrome or Edge.</p>
<section class="panel">
<div class="field">
<label for="firmware-select">Firmware</label>
<select id="firmware-select"></select>
</div>
<label class="check" for="erase-settings"><input id="erase-settings" type="checkbox"><span>Erase settings<small>Select this when flashing from stock Bitaxe/ESP-Miner or other firmware.</small></span></label>
<button id="flash-button" type="button">Connect &amp; Flash</button>
<progress id="progress" max="100" value="0"></progress>
<div id="status" class="status">Ready.</div>
<div id="release-meta" class="meta"></div>
</section>
<section class="panel warning">
<strong>Hardware warning</strong>
<ul>
<li>Default flashing skips NVS at <code>0x9000-0xefff</code> so M45 settings stay intact.</li>
<li>Select erase settings when flashing from stock Bitaxe/ESP-Miner or other firmware.</li>
<li>Overclocking or bad cooling can permanently damage hardware.</li>
</ul>
</section>
</main>
<script type="module">
import { ESPLoader, Transport } from "__ESPTOOL_JS_URL__";

const CONFIG = __CONFIG__;
const NVS_END = CONFIG.nvsStart + CONFIG.nvsSize;
const select = document.getElementById("firmware-select");
const eraseSettings = document.getElementById("erase-settings");
const flashButton = document.getElementById("flash-button");
const progress = document.getElementById("progress");
const statusEl = document.getElementById("status");
const releaseMeta = document.getElementById("release-meta");
let firmwareOptions = [normalizeRelease(CONFIG.bundledRelease)];

function setStatus(message, kind = "") {
  statusEl.textContent = message;
  statusEl.className = kind ? `status ${kind}` : "status";
}

function releaseLabel(release) {
  const name = release.name && release.name !== release.version ? ` - ${release.name}` : "";
  return `${release.version}${name}`;
}

function normalizeRelease(release) {
  const path = release && (release.flash_path || release.path);
  if (!release || !release.version || !path) return null;
  const boardVersion = String(release.board_version ?? "602");
  if (boardVersion !== CONFIG.boardVersion) return null;
  return {
    version: String(release.version),
    board_version: boardVersion,
    name: release.name ? String(release.name) : String(release.version),
    path: String(path),
    digest: release.digest ? String(release.digest) : "",
    size: Number(release.size || 0),
    source: release.source ? String(release.source) : "pages",
  };
}

async function loadManifestReleases() {
  const response = await fetch("canonical-releases.json", { cache: "no-store" });
  if (!response.ok) return [];
  const manifest = await response.json();
  return (manifest.releases || []).map(normalizeRelease).filter(Boolean);
}

function renderReleases() {
  select.textContent = "";
  firmwareOptions.forEach((release, index) => {
    const option = document.createElement("option");
    option.value = String(index);
    option.textContent = releaseLabel(release);
    select.appendChild(option);
  });
  updateReleaseMeta();
}

function updateReleaseMeta() {
  const release = firmwareOptions[Number(select.value) || 0];
  if (!release) {
    releaseMeta.textContent = "";
    return;
  }
  const details = [release.path];
  if (release.digest) details.push(release.digest);
  releaseMeta.textContent = details.join(" | ");
}

async function loadReleases() {
  const byVersion = new Map();
  const releases = await loadManifestReleases().catch(() => []);
  for (const release of [CONFIG.bundledRelease, ...releases]) {
    const normalized = normalizeRelease(release);
    if (normalized && !byVersion.has(normalized.version)) byVersion.set(normalized.version, normalized);
  }
  firmwareOptions = Array.from(byVersion.values());
  renderReleases();
}

async function calculateSHA256(data) {
  const hashBuffer = await crypto.subtle.digest("SHA-256", data);
  return Array.from(new Uint8Array(hashBuffer))
    .map((byte) => byte.toString(16).padStart(2, "0"))
    .join("");
}

async function fetchFirmware(release) {
  const response = await fetch(release.path, { cache: "no-store" });
  if (!response.ok) throw new Error(`Failed to download firmware (${response.status}).`);
  const firmware = await response.arrayBuffer();
  if (release.size && firmware.byteLength !== release.size) {
    throw new Error("Firmware download has an unexpected size.");
  }
  if (release.digest) {
    const expected = /^sha256:([a-f0-9]{64})$/i.exec(release.digest)?.[1];
    if (!expected || await calculateSHA256(firmware) !== expected.toLowerCase()) {
      throw new Error("Firmware SHA256 verification failed.");
    }
  }
  return firmware;
}

function validateFactoryFirmware(firmware) {
  const flash = new DataView(firmware);
  const app = CONFIG.factoryAppOffset;
  const minSize = app + CONFIG.appProjectOffset + CONFIG.appProjectSize;
  if (flash.byteLength < minSize || flash.byteLength > CONFIG.flashSize ||
      flash.getUint8(0) !== 0xE9 || flash.getUint16(12, true) !== CONFIG.chipId) {
    throw new Error("Expected a full M45 ESP32-S3 factory image.");
  }

  let nvsMatches = false;
  let factoryMatches = false;
  const tableEnd = CONFIG.partitionTableOffset + CONFIG.partitionTableSize;
  for (let entry = CONFIG.partitionTableOffset; entry < tableEnd; entry += 32) {
    if (flash.getUint16(entry, true) !== 0x50AA) break;
    const type = flash.getUint8(entry + 2);
    const subtype = flash.getUint8(entry + 3);
    const start = flash.getUint32(entry + 4, true);
    const size = flash.getUint32(entry + 8, true);
    if (type === 1 && subtype === 2) {
      nvsMatches ||= start === CONFIG.nvsStart && size === CONFIG.nvsSize;
    }
    if (type === 0 && subtype === 0) {
      factoryMatches ||= start === app && size >= minSize - app && size <= flash.byteLength - app;
    }
  }
  if (!nvsMatches || !factoryMatches) {
    throw new Error("Factory partition layout does not match this flasher.");
  }
  if (flash.getUint8(app) !== 0xE9 || flash.getUint16(app + 12, true) !== CONFIG.chipId ||
      flash.getUint32(app + CONFIG.appDescOffset, true) !== 0xABCD5432) {
    throw new Error("Factory image is missing its M45 application.");
  }
  const project = new Uint8Array(firmware, app + CONFIG.appProjectOffset, CONFIG.appProjectSize);
  const end = project.indexOf(0);
  const expected = CONFIG.boardVersion === "602" ? "M45-Gamma-602" : `M45-Board-${CONFIG.boardVersion}`;
  if (end === -1 || String.fromCharCode(...project.subarray(0, end)) !== expected) {
    throw new Error(`Factory image is not for board ${CONFIG.boardVersion}.`);
  }
}

function flashParts(firmwareBytes, keepConfig) {
  if (keepConfig) {
    return [
      {
        data: firmwareBytes.slice(0, CONFIG.nvsStart),
        address: 0,
      },
      {
        data: firmwareBytes.slice(NVS_END),
        address: NVS_END,
      },
    ];
  }
  return [
    {
      data: firmwareBytes,
      address: 0,
    },
  ];
}

async function flashFirmware() {
  if (!("serial" in navigator)) {
    setStatus("Use Chrome or Edge on a desktop browser with Web Serial support.", "error");
    return;
  }

  const selected = firmwareOptions[Number(select.value) || 0];
  if (!selected) {
    setStatus("No firmware release is available.", "error");
    return;
  }

  let transport = null;
  let port = null;
  flashButton.disabled = true;
  select.disabled = true;
  eraseSettings.disabled = true;
  progress.value = 0;
  setStatus("Select the device serial port.");

  try {
    port = await navigator.serial.requestPort();
    setStatus(`Downloading ${selected.version}...`);
    const firmwareArrayBuffer = await fetchFirmware(selected);
    validateFactoryFirmware(firmwareArrayBuffer);
    const firmwareBytes = new Uint8Array(firmwareArrayBuffer);

    transport = new Transport(port);
    const loader = new ESPLoader({
      transport,
      baudrate: 115200,
      romBaudrate: 115200,
      terminal: {
        clean() {},
        writeLine(data) {
          console.debug(data);
        },
        write(data) {
          console.debug(data);
        },
      },
    });

    setStatus("Connecting...");
    await loader.main();
    if (loader.chip.IMAGE_CHIP_ID !== CONFIG.chipId) {
      throw new Error("The selected serial port is not an ESP32-S3.");
    }
    const flashSize = await loader.detectFlashSize();
    const sizeMb = /^([0-9]+)MB$/.exec(flashSize ?? "")?.[1];
    if (!sizeMb || Number(sizeMb) * 1024 * 1024 < CONFIG.flashSize) {
      throw new Error("The device needs at least 16 MB of detected flash.");
    }

    const keepConfig = !eraseSettings.checked;
    const parts = flashParts(firmwareBytes, keepConfig);
    setStatus("Flashing 0%...");

    await loader.writeFlash({
      fileArray: parts,
      flashSize: "keep",
      flashMode: "keep",
      flashFreq: "keep",
      eraseAll: false,
      compress: true,
      reportProgress: (_fileIndex, written, total) => {
        const percent = Math.round((written / total) * 100);
        progress.value = percent;
        setStatus(percent === 100 ? "Flash write complete." : `Flashing ${percent}%...`);
      },
      calculateMD5Hash: () => "",
    });

    setStatus("Resetting device...");
    await loader.hardReset();
    await transport.disconnect();
    transport = null;
    if (port && port.readable) await port.close();
    progress.value = 100;
    setStatus("Flash complete. The device is rebooting.", "ok");
  } catch (error) {
    console.error("Flashing failed:", error);
    setStatus(error instanceof Error ? error.message : String(error), "error");
    if (transport) {
      try {
        await transport.disconnect();
      } catch (disconnectError) {
        console.warn("disconnect failed", disconnectError);
      }
    }
  } finally {
    flashButton.disabled = false;
    select.disabled = false;
    eraseSettings.disabled = false;
  }
}

select.addEventListener("change", updateReleaseMeta);
flashButton.addEventListener("click", flashFirmware);

if (!("serial" in navigator)) {
  flashButton.disabled = true;
  setStatus("Use Chrome or Edge on a desktop browser with Web Serial support.", "error");
}

renderReleases();
loadReleases();
</script>
</body>
</html>
"""
    replacements = {
        "__TITLE__": html.escape(name, quote=True),
        "__NAME__": html.escape(name),
        "__BOARD_VERSION__": html.escape(board_version),
        "__REPO_URL__": html.escape(REPO_URL, quote=True),
        "__ESPTOOL_JS_URL__": html.escape(ESPTOOL_JS_URL, quote=True),
        "__CONFIG__": json.dumps(config),
    }
    for placeholder, value in replacements.items():
        page = page.replace(placeholder, value)
    (output_dir / "index.html").write_text(page)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", default="build/docker")
    parser.add_argument("--output", default="dist/web-flasher")
    parser.add_argument("--name", default=DEFAULT_NAME)
    parser.add_argument("--version", default=None)
    parser.add_argument("--board-version", help="Require this board identity in the built firmware")
    parser.add_argument("--firmware-name", default=None)
    args = parser.parse_args()

    build_dir = pathlib.Path(args.build_dir).resolve()
    output_dir = pathlib.Path(args.output).resolve()
    version = args.version or default_version()
    try:
        flasher_args = load_flash_args(build_dir)
        app = build_dir / flasher_args["app"]["file"]
        board_version = read_app_board_version(app)
        if args.board_version and args.board_version != board_version:
            raise ValueError(f"firmware targets board {board_version}, expected {args.board_version}")
        firmware_name = args.firmware_name or default_firmware_name(board_version, version)
        if output_dir.exists():
            shutil.rmtree(output_dir)
        output_dir.mkdir(parents=True)

        ota_firmware = copy_ota_image(app, output_dir)
        firmware = merge_flash_parts(build_dir, output_dir, firmware_name, flasher_args)
        release = {
            "version": version,
            "board_version": board_version,
            "name": version,
            "ota_path": OTA_FIRMWARE_NAME,
            "flash_path": firmware_name,
            "size": firmware.stat().st_size,
            "digest": "sha256:" + hashlib.sha256(firmware.read_bytes()).hexdigest(),
        }
        (output_dir / "canonical-releases.json").write_text(
            json.dumps({"releases": [release]}, indent=2) + "\n"
        )
        write_index(output_dir, args.name, release)
        (output_dir / "version.txt").write_text(version + "\n")
    except (
        KeyError,
        FileNotFoundError,
        ValueError,
        subprocess.CalledProcessError,
    ) as err:
        return die(str(err))

    print(f"web flasher package: {output_dir}")
    print(f"OTA firmware: {ota_firmware}")
    print(f"firmware: {firmware}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
