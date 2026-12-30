#ifndef ZIGBEE_BRIDGE_CONFIG_H
#define ZIGBEE_BRIDGE_CONFIG_H

#include <stdint.h>

#define ZIGBEE_MODE_NATIVE 0
#define ZIGBEE_MODE_BRIDGE 1
#define ZIGBEE_BRIDGE_DEFAULT_PORT 6638

// Small packed record stored in ConfigStore under the "zigbee" key.
#pragma pack(push, 1)
struct ZigbeeModeConfig {
  uint8_t key;
  uint8_t mode;
  uint16_t port;
};
#pragma pack(pop)

inline bool zigbeeModeIsValid(uint8_t mode) {
  return mode == ZIGBEE_MODE_NATIVE || mode == ZIGBEE_MODE_BRIDGE;
}

inline bool zigbeePortIsValid(uint16_t port) { return port >= 1; }

inline void zigbeeModeConfigDefault(ZigbeeModeConfig& config) {
  config.key = 0;
  config.mode = ZIGBEE_MODE_NATIVE;
  config.port = ZIGBEE_BRIDGE_DEFAULT_PORT;
}

inline void zigbeeModeConfigSanitize(ZigbeeModeConfig& config) {
  config.key = 0;
  if (!zigbeeModeIsValid(config.mode)) config.mode = ZIGBEE_MODE_NATIVE;
  if (!zigbeePortIsValid(config.port)) {
    config.port = ZIGBEE_BRIDGE_DEFAULT_PORT;
  }
}

#endif
