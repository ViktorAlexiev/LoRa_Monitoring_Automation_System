#!/usr/bin/env bash
# Инсталира в /esp само нужното за билд на ESP32-S3: ESP-IDF, компилатора xtensa, ROM ELF-ите и Python средата.
# /esp е Docker volume (бърз диск), НЕ Windows папка: четенето на десетки хиляди малки файлове през Windows/USB е много бавно.
#   docker volume create agro-idf
#   docker run --rm -v agro-idf:/esp -v <тази папка>:/env:ro agro-idf bash /env/install_idf.sh      (build_firmware.py го прави сам)
#   docker volume rm agro-idf        # освобождава мястото след билдовете
set -e
IDF_VERSION=${IDF_VERSION:-v5.5.6}
export IDF_TOOLS_PATH=/esp/tools
git config --global --add safe.directory '*'
mkdir -p /esp && cd /esp
if [ ! -f esp-idf/.agro_cloned ]; then
  echo "== клониране на ESP-IDF $IDF_VERSION"
  rm -rf esp-idf
  git clone -q -b "$IDF_VERSION" --depth 1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git esp-idf
  touch esp-idf/.agro_cloned
fi
cd esp-idf
echo "== компилатор xtensa и ROM ELF"
python3 tools/idf_tools.py --non-interactive install xtensa-esp-elf esp-rom-elfs > /esp/tools_install.log 2>&1 || { tail -20 /esp/tools_install.log; exit 1; }
echo "== Python средата на IDF"
python3 tools/idf_tools.py --non-interactive install-python-env > /esp/python_install.log 2>&1 || { tail -20 /esp/python_install.log; exit 1; }
rm -rf /esp/tools/dist
du -sh /esp 2>/dev/null
echo "== ГОТОВО"
