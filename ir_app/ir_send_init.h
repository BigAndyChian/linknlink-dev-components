#pragma once

#ifdef __cplusplus

#include "esphome/components/remote_transmitter/remote_transmitter.h"

extern esphome::remote_transmitter::RemoteTransmitterComponent *remote_transmitter_id;

void ir_send_init(void);

#endif
