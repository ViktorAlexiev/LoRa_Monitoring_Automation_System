#!/usr/bin/env bash
# Компилира ESP-IDF приложенията за ESP32-S3. Пуска се ВЪТРЕ в контейнера agro-idf (обикновено от build_firmware.py).
#   /esp = Docker volume с инсталирания ESP-IDF (install_idf.sh)
#   /src = папката на прошивката (ESP32_PCB(temp_hum)_ESPIDF), само за четене
#   /out = резултати: firmware/<цел>.bin, журнали, размери, използваният sdkconfig и IDF_SUMMARY.txt
# APPS="sensor gateway" - само тези приложения (по подразбиране всички шест).
# Копие без интервали и скоби в пътя (ESP-IDF не ги обича); изходните файлове на хоста не се пипат.
set -u
OUT=/out
W=/work
cd /
rm -rf "$W"; mkdir -p "$W/esp" "$OUT/firmware"
cp -r /src/apps /src/components "$W/esp/"
find "$W/esp" -name sdkconfig -delete 2>/dev/null
find "$W/esp/apps" -maxdepth 2 -type d \( -name build -o -name managed_components \) -exec rm -rf {} + 2>/dev/null
# средата без export.sh: инсталирани са само компилаторът за ESP32-S3 и Python средата (виж install_idf.sh)
git config --global --add safe.directory "*"
export IDF_PATH=/esp/esp-idf IDF_TOOLS_PATH=/esp/tools IDF_COMPONENT_CACHE_PATH=/esp/component_cache IDF_CCACHE_ENABLE=1 CCACHE_DIR=/esp/ccache
PYENV=$(ls -d /esp/tools/python_env/*/ | head -1); PYENV=${PYENV%/}
XT=$(dirname "$(find /esp/tools/tools/xtensa-esp-elf -name xtensa-esp32s3-elf-gcc | head -1)")
export IDF_PYTHON_ENV_PATH="$PYENV" ESP_IDF_VERSION=5.5 ESP_ROM_ELF_DIR="$(ls -d /esp/tools/tools/esp-rom-elfs/*/ | head -1)"
export PATH="$PYENV/bin:$XT:$IDF_PATH/tools:$PATH"
SUM="$OUT/IDF_SUMMARY.txt"; : > "$SUM"
note() { echo "$*" | tee -a "$SUM"; }
note "ESP-IDF: $(idf.py --version 2>&1 | tail -1)"
failed=0
for app in ${APPS:-sensor executor repeater gateway executor_wifi config}; do
  cd "$W/esp/apps/$app" || { note "== $app: няма такова приложение"; failed=1; continue; }
  note "== $app"
  idf.py set-target esp32s3 > "$OUT/idf_${app}_settarget.log" 2>&1 || note "  set-target ПРОВАЛ (виж idf_${app}_settarget.log)"
  idf.py build > "$OUT/idf_${app}_build.log" 2>&1; rc=$?
  note "  build: $([ $rc -eq 0 ] && echo УСПЕХ || echo "ПРОВАЛ (код $rc)"); предупреждения: $(grep -c 'warning:' "$OUT/idf_${app}_build.log"); грешки: $(grep -c 'error:' "$OUT/idf_${app}_build.log")"
  if [ $rc -ne 0 ]; then
    grep -E 'error:|FAILED|CMake Error' "$OUT/idf_${app}_build.log" | head -8 | tee -a "$SUM"
    failed=1
    continue
  fi
  idf.py size > "$OUT/idf_${app}_size.txt" 2>&1
  note "  $(grep -E 'binary size' "$OUT/idf_${app}_build.log" | tail -1)"
  cp sdkconfig "$OUT/sdkconfig_${app}.txt"
  if [ "$app" = config ]; then
    # config фърмуерът се качва на 0x0: bootloader + таблица на дяловете + приложение в един файл
    if idf.py merge-bin -o merged.bin > "$OUT/idf_config_merge.log" 2>&1 && cp build/merged.bin "$OUT/firmware/config_esp32.bin"; then
      note "  config_esp32.bin (слят, за 0x0): $(stat -c %s "$OUT/firmware/config_esp32.bin") B"
    else note "  СЛИВАНЕТО СЕ ПРОВАЛИ (виж idf_config_merge.log)"; failed=1; fi
  else
    # останалите: само приложението, качва се на 0x10000 (настройките в NVS остават)
    cp "build/agro_${app}.bin" "$OUT/firmware/${app}.bin" || failed=1
  fi
done
note "== край"
exit $failed
