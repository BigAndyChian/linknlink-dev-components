#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void ThreadOtaProcessStart(const char *para);
bool OtaInProgress(void);

#ifdef __cplusplus
}
#endif
