#ifndef ZIGBEE_ZCL_H
#define ZIGBEE_ZCL_H

#include <stddef.h>
#include <stdint.h>

// Pure Zigbee Cluster Library codec helpers (no Arduino dependencies).

// Frame control bits.
#define ZCL_FC_TYPE_MASK 0x03
#define ZCL_FC_MANUFACTURER 0x04
#define ZCL_FC_DIRECTION 0x08
#define ZCL_FC_DISABLE_DEFAULT_RSP 0x10
#define ZCL_FC_TYPE_GENERAL 0x00
#define ZCL_FC_TYPE_CLUSTER 0x01

// General commands.
#define ZCL_CMD_READ_ATTRIBUTES 0x00
#define ZCL_CMD_READ_ATTRIBUTES_RSP 0x01
#define ZCL_CMD_CONFIGURE_REPORTING 0x06
#define ZCL_CMD_CONFIGURE_REPORTING_RSP 0x07
#define ZCL_CMD_WRITE_ATTRIBUTES 0x02
#define ZCL_CMD_REPORT_ATTRIBUTES 0x0A
#define ZCL_CMD_DEFAULT_RESPONSE 0x0B

// Cluster-specific commands used by the module.
#define ZCL_ONOFF_CMD_OFF 0x00
#define ZCL_ONOFF_CMD_ON 0x01
#define ZCL_ONOFF_CMD_TOGGLE 0x02
#define ZCL_LEVEL_CMD_MOVE_TO_LEVEL_WITH_ONOFF 0x04
#define ZCL_IAS_CMD_ZONE_STATUS_CHANGE_NOTIFICATION 0x00
#define ZCL_IAS_CMD_ZONE_ENROLL_REQUEST 0x01
#define ZCL_IAS_CMD_ZONE_ENROLL_RESPONSE 0x00
#define ZCL_COLOR_CMD_MOVE_TO_COLOR_TEMPERATURE 0x0A
#define ZCL_COVER_CMD_UP_OPEN 0x00
#define ZCL_COVER_CMD_DOWN_CLOSE 0x01
#define ZCL_COVER_CMD_STOP 0x02
#define ZCL_COVER_CMD_GO_TO_LIFT_PERCENTAGE 0x05
#define ZCL_LOCK_CMD_LOCK_DOOR 0x00
#define ZCL_LOCK_CMD_UNLOCK_DOOR 0x01
#define ZCL_THERMOSTAT_ATTR_OCCUPIED_HEATING_SETPOINT 0x0012

// Common cluster ids.
#define ZCL_CLUSTER_BASIC 0x0000
#define ZCL_CLUSTER_POWER 0x0001
#define ZCL_CLUSTER_DOOR_LOCK 0x0101
#define ZCL_CLUSTER_WINDOW_COVERING 0x0102
#define ZCL_CLUSTER_ON_OFF 0x0006
#define ZCL_CLUSTER_LEVEL 0x0008
#define ZCL_CLUSTER_ANALOG_INPUT 0x000C
#define ZCL_CLUSTER_ILLUMINANCE 0x0400
#define ZCL_CLUSTER_TEMPERATURE 0x0402
#define ZCL_CLUSTER_PRESSURE 0x0403
#define ZCL_CLUSTER_HUMIDITY 0x0405
#define ZCL_CLUSTER_OCCUPANCY 0x0406
#define ZCL_CLUSTER_CO2 0x040D
#define ZCL_CLUSTER_IAS_ZONE 0x0500
#define ZCL_CLUSTER_METERING 0x0702
#define ZCL_CLUSTER_ELECTRICAL 0x0B04
#define ZCL_CLUSTER_THERMOSTAT 0x0201
#define ZCL_CLUSTER_COLOR_CONTROL 0x0300
#define ZCL_CLUSTER_TUYA 0xEF00

// Tuya cluster-specific commands with the data-point report layout.
#define ZCL_TUYA_CMD_DATA_RESPONSE 0x01
#define ZCL_TUYA_CMD_DATA_REPORT 0x02
#define ZCL_TUYA_CMD_DATA_REPORT_05 0x05
#define ZCL_TUYA_CMD_DATA_REPORT_06 0x06
#define ZCL_TUYA_CMD_DATA_REPORT_ALT 0x0A

// Tuya data-point value types.
#define ZCL_TUYA_DATATYPE_RAW 0x00
#define ZCL_TUYA_DATATYPE_BOOL 0x01
#define ZCL_TUYA_DATATYPE_NUMBER 0x02
#define ZCL_TUYA_DATATYPE_STRING 0x03
#define ZCL_TUYA_DATATYPE_ENUM 0x04
#define ZCL_TUYA_DATATYPE_BITMAP 0x05

// Data types.
#define ZCL_TYPE_BOOL 0x10
#define ZCL_TYPE_BITMAP8 0x18
#define ZCL_TYPE_BITMAP16 0x19
#define ZCL_TYPE_BITMAP24 0x1A
#define ZCL_TYPE_BITMAP32 0x1B
#define ZCL_TYPE_UINT8 0x20
#define ZCL_TYPE_UINT16 0x21
#define ZCL_TYPE_UINT24 0x22
#define ZCL_TYPE_UINT32 0x23
#define ZCL_TYPE_UINT40 0x24
#define ZCL_TYPE_UINT48 0x25
#define ZCL_TYPE_UINT56 0x26
#define ZCL_TYPE_UINT64 0x27
#define ZCL_TYPE_INT8 0x28
#define ZCL_TYPE_INT16 0x29
#define ZCL_TYPE_INT24 0x2A
#define ZCL_TYPE_INT32 0x2B
#define ZCL_TYPE_INT40 0x2C
#define ZCL_TYPE_INT48 0x2D
#define ZCL_TYPE_INT56 0x2E
#define ZCL_TYPE_INT64 0x2F
#define ZCL_TYPE_ENUM8 0x30
#define ZCL_TYPE_ENUM16 0x31
#define ZCL_TYPE_SINGLE 0x39
#define ZCL_TYPE_OCTET_STRING 0x41
#define ZCL_TYPE_CHAR_STRING 0x42
#define ZCL_TYPE_LONG_OCTET_STRING 0x43
#define ZCL_TYPE_LONG_CHAR_STRING 0x44
#define ZCL_TYPE_STRUCT 0x4C
#define ZCL_TYPE_IEEE 0xF0

struct ZclHeader {
  uint8_t frameControl;
  uint16_t manufacturer;
  uint8_t tsn;
  uint8_t command;
};

enum class ZclValueKind : uint8_t {
  Invalid = 0,
  Bool,
  Unsigned,
  Signed,
  Float,
  String,
  Bytes,
};

struct ZclValue {
  uint8_t type;
  ZclValueKind kind;
  const uint8_t* data;
  uint16_t len;
  uint64_t uintValue;
  int64_t intValue;
  double floatValue;
};

struct ZclAttrItem {
  uint16_t attrId;
  uint8_t type;
  uint8_t status;
  const uint8_t* value;
  uint16_t valueLen;
};

struct ZclZoneStatus {
  uint16_t zoneStatus;
  uint8_t extendedStatus;
  uint8_t zoneId;
  uint16_t delay;
};

struct ZclTuyaDpValue {
  uint8_t dp;
  uint8_t datatype;
  const uint8_t* data;
  uint8_t len;
};

bool zclHeaderManufacturerSpecific(const ZclHeader& header);
uint8_t zclHeaderFrameType(const ZclHeader& header);
bool zclHeaderServerToClient(const ZclHeader& header);

size_t zclEncodeHeader(uint8_t* out, size_t capacity, uint8_t frameControl,
                       uint16_t manufacturer, uint8_t tsn, uint8_t command);
bool zclParseHeader(const uint8_t* data, size_t len, ZclHeader& header,
                    size_t& payloadOffset);

// Returns the encoded size of a ZCL value (including string length prefixes),
// or -1 when the type is unknown or the buffer is too short.
int zclTypeEncodedSize(uint8_t type, const uint8_t* data, size_t len);
bool zclDecodeValue(const uint8_t* data, size_t len, uint8_t type,
                    ZclValue& value, size_t& consumed);

// Size of the reportable change field for a ZCL data type. Discrete types
// (bool, bitmaps, enums, strings) return 0: no reportable change is encoded.
uint8_t zclReportableChangeSize(uint8_t type);

size_t zclBuildReadAttributes(uint8_t* out, size_t capacity, uint8_t tsn,
                              const uint16_t* attrs, uint8_t count,
                              uint16_t manufacturer = 0,
                              bool manufacturerSpecific = false);
size_t zclBuildConfigureReporting(uint8_t* out, size_t capacity, uint8_t tsn,
                                  uint16_t attr, uint8_t type,
                                  uint16_t minInterval, uint16_t maxInterval,
                                  uint16_t reportable,
                                  uint16_t manufacturer = 0,
                                  bool manufacturerSpecific = false);
size_t zclBuildOnOff(uint8_t* out, size_t capacity, uint8_t tsn, uint8_t command,
                     uint16_t manufacturer = 0,
                     bool manufacturerSpecific = false);
size_t zclBuildLevelMoveToLevelWithOnOff(uint8_t* out, size_t capacity,
                                         uint8_t tsn, uint8_t level,
                                         uint16_t transition,
                                         uint16_t manufacturer = 0,
                                         bool manufacturerSpecific = false);
size_t zclBuildZoneEnrollResponse(uint8_t* out, size_t capacity, uint8_t tsn,
                                  uint8_t enrollCode, uint8_t zoneId,
                                  uint16_t manufacturer = 0,
                                  bool manufacturerSpecific = false);

// Decodes a ZCL numeric attribute to a normalized double. Returns false for
// string/byte types. Profile scaling (scale != 0 or unit != 0) overrides the
// built-in temperature/humidity/illuminance/power rules when requested.
bool zclDecodeAttrNumber(uint16_t cluster, uint16_t attr, uint8_t type,
                         const uint8_t* raw, uint8_t len,
                         bool hasProfileScaling, int16_t scale, uint8_t unit,
                         double& out);

// Resolves a built-in attribute name (temperature, humidity, ...) to its
// cluster and attribute id. Matching is ASCII case-insensitive.
bool zclResolveAttrName(const char* name, uint16_t& cluster, uint16_t& attr);

// Parsers return the number of records stored in items, or -1 on malformed
// input. status is 0 for report records.
int zclParseReadAttributesRsp(const uint8_t* data, size_t len,
                              ZclAttrItem* items, size_t maxItems);
int zclParseReportAttributes(const uint8_t* data, size_t len,
                             ZclAttrItem* items, size_t maxItems);
bool zclParseDefaultResponse(const uint8_t* data, size_t len,
                             uint8_t& commandId, uint8_t& status);
bool zclParseZoneStatusNotification(const uint8_t* data, size_t len,
                                    ZclZoneStatus& status);
bool zclParseZoneEnrollRequest(const uint8_t* data, size_t len,
                               uint16_t& zoneType, uint16_t& manufacturerCode);

// Parses a Tuya 0xEF00 data-point report payload: uint16 LE sequence number
// followed by [dp:u8][datatype:u8][len_hi:u8][len_lo:u8][data:len] records.
// Returns the number of records or -1 on malformed input/overflow.
int zclParseTuyaDpReport(const uint8_t* payload, size_t len,
                         ZclTuyaDpValue* out, int max);

// Converts a Tuya data-point value into a ZCL-typed little-endian raw value.
// outRaw must hold at least 8 bytes. outNumeric is true for bool/number/enum/
// bitmap; outSigned is set for number, outUnsigned for unsigned types.
bool zclDecodeTuyaDpValue(uint8_t datatype, const uint8_t* data, uint8_t len,
                          uint8_t& outType, uint8_t* outRaw, uint8_t& outLen,
                          bool& outNumeric, int64_t& outSigned,
                          uint64_t& outUnsigned);

#endif
