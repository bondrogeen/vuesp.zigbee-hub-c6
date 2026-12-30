#ifndef ZIGBEE_ZDO_H
#define ZIGBEE_ZDO_H

#include <stddef.h>
#include <stdint.h>

// Pure ZDO request builders (no Arduino dependencies).

#define ZDO_BIND_REQ_LEN 23
#define ZDO_ADDR_MODE_NWK 0x02

// Builds the Z-Stack MT ZDO_BIND_REQ payload:
// Dst u16 (remote short), Src IEEE u64 LE (8), SrcEndpoint u8, Cluster u16 LE,
// DstAddrMode u8 (0x02 = NWK), DstAddr 8 bytes (NWK in the first 2 bytes),
// DstEndpoint u8. The total payload is always fixed 23 bytes.
size_t zdoBuildBindReq(uint8_t* out, size_t capacity, uint16_t dstShort,
                       const uint8_t srcIeee[8], uint8_t srcEndpoint,
                       uint16_t cluster, uint8_t dstAddrMode,
                       uint16_t dstNwk, uint8_t dstEndpoint);

#endif
