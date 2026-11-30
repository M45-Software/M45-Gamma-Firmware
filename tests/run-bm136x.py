#!/usr/bin/env python3
"""Run the real BM1366/BM1368 driver with UART and board state stubbed."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
driver = (root / 'main/bm136x.c').read_text()
device_headers = ('"global_state.h"', '"bitaxe_hw.h"', '"esp_log.h"', '"freertos/task.h"')
driver = '\n'.join(line for line in driver.splitlines()
                   if not (line.startswith('#include') and line.endswith(device_headers)))
test = (root / 'tests/bm136x_test.c').read_text()
with tempfile.TemporaryDirectory(prefix='m45-bm136x-') as directory:
    out = pathlib.Path(directory)
    source = out / 'test.c'
    source.write_text(test.replace('/* DRIVER_UNDER_TEST */', driver))
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-g', '-pthread',
                    '-fsanitize=address,undefined', '-I' + str(root / 'tests/stubs'),
                    '-I' + str(root / 'main'), str(source), str(root / 'main/asic_crc.c'),
                    '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)
