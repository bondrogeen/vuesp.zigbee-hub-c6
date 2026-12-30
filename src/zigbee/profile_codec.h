#ifndef ZIGBEE_PROFILE_CODEC_H
#define ZIGBEE_PROFILE_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "./profile_format.h"

// Binary profile container:
//   12-byte header: magic[4]="VPZ2", uint8_t formatVersion=2,
//   uint8_t reserved=0, uint16_t structSize, uint32_t crc32 (LE) over struct.
//   sizeof(ZigbeeProfile) bytes of packed struct.
#define ZIGBEE_PROFILE_TOTAL_SIZE \
  (ZIGBEE_PROFILE_HEADER_SIZE + sizeof(ZigbeeProfile))

uint32_t zigbeeCrc32(const uint8_t* data, size_t len);

bool zigbeeProfileValidate(const uint8_t* data, size_t len);
bool zigbeeProfileParse(const uint8_t* data, size_t len, ZigbeeProfile& out);

// Pure matching helpers shared by the firmware runtime and host tests.

// Model must match; manufacturer is compared when both sides provide it.
bool zigbeeProfileNamesMatch(const char* profileManufacturer,
                             const char* profileModel,
                             const char* manufacturer, const char* model);

// Finds an action matching an incoming ZCL frame. endpoint == 0 matches any
// endpoint. manufacturerSpecific is taken from the ZCL header frame control.
const ZigbeeActionDef* zigbeeProfileMatchAction(
    const ZigbeeProfile& profile, uint8_t endpoint, uint16_t cluster,
    uint8_t command, bool manufacturerSpecific, uint16_t manufacturerCode,
    const uint8_t* payload, uint8_t payloadLen);

// endpoint == 0 matches an attribute definition for any endpoint, and a
// definition with endpoint == 0 matches any endpoint.
const ZigbeeAttrDef* zigbeeProfileFindAttr(const ZigbeeProfile& profile,
                                           uint8_t endpoint, uint16_t cluster,
                                           uint16_t attr);

// Finds an attribute definition by its human-readable name (ASCII
// case-insensitive, exact otherwise).
const ZigbeeAttrDef* zigbeeProfileFindAttrByName(const ZigbeeProfile& profile,
                                                 const char* name);

const ZigbeeCommandDef* zigbeeProfileFindCommand(const ZigbeeProfile& profile,
                                                 uint8_t endpoint,
                                                 uint16_t cluster,
                                                 uint8_t command);

// Finds an action definition by actionId (named-only actions included).
const ZigbeeActionDef* zigbeeProfileActionById(const ZigbeeProfile& profile,
                                               uint8_t actionId);

// Finds a gesture matching an incoming attribute report. endpoint == 0 matches
// any endpoint, type == 0 matches any ZCL type; cluster and attr are exact.
const ZigbeeGestureDef* zigbeeProfileFindGesture(
    const ZigbeeProfile& profile, uint8_t endpoint, uint16_t cluster,
    uint16_t attr, uint8_t type, bool manufacturerSpecific,
    uint16_t manufacturerCode, uint8_t* outIndex = nullptr);

#endif
