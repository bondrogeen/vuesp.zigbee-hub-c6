#ifndef ZIGBEE_H
#define ZIGBEE_H

#include <stddef.h>
#include <stdint.h>

#include "./profile_format.h"
#include "./zigbee_bridge_config.h"

#define ZIGBEE_MAX_DEVICES 32
#define ZIGBEE_MAX_ENDPOINTS 8
#define ZIGBEE_MAX_IN_CLUSTERS 12
#define ZIGBEE_MAX_OUT_CLUSTERS 6
#define ZIGBEE_MAX_ATTRS 32
#define ZIGBEE_ATTR_RAW_BYTES 8
#define ZIGBEE_NAME_LEN 24
#define ZIGBEE_RAW_FRAMES 32
#define ZIGBEE_RAW_PAYLOAD 16
#define ZIGBEE_LAST_ACTIONS 8
#define ZIGBEE_RAWCMD_MAX_PAYLOAD 32

#define ZIGBEE_ENDPOINT 1
#define ZIGBEE_PROFILE_HA 0x0104
#define ZIGBEE_DEVICE_ID 0x005E
#define ZIGBEE_ZDO_STATE_COORDINATOR 0x09

#define ZIGBEE_STATE_INIT 0
#define ZIGBEE_STATE_STARTING 1
#define ZIGBEE_STATE_READY 2
#define ZIGBEE_STATE_ERROR 3

#define ZIGBEE_ERR_NONE 0
#define ZIGBEE_ERR_TIMEOUT 1
#define ZIGBEE_ERR_BAD_FRAME 2
#define ZIGBEE_ERR_TX 3
#define ZIGBEE_ERR_UNEXPECTED_SRSP 4
#define ZIGBEE_ERR_RX_OVERFLOW 5
#define ZIGBEE_ERR_PING 10
#define ZIGBEE_ERR_VERSION 11
#define ZIGBEE_ERR_AF_REGISTER 12
#define ZIGBEE_ERR_BDB_START 13
#define ZIGBEE_ERR_ZDO_STARTUP 14
#define ZIGBEE_ERR_SREQ_STATUS 15
#define ZIGBEE_ERR_AF_DATA 16
#define ZIGBEE_ERR_QUEUE_FULL 17
#define ZIGBEE_ERR_SYS_RESET 18

struct ZigbeeEndpoint {
  uint8_t endpoint;
  uint16_t profile;
  uint16_t deviceId;
  uint8_t inCount;
  uint16_t inClusters[ZIGBEE_MAX_IN_CLUSTERS];
  uint8_t outCount;
  uint16_t outClusters[ZIGBEE_MAX_OUT_CLUSTERS];
};

struct ZigbeeAttr {
  uint16_t cluster;
  uint16_t attr;
  uint32_t updated;
  uint8_t type;
  uint8_t len;
  uint8_t valid;
  uint8_t raw[ZIGBEE_ATTR_RAW_BYTES];
};

struct ZigbeeGestureState {
  uint32_t downAt;
  uint8_t down;
  uint8_t hold;
};

struct ZigbeeDevice {
  uint8_t used;
  uint8_t online;
  uint16_t shortAddr;
  uint8_t ieee[8];
  uint32_t lastSeen;
  char name[ZIGBEE_NAME_LEN];
  char manufacturer[ZIGBEE_NAME_LEN];
  char model[ZIGBEE_NAME_LEN];
  uint8_t endpointCount;
  uint8_t attrCount;
  uint8_t ieeeRequested;
  uint8_t profileApplied;
  uint8_t profileConfigured;
  ZigbeeGestureState gestures[ZIGBEE_PROFILE_MAX_GESTURES];
  uint32_t lastTsnAt;
  uint16_t lastTsnCluster;
  uint8_t lastTsnCommand;
  uint8_t lastTsn;
  uint8_t lastTsnValid;
  ZigbeeEndpoint endpoints[ZIGBEE_MAX_ENDPOINTS];
  ZigbeeAttr attrs[ZIGBEE_MAX_ATTRS];
};

struct ZigbeeRawFrame {
  uint16_t shortAddr;
  uint8_t srcEndpoint;
  uint8_t dstEndpoint;
  uint16_t cluster;
  uint8_t frameControl;
  uint16_t manufacturerCode;
  uint8_t tsn;
  uint8_t command;
  uint8_t payload[ZIGBEE_RAW_PAYLOAD];
  uint8_t payloadLen;
  uint32_t time;
};

struct ZigbeeActionEvent {
  uint16_t shortAddr;
  uint8_t actionId;
  uint8_t value;
  uint32_t time;
  char name[16];
};

void setupZigbee();
void loopZigbee(uint32_t now);

bool zigbeeBridgeMode();
const char* zigbeeModeName();
uint16_t zigbeeBridgePort();
bool zigbeeBridgeClientConnected();
const char* zigbeeBridgeClientIp();

uint8_t zigbeeConfigMode();
uint16_t zigbeeConfigPort();
bool zigbeeRestartRequired();
bool zigbeeSetMode(uint8_t mode);
bool zigbeeSetPort(uint16_t port);
bool zigbeeSetConfig(uint8_t mode, uint16_t port);

uint8_t zigbeeState();
const char* zigbeeStateName();
bool zigbeeReady();
uint8_t zigbeeZdoState();
const char* zigbeeVersion();
uint16_t zigbeePermitRemaining();
uint32_t zigbeeTxCount();
uint32_t zigbeeRxCount();
uint32_t zigbeeErrorCount();
uint8_t zigbeeLastError();

uint8_t zigbeeDeviceCount();
const ZigbeeDevice* zigbeeDeviceAt(uint8_t index);
int zigbeeFindDeviceByShort(uint16_t shortAddr);
int zigbeeFindDeviceByIeeeHex(const char* ieeeHex);

bool zigbeePermitJoin(uint8_t seconds);
bool zigbeeResetNetwork();
bool zigbeeSetName(uint16_t shortAddr, const char* name);
bool zigbeeOnOff(uint16_t shortAddr, uint8_t endpoint, uint8_t command);
bool zigbeeLevel(uint16_t shortAddr, uint8_t endpoint, uint8_t level,
                 uint16_t transition);
bool zigbeeReadAttr(uint16_t shortAddr, uint8_t endpoint, uint16_t cluster,
                    uint16_t attr);
bool zigbeeRawCommand(uint16_t shortAddr, uint8_t endpoint, uint16_t cluster,
                      uint8_t command, const uint8_t* payload,
                      uint8_t payloadLen, uint16_t manufacturerCode,
                      bool clusterSpecific);
bool zigbeeRemove(uint16_t shortAddr);
void zigbeeReapplyProfiles();

uint8_t zigbeeRawCount();
bool zigbeeRawAt(uint8_t index, ZigbeeRawFrame& out);
void zigbeeRawClear();

uint8_t zigbeeActionCount();
bool zigbeeActionAt(uint8_t index, ZigbeeActionEvent& out);
void zigbeeActionsClear();

bool zigbeeAttrNumber(uint16_t cluster, uint16_t attr, const ZigbeeAttr& item,
                      const ZigbeeAttrDef* def, double& out);

void zigbeeFormatIeeeHex(const uint8_t ieee[8], char out[17]);
bool zigbeeParseIeeeHex(const char* text, uint8_t ieee[8]);

#endif
