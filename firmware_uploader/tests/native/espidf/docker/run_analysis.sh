#!/usr/bin/env bash
# Пуска се ВЪТРЕ в контейнера agro-analysis. /src = firmware_uploader (само за четене), /out = папка за резултатите.
#   docker run --rm -v <firmware_uploader>:/src:ro -v <резултати>:/out agro-analysis bash /src/tests/native/espidf/docker/run_analysis.sh
# Всяка стъпка е независима: провал на една не спира останалите. Резултатът е в /out (журнали + SUMMARY.txt).
set -u
W=/work
OUT=/out
FUZZ_SECS=${FUZZ_SECS:-60}
STEPS=${STEPS:-1,2,3,4,5,6,7,8,9}      # напр. STEPS=1,5 - само тестовете и покритието
want() { case ",$STEPS," in *",$1,"*) return 0;; esac; return 1; }
rm -rf "$W"; mkdir -p "$W/firmware_src" "$W/tests"
cp -r "/src/firmware_src/ESP32_PCB(temp_hum)_ESPIDF" "$W/firmware_src/esp"
cp -r "/src/firmware_src/LoRa_radio_node+TTGO" "$W/firmware_src/avr"
cp -r /src/tests/native "$W/tests/native"
rm -rf "$W/tests/native/espidf/build" "$W/firmware_src/esp/docs"; find "$W" -name '*.exe' -delete
find "$W/firmware_src/avr" -type d -name build -prune -exec rm -rf {} + 2>/dev/null
export FW="$W/firmware_src/esp"
SUM="$OUT/SUMMARY.txt"; : > "$SUM"
note() { echo "$*" | tee -a "$SUM"; }
TARGETS="rtos core radio net sensor executor repeater gateway executor_wifi config"
cd "$W/tests/native/espidf"

# ---- 1. тестове без санитайзери (като досега, но на Linux с нишки) ----
if want 1; then
note "== 1. тестове на ESP-IDF прошивките (g++ $(g++ -dumpversion))"
for t in $TARGETS; do
  OUT_D=build LIBDIR=build ./run_espidf.sh $t > "$OUT/01_$t.log" 2>&1; rc=$?
  note "  $t: $([ $rc -eq 0 ] && echo ПРОМИНАВА || echo "ПРОВАЛ (код $rc)")  $(grep -c '\[FAIL\]' "$OUT/01_$t.log") неуспешни проверки"
done
fi
# ---- 2. същите тестове с AddressSanitizer + UBSan ----
if want 2; then
note "== 2. тестове с AddressSanitizer + UBSan"
export ASAN_OPTIONS=detect_leaks=1:abort_on_error=0:print_summary=1 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0
for t in $TARGETS; do
  STATIC="" EXTRA_CXXFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" OUT=build_asan LIBDIR=build_asan ./run_espidf.sh $t > "$OUT/02_asan_$t.log" 2>&1; rc=$?
  note "  $t: код $rc, ASan/UBSan съобщения: $(grep -cE 'ERROR: AddressSanitizer|ERROR: LeakSanitizer|runtime error:' "$OUT/02_asan_$t.log")"
done
fi
# ---- 3. valgrind (динамично, без санитайзери) ----
if want 3; then
note "== 3. valgrind"
for t in core net repeater executor_wifi; do
  STATIC="" OUT=build_dyn LIBDIR=build_dyn ./run_espidf.sh $t > "$OUT/03_build_$t.log" 2>&1
  if [ -x build_dyn/$t.exe ]; then
    timeout 1500 valgrind -q --error-exitcode=9 --leak-check=full --show-leak-kinds=definite,indirect build_dyn/$t.exe > "$OUT/03_valgrind_$t.log" 2>&1; rc=$?
    note "  $t: код $rc, valgrind грешки: $(grep -c '==[0-9]*== ' "$OUT/03_valgrind_$t.log")"
  else note "  $t: няма изпълним файл"; fi
done
fi
# ---- 4. heaptrack: паметта по време на тестовете на gateway-я (cJSON/MQTT път) ----
if want 4; then
note "== 4. heaptrack (gateway, executor_wifi)"
for t in gateway executor_wifi; do
  STATIC="" OUT=build_dyn LIBDIR=build_dyn ./run_espidf.sh $t > "$OUT/04_build_$t.log" 2>&1
  if [ -x build_dyn/$t.exe ]; then
    ( cd build_dyn && timeout 1500 heaptrack -o "/tmp/ht_$t" ./$t.exe > "$OUT/04_heaptrack_run_$t.log" 2>&1 )
    f=$(ls /tmp/ht_$t*.zst /tmp/ht_$t*.gz 2>/dev/null | head -1)
    if [ -n "$f" ]; then
      heaptrack_print "$f" > "$OUT/04_heaptrack_full_$t.txt" 2>/dev/null
      grep -E "total runtime|calls to allocation functions:|temporary memory allocations|peak heap memory consumption|peak RSS|total memory leaked" "$OUT/04_heaptrack_full_$t.txt" > "$OUT/04_heaptrack_$t.txt"
      note "  $t: $(tr '
' ';' < "$OUT/04_heaptrack_$t.txt")"
    else note "  $t: няма изход от heaptrack"; fi
  fi
done
fi
# ---- 5. покритие (gcov/gcovr) ----
if want 5; then
note "== 5. покритие на редове (gcov/gcovr)"
for t in $TARGETS; do
  STATIC="" EXTRA_CXXFLAGS="--coverage -O0" OUT=build_cov LIBDIR=build_cov ./run_espidf.sh $t > "$OUT/05_cov_$t.log" 2>&1
done
gcovr --object-directory build_cov -r "$FW" --gcov-ignore-errors=all --gcov-ignore-parse-errors=all --filter ".*/components/.*" --filter ".*/apps/.*/main/.*" --print-summary --txt "$OUT/05_coverage.txt" > "$OUT/05_summary.txt" 2>&1
note "  $(grep -E '^lines:' "$OUT/05_summary.txt" | head -1)  $(grep -E '^branches:' "$OUT/05_summary.txt" | head -1)"
fi
# ---- 6. cppcheck ----
if want 6; then
note "== 6. cppcheck $(cppcheck --version)"
CPPF="--enable=warning,style,performance,portability --inconclusive --std=c++20 --language=c++ -DESP_PLATFORM --suppress=missingIncludeSystem --suppress=unusedFunction --template={file}:{line}:{severity}:{id}:{message} -q"
cppcheck $CPPF -I "$FW/components/agro_core/include" -I "$FW/components/agro_hal/include" -I "$FW/components/agro_radio/include" -I "$FW/components/agro_net/include" -I "$FW/components/agro_cfg/include" -I "$FW/components/agro_board/include" "$FW/components" "$FW/apps" > "$OUT/06_cppcheck_esp.txt" 2>&1
cppcheck $CPPF "$W/firmware_src/avr" > "$OUT/06_cppcheck_avr.txt" 2>&1
note "  ESP-IDF: $(grep -c ':' "$OUT/06_cppcheck_esp.txt") съобщения;  AVR/TTGO: $(grep -c ':' "$OUT/06_cppcheck_avr.txt") съобщения"
fi
# ---- 7. clang-tidy и GCC -fanalyzer ----
if want 7; then
note "== 7. clang-tidy $(clang-tidy --version | head -1 | tr -s ' ')"
. ./common.sh > /dev/null 2>&1
TINC="$INC_BASE"; for a in executor repeater sensor gateway executor_wifi config; do TINC="$TINC -I $A/$a/main"; done
: > "$OUT/07_clang_tidy.txt"; : > "$OUT/07_fanalyzer.txt"
for f in $(find "$C" "$A" -name '*.cpp'); do
  clang-tidy -quiet -checks='-*,bugprone-*,cert-*,clang-analyzer-*,performance-*,portability-*,-bugprone-easily-swappable-parameters,-cert-err58-cpp' "$f" -- -std=gnu++20 $RLDEFS -D__STDC_FORMAT_MACROS $TINC >> "$OUT/07_clang_tidy.txt" 2>&1
  g++ -std=gnu++20 -fanalyzer -fsyntax-only -w $RLDEFS $TINC "$f" >> "$OUT/07_fanalyzer.txt" 2>&1
done
note "  clang-tidy предупреждения: $(grep -c 'warning:' "$OUT/07_clang_tidy.txt");  -fanalyzer: $(grep -c 'warning:' "$OUT/07_fanalyzer.txt")"
fi
# ---- 8. фъзване ----
if want 8; then
note "== 8. фъзване (libFuzzer, $FUZZ_SECS s на цел)"
FUZZ_SECS=$FUZZ_SECS FUZZ_OUT="$OUT/fuzz" ./fuzz.sh > "$OUT/08_fuzz.log" 2>&1
for t in crypto cfg json; do
  l="$OUT/fuzz/fuzz_$t.log"
  if [ -f "$l" ]; then note "  $t: $(grep -E '^#[0-9]+.*(DONE|cov:)' "$l" | tail -1 | cut -c1-110);  сривове: $(ls "$OUT"/fuzz/crash_${t}_* 2>/dev/null | wc -l)"; else note "  $t: не е компилирано (виж 08_fuzz.log)"; fi
done
fi
# ---- 9. AVR/TTGO нативни тестове (с санитайзери) ----
if want 9; then
note "== 9. AVR нативни тестове с ASan+UBSan"
cd "$W/tests/native"
CXX="g++ -std=c++17 -O0 -g -Wall -fsanitize=address,undefined -fno-omit-frame-pointer" SRC="$W/firmware_src/avr" bash ./run_all.sh > "$OUT/09_avr_tests.log" 2>&1; rc=$?
note "  код $rc, ASan/UBSan съобщения: $(grep -cE 'ERROR: AddressSanitizer|runtime error:' "$OUT/09_avr_tests.log")"
fi
note "== край"
