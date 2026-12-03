#!/usr/bin/env bash
# Фъзване (libFuzzer, clang) на входовете от външния свят: радио пакети, настройки по USB, JSON от MQTT.
#   cd tests/native/espidf && FW=<път до прошивката> FUZZ_SECS=60 ./fuzz.sh
# Резултат: build_fuzz/fuzz_<цел>.log; при срив - build_fuzz/crash_<цел>_* (входът, който го предизвиква).
cd "$(dirname "$0")"
. ./common.sh
SECS=${FUZZ_SECS:-60}
FD=${FUZZ_OUT:-build_fuzz}
mkdir -p "$FD"
FLAGS="-std=gnu++20 -O1 -g -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer -Wno-unused-parameter -Wno-psabi -Wno-unknown-pragmas $RLDEFS"

seed() { # seed <цел> <име> <съдържание>
  mkdir -p "$FD/corpus_$1"; printf '%s' "$3" > "$FD/corpus_$1/seed_$2"
}
seed cfg valid 'CFG:{"id":"E007","freq":"433000000","sf":"7","bw":"125000","key":"00112233445566778899aabbccddeeff","consumers":[{"id":"V01","pin":"4"},{"id":"P01","pin":"5"}],"net":"1","wifi_ssid":"Farm","mqtt_ip":"10.0.0.2"}'
seed cfg bad 'CFG:{"id":"A","consumers":[{"id":"V01","pin":"99"}]}'
seed json cmd '{"M_ID":"E007","C_ID":"V01","com":"A1"}'
seed json cfg '{"id":"E007","consumers":[{"id":"V01","pin":"4"}]}'

rc=0
for t in crypto cfg json; do
  case $t in
    cfg) SRCS="$SIM $HAL $CORE $CFG" ;;
    *)   SRCS="$SIM $HAL $CORE" ;;
  esac
  echo "=== fuzz_$t: компилация"
  if ! clang++ $FLAGS $INC_BASE "fuzz/fuzz_$t.cpp" $SRCS -o "$FD/fuzz_$t" > "$FD/fuzz_$t.build.log" 2>&1; then
    echo "КОМПИЛАЦИЯТА СЕ ПРОВАЛИ (виж $FD/fuzz_$t.build.log)"; tail -15 "$FD/fuzz_$t.build.log"; rc=1; continue
  fi
  mkdir -p "$FD/corpus_$t"
  echo "=== fuzz_$t: $SECS s"
  "$FD/fuzz_$t" -max_total_time=$SECS -max_len=300 -artifact_prefix="$FD/crash_${t}_" "$FD/corpus_$t" > "$FD/fuzz_$t.log" 2>&1
  r=$?
  tail -4 "$FD/fuzz_$t.log"
  if [ $r -ne 0 ]; then echo ">>> fuzz_$t: НАМЕРЕН СРИВ (код $r)"; rc=1; fi
done
exit $rc
