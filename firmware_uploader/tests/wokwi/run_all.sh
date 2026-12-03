#!/usr/bin/env bash
# Пуска Wokwi тестовете (след build.sh). Токенът се взема от WOKWI_CLI_TOKEN. Всяко пускане хаби CI минути.
#   ./run_all.sh [тест ...]       без аргументи: всички от cases/list.tsv
cd "$(dirname "$0")"
CLI=${WOKWI_CLI:-D:/agro-tools/wokwi-cli/wokwi-cli.exe}
while read -r name app var timeout heap <&3; do
  if [ $# -gt 0 ]; then case " $* " in *" $name "*) ;; *) continue ;; esac; fi
  extra=()
  [ "$heap" = 1 ] && extra=(--heap-interval 500 --heap-csv out/heap.csv)
  ( cd "cases/$name" && "$CLI" . --scenario test.yaml --timeout "$timeout" "${extra[@]}" > out/run.log 2>&1 < /dev/null ); rc=$?
  log="cases/$name/out/run.log"
  echo "$name: код $rc | PEER OK $(grep -c 'PEER OK' "$log") | PEER FAIL $(grep -c 'PEER FAIL' "$log") | $(grep -E 'Scenario completed|Timeout:|API Error|Error:' "$log" | tail -1 | cut -c1-120)"
done 3< cases/list.tsv
