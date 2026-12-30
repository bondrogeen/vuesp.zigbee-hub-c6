#include "./znp_frame.h"

#include <string.h>

uint8_t znpFcs(const uint8_t* data, size_t len) {
  uint8_t fcs = 0;
  if (!data) return 0;
  for (size_t i = 0; i < len; i++) fcs ^= data[i];
  return fcs;
}

uint8_t znpMakeCmd0(uint8_t type, uint8_t subsystem) {
  return (uint8_t)(((type & 0x07) << 5) | (subsystem & 0x1F));
}

uint8_t znpCmdType(uint8_t cmd0) { return (uint8_t)((cmd0 >> 5) & 0x07); }

uint8_t znpSubsystem(uint8_t cmd0) { return (uint8_t)(cmd0 & 0x1F); }

size_t znpEncodeFrame(uint8_t* out, size_t capacity, uint8_t cmd0, uint8_t cmd1,
                      const uint8_t* payload, uint8_t payloadLen) {
  if (!out) return 0;
  if (payloadLen > ZNP_MAX_PAYLOAD) return 0;
  if (payloadLen > 0 && !payload) return 0;
  const size_t total = (size_t)payloadLen + 5;
  if (capacity < total) return 0;

  out[0] = ZNP_SOF;
  out[1] = payloadLen;
  out[2] = cmd0;
  out[3] = cmd1;
  if (payloadLen > 0) memcpy(out + 4, payload, payloadLen);
  out[4 + payloadLen] = znpFcs(out + 1, (size_t)payloadLen + 3);
  return total;
}

size_t znpFindSof(const uint8_t* data, size_t len) {
  if (!data) return len;
  for (size_t i = 0; i < len; i++) {
    if (data[i] == ZNP_SOF) return i;
  }
  return len;
}

ZnpParseStatus znpDecodeFrame(const uint8_t* data, size_t len, ZnpFrame& frame,
                              size_t& consumed) {
  consumed = 0;
  if (!data) return ZnpParseStatus::Bad;
  if (len == 0) return ZnpParseStatus::NeedMore;
  if (data[0] != ZNP_SOF) return ZnpParseStatus::Bad;

  if (len < 2) return ZnpParseStatus::NeedMore;
  const uint8_t payloadLen = data[1];
  if (payloadLen > ZNP_MAX_PAYLOAD) return ZnpParseStatus::Bad;

  // SOF + LEN + CMD0 + CMD1 + FCS.
  if (len < 5) return ZnpParseStatus::NeedMore;

  const size_t total = (size_t)payloadLen + 5;
  if (len < total) return ZnpParseStatus::NeedMore;

  const uint8_t fcs = znpFcs(data + 1, (size_t)payloadLen + 3);
  if (fcs != data[total - 1]) return ZnpParseStatus::Bad;

  frame.cmd0 = data[2];
  frame.cmd1 = data[3];
  frame.len = payloadLen;
  if (payloadLen > 0) memcpy(frame.payload, data + 4, payloadLen);
  consumed = total;
  return ZnpParseStatus::Ok;
}

uint16_t znpReadU16(const uint8_t* data) {
  return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

uint32_t znpReadU32(const uint8_t* data) {
  return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
         ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

void znpWriteU16(uint8_t* out, uint16_t value) {
  out[0] = (uint8_t)(value & 0xFF);
  out[1] = (uint8_t)(value >> 8);
}

void znpWriteU32(uint8_t* out, uint32_t value) {
  out[0] = (uint8_t)(value & 0xFF);
  out[1] = (uint8_t)((value >> 8) & 0xFF);
  out[2] = (uint8_t)((value >> 16) & 0xFF);
  out[3] = (uint8_t)((value >> 24) & 0xFF);
}
