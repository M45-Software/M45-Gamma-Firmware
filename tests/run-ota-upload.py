#!/usr/bin/env python3
"""Run the production OTA handler with fragmented HTTP input and mocked flash."""

from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
wifi_http = (root / "main/wifi_http.c").read_text()
config = (root / "main/m45_config.c").read_text()
test_harness = (root / "tests/ota_upload_test.c").read_text()
constants = re.findall(r"^#define (?:OTA_UPLOAD_.*|WWW_ERASE_CHUNK_SIZE .*)$", wifi_http, re.M)
identity = wifi_http[wifi_http.index("static bool firmware_config_epoch("):
                     wifi_http.index("static esp_err_t send_json_error(", wifi_http.index("static bool firmware_config_epoch("))]
upload_start = wifi_http.index("typedef struct {\n    httpd_req_t *req;\n    size_t remaining;")
upload = wifi_http[upload_start:wifi_http.index("static esp_err_t ota_update_handler(", upload_start)]
www_start = wifi_http.index("static esp_err_t axeos_www_install_handler(")
www_upload = wifi_http[www_start:wifi_http.index("static void reboot_task(", www_start)]
board_check = re.search(r"^bool m45_config_axeos_install_allowed\(void\)\n\{[\s\S]+?\n\}", config, re.M)[0]
test_harness = test_harness.replace("/* UPLOAD_HANDLER_UNDER_TEST */",
                                    "\n".join([*constants, identity, board_check, upload, www_upload]))

with tempfile.TemporaryDirectory(prefix="m45-ota-upload-") as directory:
    source = Path(directory) / "ota-upload.c"
    executable = Path(directory) / "ota-upload"
    source.write_text(test_harness)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", "-fsanitize=undefined", "-Itests/stubs", "-Imain",
                    str(source), "main/m45_ota_image.c", "-o", str(executable)],
                   cwd=root, check=True)
    subprocess.run([str(executable)], cwd=root, check=True)
