#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool broadcast_init(void);
bool broadcast_has_recording(void);
bool broadcast_record(int seconds);
bool broadcast_start(void);
bool broadcast_stop(void);
bool broadcast_clear(void);
bool broadcast_is_active(void);

#ifdef __cplusplus
}
#endif
