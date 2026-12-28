#include "diagnostics.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>

namespace diagnostics {
namespace {
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
Journal journal;
}  // namespace

void Record(Event event) {
    portENTER_CRITICAL(&lock);
    journal.Record(event, esp_timer_get_time() / 1000);
    portEXIT_CRITICAL(&lock);
}

Journal Snapshot() {
    portENTER_CRITICAL(&lock);
    Journal result = journal;
    portEXIT_CRITICAL(&lock);
    return result;
}
}  // namespace diagnostics
