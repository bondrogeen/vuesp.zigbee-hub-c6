#ifndef ZIGBEE_ZNP_FRAME_H
#define ZIGBEE_ZNP_FRAME_H

#include <stddef.h>
#include <stdint.h>

// Pure Z-Stack ZNP transport frame helpers (no Arduino dependencies).

#define ZNP_SOF 0xFE
#define ZNP_MAX_PAYLOAD 250

// Command type bits (cmd0 >> 5).
#define ZNP_TYPE_POLL 0x00
#define ZNP_TYPE_SREQ 0x01
#define ZNP_TYPE_AREQ 0x02
#define ZNP_TYPE_SRSP 0x03

// Subsystems (cmd0 & 0x1F).
#define ZNP_SUBSYS_RPC_ERR 0x00
#define ZNP_SUBSYS_SYS 0x01
#define ZNP_SUBSYS_MAC 0x02
#define ZNP_SUBSYS_NWK 0x03
#define ZNP_SUBSYS_AF 0x04
#define ZNP_SUBSYS_ZDO 0x05
#define ZNP_SUBSYS_UTIL 0x07
#define ZNP_SUBSYS_APP_CNF 0x0F

struct ZnpFrame {
  uint8_t cmd0;
  uint8_t cmd1;
  uint8_t len;
  uint8_t payload[ZNP_MAX_PAYLOAD];
};

enum class ZnpParseStatus : uint8_t {
  NeedMore = 0,
  Ok,
  Bad,
};

uint8_t znpFcs(const uint8_t* data, size_t len);
uint8_t znpMakeCmd0(uint8_t type, uint8_t subsystem);
uint8_t znpCmdType(uint8_t cmd0);
uint8_t znpSubsystem(uint8_t cmd0);

// Builds SOF | LEN | CMD0 | CMD1 | payload | FCS. Returns total frame length
// or 0 when the buffer is too small or the payload is too long.
size_t znpEncodeFrame(uint8_t* out, size_t capacity, uint8_t cmd0, uint8_t cmd1,
                      const uint8_t* payload, uint8_t payloadLen);

// Returns the index of the first SOF byte, or len when none is found.
size_t znpFindSof(const uint8_t* data, size_t len);

// Decodes a frame starting at data[0]. Leading garbage must be stripped with
// znpFindSof first. On Ok, consumed is the full frame size (LEN + 5).
ZnpParseStatus znpDecodeFrame(const uint8_t* data, size_t len, ZnpFrame& frame,
                              size_t& consumed);

uint16_t znpReadU16(const uint8_t* data);
uint32_t znpReadU32(const uint8_t* data);
void znpWriteU16(uint8_t* out, uint16_t value);
void znpWriteU32(uint8_t* out, uint32_t value);

#endif
