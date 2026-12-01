#!/usr/bin/env python3
"""Check the real ST7789 monochrome drawing path with transfers stubbed."""
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
source = (ROOT / 'main/m45_color_display.c').read_text()
defines = '\n'.join(line for line in source.splitlines()
                    if line.startswith(('#define COLOR_LCD_WIDTH', '#define COLOR_LCD_HEIGHT',
                                        '#define COLOR_LCD_DMA_ROWS')))
start = source.index('static esp_err_t draw_mono_unlocked(')
draw = source[start:source.index('\nesp_err_t m45_color_display_draw_mono(', start)]
with tempfile.TemporaryDirectory(prefix='m45-color-display-') as directory:
    out = pathlib.Path(directory)
    (out / 'dimensions.inc').write_text(defines + '\n')
    (out / 'draw.inc').write_text(draw)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I' + str(out),
                    str(ROOT / 'tests/color_display_test.c'), '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)
