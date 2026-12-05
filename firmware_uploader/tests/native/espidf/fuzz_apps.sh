#!/usr/bin/env bash
# libFuzzer върху обработчиците на приложенията (clang, ASan+UBSan). Вижте fuzz.sh за трите входни разбора.
#   cd tests/native/espidf && FUZZ_SECS=900 ./fuzz_apps.sh [цел ...]
# AVR_SRC = LoRa_radio_node+TTGO; резултат: $FUZZ_OUT/<цел>.log, сривове: $FUZZ_OUT/crash_<цел>_*
cd "$(dirname "$0")"
. ./common.sh
SECS=${FUZZ_SECS:-900}
FD=${FUZZ_OUT:-build_fuzz}
AVR_SRC=${AVR_SRC:-../../../firmware_src/LoRa_radio_node+TTGO}
JOBS=${FUZZ_JOBS:-3}
mkdir -p "$FD"
SAN="-O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"
FLAGS="-std=gnu++20 $SAN -Wno-unused-parameter -Wno-psabi -Wno-unknown-pragmas $RLDEFS"
AVRFLAGS="-std=gnu++17 $SAN -Wno-unused-parameter -I ../fakelibs"

build() {
  case $1 in
    gateway)  clang++ $FLAGS $INC_BASE -I "$A/gateway/main" fuzz/fuzz_gateway.cpp "$A/gateway/main/gw_logic.cpp" $SIM $HAL $CORE $RADIO $NET -o "$FD/$1" ;;
    executor) clang++ $FLAGS $INC_BASE -I "$A/executor/main" fuzz/fuzz_executor.cpp "$A/executor/main/exec_cmd.cpp" $SIM $HAL $CORE $RADIO -o "$FD/$1" ;;
    repeater) clang++ $FLAGS $INC_BASE -I "$A/repeater/main" fuzz/fuzz_repeater.cpp $SIM $HAL $CORE $RADIO -o "$FD/$1" ;;
    ewifi)    clang++ $FLAGS $INC_BASE -I "$A/executor_wifi/main" fuzz/fuzz_ewifi.cpp "$A/executor_wifi/main/ew_logic.cpp" $SIM $HAL $CORE $NET -o "$FD/$1" ;;
    avr_config)
      S="$AVR_SRC/config_avr"
      clang++ $AVRFLAGS -include ../fakelibs/Arduino.h -I "$S" -x c++ "$S/config_avr.ino" -x none fuzz/fuzz_avr_config.cpp ../fakelibs/arduino_mock.cpp ../fakelibs/eeprom_mock.cpp -o "$FD/$1" ;;
    avr_executor)
      S="$AVR_SRC/executor"
      clang++ $AVRFLAGS -I "$S" fuzz/fuzz_avr_executor.cpp ../fakelibs/arduino_mock.cpp ../fakelibs/eeprom_mock.cpp "$S/radio_io.cpp" "$S/queues.cpp" "$S/consumers.cpp" "$S/crypto_common.cpp" "$S/ceiling_counter.cpp" "$S/channel_access.cpp" "$S/radio_timing.cpp" -o "$FD/$1" ;;
  esac
}

TARGETS=${@:-gateway executor repeater ewifi avr_config avr_executor}
ok=""
for t in $TARGETS; do
  echo "=== $t: компилация"
  if build $t > "$FD/$t.build.log" 2>&1; then ok="$ok $t"; else echo "КОМПИЛАЦИЯТА СЕ ПРОВАЛИ"; grep -m8 -E "error" "$FD/$t.build.log"; fi
done
[ "${BUILD_ONLY:-0}" = 1 ] && exit 0
n=0
for t in $ok; do
  mkdir -p "$FD/corpus_$t"
  "$FD/$t" -max_total_time=$SECS -max_len=600 -rss_limit_mb=1500 -timeout=20 -artifact_prefix="$FD/crash_${t}_" "$FD/corpus_$t" > "$FD/$t.log" 2>&1 &
  n=$((n + 1))
  [ $((n % JOBS)) -eq 0 ] && wait
done
wait
for t in $ok; do
  echo "$t: $(grep -E '^#[0-9]+' "$FD/$t.log" | tail -1 | cut -c1-90) | сривове: $(ls "$FD"/crash_${t}_* 2>/dev/null | wc -l)"
done
