#!/usr/bin/env bash
# Подготвя Wokwi тестовете (Git Bash на Windows, пуснат Docker Desktop): тестовите папки (cases.py), чиповете (wasi-sdk)
# и по един пълен flash образ на тест (bootloader + таблица + NVS с тестови настройки + приложение).
# Изисква: образите agro-analysis и agro-idf (+ volume agro-idf) и wasi-sdk 34 (Linux архивът) в $WASI_DIR.
set -e
export MSYS_NO_PATHCONV=1
cd "$(dirname "$0")"
HERE=$(pwd -W)
FW=$(cd "../../firmware_src/ESP32_PCB(temp_hum)_ESPIDF" && pwd -W)
WASI_DIR=${WASI_DIR:-D:/agro-tools/wasi-sdk}
mkdir -p out out_chips
python -I cases.py

echo "== чипове"
docker run --rm --memory 2g -v "$WASI_DIR:/wasi:ro" -v "$HERE/chips:/chips:ro" -v "$HERE/../native:/native:ro" -v "$HERE/out_chips:/out" agro-analysis bash -c '
  set -e; mkdir /tmp/sdk
  tar -xzf /wasi/wasi-sdk-34.0-x86_64-linux.tar.gz -C /tmp/sdk --strip-components=1 --exclude="*lldb*" --exclude="*clang-tidy*" --exclude="*clangd*"
  for c in sx1262 sx127x sht31; do
    /tmp/sdk/bin/clang++ --target=wasm32-unknown-wasip1 -O2 -Wall -Wno-unused-function -fno-exceptions -fno-rtti -nostartfiles -Wl,--import-memory -Wl,--export-table -Wl,--no-entry -I /chips -I /native -o /out/$c.chip.wasm /chips/$c.chip.cpp
    cp /chips/$c.chip.json /out/
  done
  ls /out'
for d in cases/*/; do cp out_chips/* "$d/out/"; done

echo "== фърмуер"
docker run --rm --memory 4g -v agro-idf:/esp -v "$FW:/src:ro" -v "$HERE:/w" agro-idf bash /w/build_in_docker.sh
echo "== AVR"
bash build_avr.sh
echo "== готово"
