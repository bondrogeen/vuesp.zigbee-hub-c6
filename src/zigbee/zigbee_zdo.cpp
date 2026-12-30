#include "./zigbee_zdo.h"

#include <string.h>

#include "./znp_frame.h"

size_t zdoBuildBindReq(uint8_t* out, size_t capacity, uint16_t dstShort,
                       const uint8_t srcIeee[8], uint8_t srcEndpoint,
                       uint16_t cluster, uint8_t dstAddrMode,
                       uint16_t dstNwk, uint8_t dstEndpoint) {
  if (!out || !srcIeee) return 0;
  if (capacity < ZDO_BIND_REQ_LEN) return 0;
  memset(out, 0, ZDO_BIND_REQ_LEN);
  znpWriteU16(out, dstShort);
  memcpy(out + 2, srcIeee, 8);
  out[10] = srcEndpoint;
  znpWriteU16(out + 11, cluster);
  out[13] = dstAddrMode;
  if (dstAddrMode == ZDO_ADDR_MODE_NWK) {
    znpWriteU16(out + 14, dstNwk);
  }
  out[22] = dstEndpoint;
  return ZDO_BIND_REQ_LEN;
}
