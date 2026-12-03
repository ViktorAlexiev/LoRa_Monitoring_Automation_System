// libFuzzer: JSON от MQTT (команди към gateway-я и към executor-а с Wi-Fi) през JsonDoc/JsonOut.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <string>

#include "cJSON.h"
#include "json_util.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  JsonDoc d((const char *)data, size);
  if (d.valid()) {
    char small[8];
    jsonGetString(d.root(), "id", small, sizeof(small));
    jsonGetString(d.root(), "M_ID", small, sizeof(small));
    jsonGetString(d.root(), "C_ID", small, sizeof(small));
    jsonGetString(d.root(), "com", small, sizeof(small));
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(d.root(), "consumers");
    if (arr && cJSON_IsArray(arr)) {
      const cJSON *el = nullptr;
      cJSON_ArrayForEach(el, arr) {
        char a[8];
        jsonGetString(el, "id", a, sizeof(a));
        jsonGetString(el, "pin", a, sizeof(a));
      }
    }
  }
  // изходът: произволен текст като стойност не бива да чупи JSON или буфера
  std::string v((const char *)data, size);
  JsonOut w;
  w.beginObject().str("k", v.c_str()).num("n", (int32_t)size).endObject();
  char out[64];
  size_t len = 0;
  if (w.ok()) w.print(out, sizeof(out), &len);
  return 0;
}
