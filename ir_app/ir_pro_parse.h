#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Register the IR protocol dumper entities (implemented in C++). */
void ir_proto_entities_register(void);

/* Decode a raw IR waveform against every known protocol and log the result. */
void ir_proto_parse_test(const int *raw, int size);

#ifdef __cplusplus
}
#endif
