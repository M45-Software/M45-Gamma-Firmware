#!/usr/bin/env python3
"""Check BM1397 UART frames and the host-side Stratum version reconstruction."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
driver = (root / 'main/bm1397.c').read_text()
device_headers = ('"global_state.h"', '"bitaxe_hw.h"', '"esp_log.h"', '"freertos/task.h"')
driver = '\n'.join(line for line in driver.splitlines()
                   if not (line.startswith('#include') and line.endswith(device_headers)))
mining = (root / 'main/mining.c').read_text()
start = mining.index('uint32_t increment_bitmask(')
increment = mining[start:mining.index('\n}', start) + 2]
stratum = (root / 'main/stratum_minimal.c').read_text()
start = stratum.index('static bool resolve_result_version(')
resolve = stratum[start:stratum.index('\n}', start) + 2]
test = (root / 'tests/bm1397_test.c').read_text()
with tempfile.TemporaryDirectory(prefix='m45-bm1397-') as directory:
    out = pathlib.Path(directory)
    (out / 'driver.inc').write_text(driver)
    (out / 'version.inc').write_text(increment + '\n' + resolve + '\n')
    (out / 'test.c').write_text(test)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-g', '-pthread',
                    '-fsanitize=address,undefined', '-I' + str(root / 'tests/stubs'),
                    '-I' + str(root / 'main'), str(out / 'test.c'), str(root / 'main/asic_crc.c'),
                    '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)
