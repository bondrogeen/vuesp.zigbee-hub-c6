#include "./zigbee_zcl.h"

#include <math.h>
#include <string.h>

#include "./profile_format.h"

namespace {

uint16_t readLe16(const uint8_t* data) {
  return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

uint32_t readLe32(const uint8_t* data) {
  return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
         ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

void writeLe16(uint8_t* out, uint16_t value) {
  out[0] = (uint8_t)(value & 0xFF);
  out[1] = (uint8_t)(value >> 8);
}

uint64_t readUnsignedLe(const uint8_t* data, uint8_t bytes) {
  uint64_t value = 0;
  for (uint8_t i = 0; i < bytes; i++) {
    value |= ((uint64_t)data[i]) << (8 * i);
  }
  return value;
}

int64_t readSignedLe(const uint8_t* data, uint8_t bytes) {
  const uint64_t raw = readUnsignedLe(data, bytes);
  if (bytes >= 8) return (int64_t)raw;
  const uint64_t signBit = (uint64_t)1 << (bytes * 8 - 1);
  if (raw & signBit) {
    const uint64_t mask = ~(((uint64_t)1 << (bytes * 8)) - 1);
    return (int64_t)(raw | mask);
  }
  return (int64_t)raw;
}

uint8_t fixedTypeSize(uint8_t type) {
  switch (type) {
    case ZCL_TYPE_BOOL:
    case ZCL_TYPE_BITMAP8:
    case ZCL_TYPE_UINT8:
    case ZCL_TYPE_INT8:
    case ZCL_TYPE_ENUM8:
      return 1;
    case ZCL_TYPE_BITMAP16:
    case ZCL_TYPE_UINT16:
    case ZCL_TYPE_INT16:
    case ZCL_TYPE_ENUM16:
      return 2;
    case ZCL_TYPE_BITMAP24:
    case ZCL_TYPE_UINT24:
    case ZCL_TYPE_INT24:
      return 3;
    case ZCL_TYPE_BITMAP32:
    case ZCL_TYPE_UINT32:
    case ZCL_TYPE_INT32:
    case ZCL_TYPE_SINGLE:
      return 4;
    case ZCL_TYPE_UINT40:
    case ZCL_TYPE_INT40:
      return 5;
    case ZCL_TYPE_UINT48:
    case ZCL_TYPE_INT48:
      return 6;
    case ZCL_TYPE_UINT56:
    case ZCL_TYPE_INT56:
      return 7;
    case ZCL_TYPE_UINT64:
    case ZCL_TYPE_INT64:
    case ZCL_TYPE_IEEE:
      return 8;
    default:
      return 0;
  }
}

int encodedTypeSize(uint8_t type, const uint8_t* data, size_t len,
                    int depth = 0) {
  if (type == ZCL_TYPE_STRUCT) {
    if (depth > 4) return -1;
    if (!data || len < 2) return -1;
    const uint16_t count = readLe16(data);
    size_t pos = 2;
    for (uint16_t i = 0; i < count; i++) {
      if (pos >= len) return -1;
      const uint8_t etype = data[pos++];
      const int elementSize =
          encodedTypeSize(etype, data + pos, len - pos, depth + 1);
      if (elementSize < 0) return -1;
      if ((size_t)elementSize > len - pos) return -1;
      pos += (size_t)elementSize;
    }
    return (int)pos;
  }
  if (type == ZCL_TYPE_OCTET_STRING || type == ZCL_TYPE_CHAR_STRING) {
    if (!data || len < 1) return -1;
    const size_t size = (size_t)1 + data[0];
    if (len < size) return -1;
    return (int)size;
  }
  if (type == ZCL_TYPE_LONG_OCTET_STRING ||
      type == ZCL_TYPE_LONG_CHAR_STRING) {
    if (!data || len < 2) return -1;
    const size_t size = (size_t)2 + readLe16(data);
    if (len < size) return -1;
    return (int)size;
  }
  const uint8_t size = fixedTypeSize(type);
  if (size == 0) return -1;
  if (!data || len < size) return -1;
  return (int)size;
}

}  // namespace

bool zclHeaderManufacturerSpecific(const ZclHeader& header) {
  return (header.frameControl & ZCL_FC_MANUFACTURER) != 0;
}

uint8_t zclHeaderFrameType(const ZclHeader& header) {
  return (uint8_t)(header.frameControl & ZCL_FC_TYPE_MASK);
}

bool zclHeaderServerToClient(const ZclHeader& header) {
  return (header.frameControl & ZCL_FC_DIRECTION) != 0;
}

size_t zclEncodeHeader(uint8_t* out, size_t capacity, uint8_t frameControl,
                       uint16_t manufacturer, uint8_t tsn, uint8_t command) {
  if (!out) return 0;
  const bool hasManuf = (frameControl & ZCL_FC_MANUFACTURER) != 0;
  const size_t size = hasManuf ? 5 : 3;
  if (capacity < size) return 0;
  size_t pos = 0;
  out[pos++] = frameControl;
  if (hasManuf) {
    writeLe16(out + pos, manufacturer);
    pos += 2;
  }
  out[pos++] = tsn;
  out[pos++] = command;
  return pos;
}

bool zclParseHeader(const uint8_t* data, size_t len, ZclHeader& header,
                    size_t& payloadOffset) {
  payloadOffset = 0;
  if (!data || len < 3) return false;
  header.frameControl = data[0];
  size_t pos = 1;
  header.manufacturer = 0;
  if (header.frameControl & ZCL_FC_MANUFACTURER) {
    if (len < 5) return false;
    header.manufacturer = readLe16(data + pos);
    pos += 2;
  }
  header.tsn = data[pos++];
  header.command = data[pos++];
  payloadOffset = pos;
  return true;
}

int zclTypeEncodedSize(uint8_t type, const uint8_t* data, size_t len) {
  return encodedTypeSize(type, data, len);
}

uint8_t zclReportableChangeSize(uint8_t type) {
  switch (type) {
    case ZCL_TYPE_BOOL:
    case ZCL_TYPE_BITMAP8:
    case ZCL_TYPE_BITMAP16:
    case ZCL_TYPE_BITMAP24:
    case ZCL_TYPE_BITMAP32:
    case ZCL_TYPE_ENUM8:
    case ZCL_TYPE_ENUM16:
    case ZCL_TYPE_OCTET_STRING:
    case ZCL_TYPE_CHAR_STRING:
    case ZCL_TYPE_LONG_OCTET_STRING:
    case ZCL_TYPE_LONG_CHAR_STRING:
    case ZCL_TYPE_STRUCT:
    case ZCL_TYPE_IEEE:
      return 0;
    case ZCL_TYPE_UINT8:
    case ZCL_TYPE_INT8:
      return 1;
    case ZCL_TYPE_UINT16:
    case ZCL_TYPE_INT16:
      return 2;
    case ZCL_TYPE_UINT24:
    case ZCL_TYPE_INT24:
      return 3;
    case ZCL_TYPE_UINT32:
    case ZCL_TYPE_INT32:
    case ZCL_TYPE_SINGLE:
      return 4;
    case ZCL_TYPE_UINT40:
    case ZCL_TYPE_INT40:
      return 5;
    case ZCL_TYPE_UINT48:
    case ZCL_TYPE_INT48:
      return 6;
    case ZCL_TYPE_UINT56:
    case ZCL_TYPE_INT56:
      return 7;
    case ZCL_TYPE_UINT64:
    case ZCL_TYPE_INT64:
      return 8;
    default:
      return 0;
  }
}

bool zclDecodeValue(const uint8_t* data, size_t len, uint8_t type,
                    ZclValue& value, size_t& consumed) {
  consumed = 0;
  memset(&value, 0, sizeof(value));
  value.type = type;
  value.kind = ZclValueKind::Invalid;

  const int encoded = encodedTypeSize(type, data, len);
  if (encoded < 0) return false;
  const size_t size = (size_t)encoded;
  consumed = size;

  if (type == ZCL_TYPE_OCTET_STRING || type == ZCL_TYPE_CHAR_STRING) {
    const uint8_t strLen = data[0];
    value.data = data + 1;
    value.len = strLen;
    value.kind = (type == ZCL_TYPE_CHAR_STRING) ? ZclValueKind::String
                                                : ZclValueKind::Bytes;
    return true;
  }
  if (type == ZCL_TYPE_LONG_OCTET_STRING ||
      type == ZCL_TYPE_LONG_CHAR_STRING) {
    const uint16_t strLen = readLe16(data);
    value.data = data + 2;
    value.len = strLen;
    value.kind = (type == ZCL_TYPE_LONG_CHAR_STRING) ? ZclValueKind::String
                                                     : ZclValueKind::Bytes;
    return true;
  }

  value.data = data;
  value.len = (uint16_t)size;

  if (type == ZCL_TYPE_STRUCT) {
    value.kind = ZclValueKind::Bytes;
    return true;
  }
  if (type == ZCL_TYPE_BOOL) {
    value.kind = ZclValueKind::Bool;
    value.uintValue = data[0] ? 1u : 0u;
    return true;
  }
  if (type == ZCL_TYPE_SINGLE) {
    const uint32_t bits = readLe32(data);
    float f = 0.0f;
    memcpy(&f, &bits, sizeof(f));
    value.kind = ZclValueKind::Float;
    value.floatValue = (double)f;
    return true;
  }
  if (type == ZCL_TYPE_IEEE) {
    value.kind = ZclValueKind::Bytes;
    return true;
  }

  switch (type) {
    case ZCL_TYPE_BITMAP8:
    case ZCL_TYPE_BITMAP16:
    case ZCL_TYPE_BITMAP24:
    case ZCL_TYPE_BITMAP32:
    case ZCL_TYPE_UINT8:
    case ZCL_TYPE_UINT16:
    case ZCL_TYPE_UINT24:
    case ZCL_TYPE_UINT32:
    case ZCL_TYPE_UINT40:
    case ZCL_TYPE_UINT48:
    case ZCL_TYPE_UINT56:
    case ZCL_TYPE_UINT64:
    case ZCL_TYPE_ENUM8:
    case ZCL_TYPE_ENUM16:
      value.kind = ZclValueKind::Unsigned;
      value.uintValue = readUnsignedLe(data, (uint8_t)size);
      return true;
    case ZCL_TYPE_INT8:
    case ZCL_TYPE_INT16:
    case ZCL_TYPE_INT24:
    case ZCL_TYPE_INT32:
    case ZCL_TYPE_INT40:
    case ZCL_TYPE_INT48:
    case ZCL_TYPE_INT56:
    case ZCL_TYPE_INT64:
      value.kind = ZclValueKind::Signed;
      value.intValue = readSignedLe(data, (uint8_t)size);
      return true;
    default:
      return false;
  }
}

size_t zclBuildReadAttributes(uint8_t* out, size_t capacity, uint8_t tsn,
                              const uint16_t* attrs, uint8_t count,
                              uint16_t manufacturer,
                              bool manufacturerSpecific) {
  if (!out || !attrs || count == 0) return 0;
  uint8_t frameControl = ZCL_FC_TYPE_GENERAL;
  if (manufacturerSpecific) frameControl |= ZCL_FC_MANUFACTURER;
  const size_t headerSize = zclEncodeHeader(out, capacity, frameControl,
                                            manufacturer, tsn,
                                            ZCL_CMD_READ_ATTRIBUTES);
  if (headerSize == 0) return 0;
  const size_t total = headerSize + (size_t)count * 2;
  if (capacity < total) return 0;
  size_t pos = headerSize;
  for (uint8_t i = 0; i < count; i++) {
    writeLe16(out + pos, attrs[i]);
    pos += 2;
  }
  return pos;
}

size_t zclBuildConfigureReporting(uint8_t* out, size_t capacity, uint8_t tsn,
                                  uint16_t attr, uint8_t type,
                                  uint16_t minInterval, uint16_t maxInterval,
                                  uint16_t reportable, uint16_t manufacturer,
                                  bool manufacturerSpecific) {
  if (!out) return 0;
  uint8_t frameControl = ZCL_FC_TYPE_GENERAL;
  if (manufacturerSpecific) frameControl |= ZCL_FC_MANUFACTURER;
  const size_t headerSize =
      zclEncodeHeader(out, capacity, frameControl, manufacturer, tsn,
                      ZCL_CMD_CONFIGURE_REPORTING);
  if (headerSize == 0) return 0;
  const uint8_t changeSize = zclReportableChangeSize(type);
  const size_t total =
      headerSize + 2 + 1 + 2 + 2 + (size_t)changeSize;
  if (capacity < total) return 0;
  size_t pos = headerSize;
  writeLe16(out + pos, attr);
  pos += 2;
  out[pos++] = type;
  writeLe16(out + pos, minInterval);
  pos += 2;
  writeLe16(out + pos, maxInterval);
  pos += 2;
  for (uint8_t i = 0; i < changeSize; i++) {
    out[pos++] = (uint8_t)((reportable >> (8 * i)) & 0xFF);
  }
  return pos;
}

size_t zclBuildOnOff(uint8_t* out, size_t capacity, uint8_t tsn, uint8_t command,
                     uint16_t manufacturer, bool manufacturerSpecific) {
  if (command > ZCL_ONOFF_CMD_TOGGLE) return 0;
  uint8_t frameControl =
      (uint8_t)(ZCL_FC_TYPE_CLUSTER | ZCL_FC_DISABLE_DEFAULT_RSP);
  if (manufacturerSpecific) frameControl |= ZCL_FC_MANUFACTURER;
  return zclEncodeHeader(out, capacity, frameControl, manufacturer, tsn,
                         command);
}

size_t zclBuildLevelMoveToLevelWithOnOff(uint8_t* out, size_t capacity,
                                         uint8_t tsn, uint8_t level,
                                         uint16_t transition,
                                         uint16_t manufacturer,
                                         bool manufacturerSpecific) {
  if (capacity < 6) return 0;
  uint8_t frameControl =
      (uint8_t)(ZCL_FC_TYPE_CLUSTER | ZCL_FC_DISABLE_DEFAULT_RSP);
  if (manufacturerSpecific) frameControl |= ZCL_FC_MANUFACTURER;
  size_t pos = zclEncodeHeader(out, capacity, frameControl, manufacturer, tsn,
                               ZCL_LEVEL_CMD_MOVE_TO_LEVEL_WITH_ONOFF);
  if (pos == 0) return 0;
  if (capacity < pos + 3) return 0;
  out[pos++] = level;
  writeLe16(out + pos, transition);
  pos += 2;
  return pos;
}

size_t zclBuildZoneEnrollResponse(uint8_t* out, size_t capacity, uint8_t tsn,
                                  uint8_t enrollCode, uint8_t zoneId,
                                  uint16_t manufacturer,
                                  bool manufacturerSpecific) {
  if (capacity < 5) return 0;
  uint8_t frameControl =
      (uint8_t)(ZCL_FC_TYPE_CLUSTER | ZCL_FC_DISABLE_DEFAULT_RSP);
  if (manufacturerSpecific) frameControl |= ZCL_FC_MANUFACTURER;
  size_t pos = zclEncodeHeader(out, capacity, frameControl, manufacturer, tsn,
                               ZCL_IAS_CMD_ZONE_ENROLL_RESPONSE);
  if (pos == 0) return 0;
  if (capacity < pos + 2) return 0;
  out[pos++] = enrollCode;
  out[pos++] = zoneId;
  return pos;
}

int zclParseReadAttributesRsp(const uint8_t* data, size_t len,
                              ZclAttrItem* items, size_t maxItems) {
  if (!data && len > 0) return -1;
  size_t offset = 0;
  size_t count = 0;
  while (offset < len) {
    if (len - offset < 3) return -1;
    if (count >= maxItems) return -1;
    ZclAttrItem& item = items[count];
    memset(&item, 0, sizeof(item));
    item.attrId = readLe16(data + offset);
    item.status = data[offset + 2];
    offset += 3;
    if (item.status == 0) {
      if (offset >= len) return -1;
      item.type = data[offset++];
      const int size = encodedTypeSize(item.type, data + offset, len - offset);
      if (size < 0) return -1;
      item.value = data + offset;
      item.valueLen = (uint16_t)size;
      offset += (size_t)size;
    }
    count++;
  }
  return (int)count;
}

int zclParseReportAttributes(const uint8_t* data, size_t len,
                             ZclAttrItem* items, size_t maxItems) {
  if (!data && len > 0) return -1;
  size_t offset = 0;
  size_t count = 0;
  while (offset < len) {
    if (len - offset < 3) return -1;
    if (count >= maxItems) return -1;
    ZclAttrItem& item = items[count];
    memset(&item, 0, sizeof(item));
    item.attrId = readLe16(data + offset);
    item.type = data[offset + 2];
    item.status = 0;
    offset += 3;
    const int size = encodedTypeSize(item.type, data + offset, len - offset);
    if (size < 0) return -1;
    item.value = data + offset;
    item.valueLen = (uint16_t)size;
    offset += (size_t)size;
    count++;
  }
  return (int)count;
}

bool zclParseDefaultResponse(const uint8_t* data, size_t len,
                             uint8_t& commandId, uint8_t& status) {
  if (!data || len < 2) return false;
  commandId = data[0];
  status = data[1];
  return true;
}

bool zclParseZoneStatusNotification(const uint8_t* data, size_t len,
                                    ZclZoneStatus& status) {
  if (!data || len < 4) return false;
  status.zoneStatus = readLe16(data);
  status.extendedStatus = data[2];
  status.zoneId = data[3];
  status.delay = (len >= 6) ? readLe16(data + 4) : 0;
  return true;
}

bool zclParseZoneEnrollRequest(const uint8_t* data, size_t len,
                               uint16_t& zoneType, uint16_t& manufacturerCode) {
  if (!data || len < 4) return false;
  zoneType = readLe16(data);
  manufacturerCode = readLe16(data + 2);
  return true;
}

int zclParseTuyaDpReport(const uint8_t* payload, size_t len,
                         ZclTuyaDpValue* out, int max) {
  if (!payload || len < 2) return -1;
  if (max < 0 || (!out && max > 0)) return -1;
  size_t offset = 2;  // Skip the 16-bit sequence number.
  int count = 0;
  while (offset < len) {
    if (len - offset < 4) return -1;
    const uint8_t dp = payload[offset];
    const uint8_t datatype = payload[offset + 1];
    const uint16_t valueLen =
        (uint16_t)(((uint16_t)payload[offset + 2] << 8) | payload[offset + 3]);
    offset += 4;
    if ((size_t)valueLen > len - offset) return -1;
    if (valueLen > 0xFF) return -1;
    if (count >= max) return -1;
    ZclTuyaDpValue& item = out[count];
    item.dp = dp;
    item.datatype = datatype;
    item.data = payload + offset;
    item.len = (uint8_t)valueLen;
    offset += valueLen;
    count++;
  }
  return count;
}

bool zclDecodeTuyaDpValue(uint8_t datatype, const uint8_t* data, uint8_t len,
                          uint8_t& outType, uint8_t* outRaw, uint8_t& outLen,
                          bool& outNumeric, int64_t& outSigned,
                          uint64_t& outUnsigned) {
  outType = 0;
  outLen = 0;
  outNumeric = false;
  outSigned = 0;
  outUnsigned = 0;
  if (!outRaw) return false;

  if (datatype == ZCL_TUYA_DATATYPE_RAW) {
    if (!data || len == 0 || len > 8) return false;
    outType = ZCL_TYPE_OCTET_STRING;
    memcpy(outRaw, data, len);
    outLen = len;
    return true;
  }
  if (datatype == ZCL_TUYA_DATATYPE_STRING) {
    if (!data || len == 0 || len > 8) return false;
    outType = ZCL_TYPE_CHAR_STRING;
    memcpy(outRaw, data, len);
    outLen = len;
    return true;
  }
  if (!data || len == 0) return false;

  if (datatype == ZCL_TUYA_DATATYPE_BOOL) {
    const uint8_t value = data[0] ? 1 : 0;
    outType = ZCL_TYPE_BOOL;
    outRaw[0] = value;
    outLen = 1;
    outNumeric = true;
    outUnsigned = value;
    outSigned = (int64_t)value;
    return true;
  }

  if (datatype == ZCL_TUYA_DATATYPE_NUMBER) {
    if (len > 4) return false;
    uint32_t raw = 0;
    for (uint8_t i = 0; i < len; i++) {
      raw = (raw << 8) | data[i];
    }
    if (len < 4) {
      const uint32_t sign = 1u << (len * 8 - 1);
      if (raw & sign) {
        raw |= ~((1u << (len * 8)) - 1);
      }
    }
    const int64_t value = (int64_t)(int32_t)raw;
    const uint32_t bits = (uint32_t)(int32_t)value;
    outType = ZCL_TYPE_INT32;
    outRaw[0] = (uint8_t)(bits & 0xFF);
    outRaw[1] = (uint8_t)((bits >> 8) & 0xFF);
    outRaw[2] = (uint8_t)((bits >> 16) & 0xFF);
    outRaw[3] = (uint8_t)((bits >> 24) & 0xFF);
    outLen = 4;
    outNumeric = true;
    outSigned = value;
    return true;
  }

  if (datatype == ZCL_TUYA_DATATYPE_ENUM) {
    outType = ZCL_TYPE_ENUM8;
    outRaw[0] = data[0];
    outLen = 1;
    outNumeric = true;
    outUnsigned = data[0];
    outSigned = (int64_t)data[0];
    return true;
  }

  if (datatype == ZCL_TUYA_DATATYPE_BITMAP) {
    if (len > 4) return false;
    uint32_t raw = 0;
    for (uint8_t i = 0; i < len; i++) {
      raw = (raw << 8) | data[i];
    }
    outType = ZCL_TYPE_BITMAP32;
    outRaw[0] = (uint8_t)(raw & 0xFF);
    outRaw[1] = (uint8_t)((raw >> 8) & 0xFF);
    outRaw[2] = (uint8_t)((raw >> 16) & 0xFF);
    outRaw[3] = (uint8_t)((raw >> 24) & 0xFF);
    outLen = 4;
    outNumeric = true;
    outUnsigned = raw;
    return true;
  }

  return false;
}

namespace {

bool zclIsSignedType(uint8_t type) {
  return type >= ZCL_TYPE_INT8 && type <= ZCL_TYPE_INT64;
}

bool zclIsStringOrBytesType(uint8_t type) {
  return type == ZCL_TYPE_CHAR_STRING || type == ZCL_TYPE_LONG_CHAR_STRING ||
         type == ZCL_TYPE_OCTET_STRING ||
         type == ZCL_TYPE_LONG_OCTET_STRING || type == ZCL_TYPE_IEEE;
}

char zclLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool zclNameEquals(const char* left, const char* right) {
  if (!left || !right) return false;
  while (*left && *right) {
    if (zclLowerAscii(*left) != zclLowerAscii(*right)) return false;
    left++;
    right++;
  }
  return *left == '\0' && *right == '\0';
}

}  // namespace

bool zclDecodeAttrNumber(uint16_t cluster, uint16_t attr, uint8_t type,
                         const uint8_t* raw, uint8_t len,
                         bool hasProfileScaling, int16_t scale, uint8_t unit,
                         double& out) {
  out = 0.0;
  if (zclIsStringOrBytesType(type)) return false;
  if (len > 0 && !raw) return false;
  const uint8_t bytes = len > 8 ? 8 : len;
  uint64_t rawU = 0;
  for (uint8_t i = 0; i < bytes; i++) {
    rawU |= ((uint64_t)raw[i]) << (8 * i);
  }

  double value = 0.0;
  if (type == ZCL_TYPE_SINGLE) {
    float f = 0.0f;
    const uint32_t bits = (uint32_t)rawU;
    memcpy(&f, &bits, sizeof(f));
    if (!isfinite(f)) f = 0.0f;
    value = (double)f;
  } else if (zclIsSignedType(type)) {
    int64_t signedValue = 0;
    if (bytes > 0) {
      if (bytes >= 8) {
        signedValue = (int64_t)rawU;
      } else {
        uint64_t v = rawU;
        const uint64_t sign = (uint64_t)1 << (bytes * 8 - 1);
        if (v & sign) {
          v |= ~(((uint64_t)1 << (bytes * 8)) - 1);
        }
        signedValue = (int64_t)v;
      }
    }
    value = (double)signedValue;
  } else {
    value = (double)rawU;
  }

  if (hasProfileScaling) {
    if (unit == ZIGBEEUNIT_BOOL) {
      out = value != 0.0 ? 1.0 : 0.0;
    } else {
      out = value * pow(10.0, (double)scale);
    }
  } else if (cluster == ZCL_CLUSTER_TEMPERATURE && attr == 0x0000) {
    out = value / 100.0;
  } else if (cluster == ZCL_CLUSTER_HUMIDITY && attr == 0x0000) {
    out = value / 100.0;
  } else if (cluster == ZCL_CLUSTER_PRESSURE && attr == 0x0000) {
    out = value;
  } else if (cluster == ZCL_CLUSTER_ILLUMINANCE && attr == 0x0000) {
    out = value == 0.0 ? 0.0 : pow(10.0, (value - 1.0) / 10000.0);
  } else if (cluster == ZCL_CLUSTER_POWER && attr == 0x0020) {
    out = value / 10.0;
  } else if (cluster == ZCL_CLUSTER_POWER && attr == 0x0021) {
    out = value / 2.0;
  } else {
    out = value;
  }
  if (!isfinite(out)) out = 0.0;
  return true;
}

bool zclResolveAttrName(const char* name, uint16_t& cluster, uint16_t& attr) {
  static const struct {
    const char* name;
    uint16_t cluster;
    uint16_t attr;
  } kAttrs[] = {
      {"temperature", ZCL_CLUSTER_TEMPERATURE, 0x0000},
      {"humidity", ZCL_CLUSTER_HUMIDITY, 0x0000},
      {"pressure", ZCL_CLUSTER_PRESSURE, 0x0000},
      {"illuminance", ZCL_CLUSTER_ILLUMINANCE, 0x0000},
      {"occupancy", ZCL_CLUSTER_OCCUPANCY, 0x0000},
      {"battery", ZCL_CLUSTER_POWER, 0x0021},
      {"voltage", ZCL_CLUSTER_POWER, 0x0020},
      {"state", ZCL_CLUSTER_ON_OFF, 0x0000},
      {"brightness", ZCL_CLUSTER_LEVEL, 0x0000},
      {"power", ZCL_CLUSTER_ELECTRICAL, 0x050B},
      {"current", ZCL_CLUSTER_ELECTRICAL, 0x0508},
      {"energy", ZCL_CLUSTER_METERING, 0x0000},
      {"co2", ZCL_CLUSTER_CO2, 0x0000},
      {"zone", ZCL_CLUSTER_IAS_ZONE, 0x0002},
  };
  if (!name || *name == '\0') return false;
  for (size_t i = 0; i < sizeof(kAttrs) / sizeof(kAttrs[0]); i++) {
    if (zclNameEquals(name, kAttrs[i].name)) {
      cluster = kAttrs[i].cluster;
      attr = kAttrs[i].attr;
      return true;
    }
  }
  return false;
}
