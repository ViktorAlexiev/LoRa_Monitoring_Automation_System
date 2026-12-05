// Симулаторът позволява опашки/закъснения само вътре в задача: една постоянна задача изпълнява всеки вход на фъзера.
#pragma once
#include <stdlib.h>
#include <functional>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sim.h"

static std::function<void()> g_fzJob;

static void fzWorker(void *) {
  for (;;) {
    if (g_fzJob) {
      g_fzJob();
      g_fzJob = nullptr;
    }
    vTaskDelay(1);
  }
}

static inline void fzRun(const std::function<void()> &job) {
  static bool booted = [] {
    sim::reset();
    sim::boot(reinterpret_cast<void (*)(void)>(fzWorker));
    atexit([] { sim::reset(); });          // задачата се спира, преди да се разрушат нишките на симулатора
    return true;
  }();
  (void)booted;
  g_fzJob = job;
  while (g_fzJob) sim::run_for_ms(5);
}
