#!/usr/bin/env python3
"""Exercise the DS4432U, INA260 and ADC path against simulated devices."""
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='m45-legacy-power-') as directory:
    out = pathlib.Path(directory)
    driver = (ROOT / 'main/m45_legacy_power.c').read_text()
    driver += '\n' + (ROOT / 'main/m45_asic_power_gpio.c').read_text()
    (out / 'driver.inc').write_text(''.join(
        line for line in driver.splitlines(keepends=True)
        if not line.startswith('#include "')
    ))
    hardware = (ROOT / 'main/bitaxe_hw.c').read_text()
    start = hardware.index('typedef enum {\n    LEGACY_SUPPLY_CHECK')
    end = hardware.index('static bitaxe_gamma602_power_snapshot_t publish_legacy_power', start)
    (out / 'validation.inc').write_text(hardware[start:end])
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-g',
                    '-DM45_FIRMWARE_BOARD_VERSION="201"',
                    '-I' + str(out), '-I' + str(ROOT / 'main'),
                    '-I' + str(ROOT / 'tests/diagnostic_stubs'),
                    str(ROOT / 'tests/legacy_power_test.c'),
                    str(ROOT / 'main/m45_board_profile.c'),
                    '-lm', '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)
