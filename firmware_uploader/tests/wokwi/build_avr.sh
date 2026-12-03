#!/usr/bin/env bash
# Компилира AVR тестовите образи: копие на скеча + eeprom_preload.cpp на теста (скечовете в проекта не се пипат).
# Библиотеките са в отделна папка (D:\agro-tools\arduino-user): Crypto (без RNG.cpp - дублира прекъсването на watchdog-а),
# AES_CMAC и копие на LoRa с public readRegister/writeRegister (иска го cad.h).
set -e
cd "$(dirname "$0")"
export ARDUINO_DIRECTORIES_USER=${ARDUINO_DIRECTORIES_USER:-'D:\agro-tools\arduino-user'}
CLI=../../tools/arduino-cli.exe
SRC="../../firmware_src/LoRa_radio_node+TTGO"
while read -r name sketch var timeout heap <&3; do
  [ "$var" = avr ] || continue
  work="out/avr/$name/$sketch"
  rm -rf "out/avr/$name"; mkdir -p "$work" "cases/$name/out/hex"
  cp "$SRC/$sketch"/*.ino "$SRC/$sketch"/*.cpp "$SRC/$sketch"/*.h "$work/"
  cp "cases/$name/eeprom_preload.cpp" "$work/"
  "$CLI" compile --fqbn arduino:avr:pro:cpu=8MHzatmega328 --output-dir "cases/$name/out/hex" "$work" > "out/avr/$name.log" 2>&1 || { tail -15 "out/avr/$name.log"; exit 1; }
  cp "cases/$name/out/hex/$sketch.ino.hex" "cases/$name/out/fw.hex"
  echo "  $name: $(grep -E 'Global variables' "out/avr/$name.log" | cut -c1-70)"
done 3< cases/list.tsv
