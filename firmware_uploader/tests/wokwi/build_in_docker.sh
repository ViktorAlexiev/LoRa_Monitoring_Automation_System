# Пуска се от build.sh в контейнера agro-idf. /src = прошивката (само за четене), /w = tests/wokwi
# Всеки образ (приложение + вариант) се компилира веднъж, после към него се слепва NVS на всеки тест.
# Варианти: sleep = както е в проекта; nosleep = без лек сън; probe = без лек сън + AGRO_STACK_PROBE=1.
set -e
cd /; rm -rf /work; mkdir -p /work
git config --global --add safe.directory "*"
export IDF_PATH=/esp/esp-idf IDF_TOOLS_PATH=/esp/tools IDF_COMPONENT_CACHE_PATH=/esp/component_cache IDF_CCACHE_ENABLE=1 CCACHE_DIR=/esp/ccache
PYENV=$(ls -d /esp/tools/python_env/*/ | head -1); PYENV=${PYENV%/}
XT=$(dirname "$(find /esp/tools/tools/xtensa-esp-elf -name xtensa-esp32s3-elf-gcc | head -1)")
export IDF_PYTHON_ENV_PATH="$PYENV" ESP_IDF_VERSION=5.5 ESP_ROM_ELF_DIR="$(ls -d /esp/tools/tools/esp-rom-elfs/*/ | head -1)"
export PATH="$PYENV/bin:$XT:$IDF_PATH/tools:$PATH"

build_image() {   # <приложение> <вариант>
  app=$1; var=$2; key=${app}_$var
  [ -f /work/img/$key.bin ] && return 0
  rm -rf /work/esp; mkdir -p /work/esp /work/img
  cp -r /src/apps /src/components /work/esp/
  find /work/esp -name sdkconfig -delete
  find /work/esp/apps -maxdepth 2 -type d \( -name build -o -name managed_components \) -exec rm -rf {} +
  cd /work/esp/apps/$app
  case $app:$var in
    executor:nosleep|executor:probe|repeater:nosleep|repeater:probe)
      printf '\nCONFIG_PM_ENABLE=n\nCONFIG_FREERTOS_USE_TICKLESS_IDLE=n\n' >> sdkconfig.defaults ;;
  esac
  if [ $var = probe ]; then
    sed -i 's/^project(/idf_build_set_property(COMPILE_DEFINITIONS "AGRO_STACK_PROBE=1" APPEND)\nproject(/' CMakeLists.txt
  fi
  idf.py set-target esp32s3 > /w/out/$key.settarget.log 2>&1
  idf.py build > /w/out/$key.build.log 2>&1 || { grep -E "error|Error" /w/out/$key.build.log | head -20; return 1; }
  cp build/bootloader/bootloader.bin /work/img/$key.boot
  cp build/partition_table/partition-table.bin /work/img/$key.part
  cp build/*.elf /work/img/$key.elf
  cp $(ls build/*.bin | head -1) /work/img/$key.bin
  echo "  компилиран: $key (предупреждения: $(grep -c 'warning:' /w/out/$key.build.log))"
}

while read -r name app var timeout heap; do
  [ "$var" = avr ] && continue
  build_image $app $var
  key=${app}_$var; d=/w/cases/$name
  parts="0x0 /work/img/$key.boot 0x8000 /work/img/$key.part"
  if [ -f $d/nvs.csv ]; then
    python $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py generate $d/nvs.csv /tmp/nvs.bin 0x6000 > /dev/null
    parts="$parts 0x9000 /tmp/nvs.bin"
  fi
  python -m esptool --chip esp32s3 merge_bin -o $d/out/flash.bin --flash_mode dio --flash_size 4MB --flash_freq 80m $parts 0x10000 /work/img/$key.bin > /w/out/merge.log 2>&1
  cp /work/img/$key.elf $d/out/app.elf
done < /w/cases/list.tsv
echo "  образите на тестовете са готови"
