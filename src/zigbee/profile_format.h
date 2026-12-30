#ifndef ZIGBEE_PROFILE_FORMAT_H
#define ZIGBEE_PROFILE_FORMAT_H

#include <stdint.h>

// Zigbee device profile binary format, version 2.
// The firmware and the web UI share this header through vuesp-struct
// (scripts/generators/zigbee-profile.mjs). Do not reorder fields.

#define ZIGBEE_PROFILE_FORMAT_VERSION 2
#define ZIGBEE_PROFILE_MAGIC "VPZ2"
#define ZIGBEE_PROFILE_HEADER_SIZE 12

#define ZIGBEE_PROFILE_MAX_BINDS 4
#define ZIGBEE_PROFILE_MAX_REPORTS 8
#define ZIGBEE_PROFILE_MAX_ATTRS 16
#define ZIGBEE_PROFILE_MAX_COMMANDS 8
#define ZIGBEE_PROFILE_MAX_ACTIONS 12
#define ZIGBEE_PROFILE_MAX_GESTURES 4

// Attribute/display units. The unit only affects how the web UI renders the
// value; the raw ZCL value is always kept in ZigbeeAttr.
enum zigbeeUnit : uint8_t {
  ZIGBEEUNIT_NONE = 0,     // no suffix
  ZIGBEEUNIT_C = 1,        // degrees Celsius
  ZIGBEEUNIT_PERCENT = 2,  // percent
  ZIGBEEUNIT_VOLT = 3,     // volts
  ZIGBEEUNIT_AMP = 4,      // amperes
  ZIGBEEUNIT_WATT = 5,     // watts
  ZIGBEEUNIT_HPA = 6,      // hectopascals
  ZIGBEEUNIT_LUX = 7,      // lux
  ZIGBEEUNIT_PPM = 8,      // parts per million
  ZIGBEEUNIT_BOOL = 9,     // on/off or boolean text
};

// Action flags.
enum zigbeeActionFlags : uint8_t {
  ZIGBEEACTIONFLAGS_MANUFACTURER = 1,   // bit0: require manufacturerCode from ZCL header
  ZIGBEEACTIONFLAGS_MATCH_PAYLOAD = 2,  // bit1: compare leading payload bytes
  ZIGBEEACTIONFLAGS_NAMED_ONLY = 4,     // bit2: action names actionId, does not match frames
};

enum zigbeeGestureKind : uint8_t {
  ZIGBEEGESTURE_PRESS_RELEASE = 0, // attr value press/release + hold timer
  ZIGBEEGESTURE_CLICK_COUNT = 1,   // attr value N -> single/double/triple/quadruple/many
};

#pragma pack(push, 1)

struct ZigbeeBindDef {
  uint8_t endpoint;    // source endpoint on the device
  uint16_t cluster;    // cluster to bind to the coordinator
};

struct ZigbeeReportDef {
  uint8_t endpoint;           // source endpoint
  uint16_t cluster;           // cluster id
  uint16_t attr;              // attribute id
  uint8_t type;               // ZCL data type
  uint8_t flags;              // bit0: manufacturer-specific
  uint16_t manufacturerCode;  // manufacturer code for bit0
  uint16_t minInterval;       // seconds
  uint16_t maxInterval;       // seconds
  uint16_t reportable;        // reportable change for analog types
};

struct ZigbeeAttrDef {
  uint8_t endpoint;    // endpoint (0 = any)
  uint16_t cluster;    // cluster id
  uint16_t attr;       // attribute id
  uint8_t type;        // expected ZCL data type
  uint8_t flags;       // reserved, keep 0
  char name[20];       // human-readable attribute name
  int16_t scale;       // decimal exponent: display = value * 10^scale (0 = 1, -2 = 0.01)
  uint8_t unit;        // zigbeeUnit value
};

struct ZigbeeCommandDef {
  uint8_t endpoint;           // endpoint (0 = any)
  uint16_t cluster;           // cluster id
  uint8_t command;            // command id
  uint8_t flags;              // bit0: manufacturer-specific
  uint16_t manufacturerCode;  // manufacturer code for bit0
  char name[20];              // human-readable command name
};

struct ZigbeeActionDef {
  uint8_t endpoint;           // endpoint (0 = any)
  uint16_t cluster;           // cluster id
  uint8_t command;            // command id
  uint8_t flags;              // bit0: manufacturer-specific, bit1: match payload
  uint16_t manufacturerCode;  // manufacturer code for bit0
  uint8_t payloadLen;         // compared payload bytes (0..8)
  uint8_t payload[8];         // expected leading payload bytes
  uint8_t actionId;           // script event action id
  char name[16];              // action name shown in logs and API
};

struct ZigbeeGestureDef {
  uint8_t endpoint;           // endpoint (0 = any)
  uint16_t cluster;           // cluster id
  uint16_t attr;              // attribute id
  uint8_t type;               // expected ZCL type (0 = any)
  uint8_t flags;              // bit0: manufacturer-specific
  uint16_t manufacturerCode;  // manufacturer code for bit0
  uint8_t kind;               // zigbeeGestureKind
  uint8_t pressValue;         // kind 0: value for press (e.g. 0)
  uint8_t releaseValue;       // kind 0: value for release (e.g. 1)
  uint16_t holdMs;            // kind 0: hold timeout ms (0 = no hold)
  uint8_t singleActionId;     // action id for single click
  uint8_t doubleActionId;     // action id for double click
  uint8_t tripleActionId;     // action id for triple click
  uint8_t quadrupleActionId;  // action id for quadruple click
  uint8_t manyActionId;       // action id for many clicks
  uint8_t holdActionId;       // action id for hold
  uint8_t releaseActionId;    // action id for release
};

struct ZigbeeProfile {
  uint8_t version;            // profile struct version, currently 2
  char manufacturer[24];      // Basic manufacturer name
  char model[24];             // Basic model identifier
  uint8_t bindCount;
  ZigbeeBindDef binds[4];
  uint8_t reportCount;
  ZigbeeReportDef reports[8];
  uint8_t attrCount;
  ZigbeeAttrDef attrs[16];
  uint8_t commandCount;
  ZigbeeCommandDef commands[8];
  uint8_t actionCount;
  ZigbeeActionDef actions[12];
  uint8_t gestureCount;       // number of gesture definitions
  ZigbeeGestureDef gestures[4]; // gesture definitions
};

#pragma pack(pop)

#include "./profile.generated.h"

#endif
