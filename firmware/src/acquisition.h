// Time-gated acquisition task: polls PCNT every 10 ms, emits one record per
// ~1 s window with the measured window length.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

namespace acq {

void begin(QueueHandle_t storage_queue);

}  // namespace acq
