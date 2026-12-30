#ifndef ZIGBEE_SERVICE_H
#define ZIGBEE_SERVICE_H

#include <stdint.h>

void setupZigbee();
void setupZigbeeModule();
void setupZigbeeScriptModule();
void loopZigbee(uint32_t now);

#endif
