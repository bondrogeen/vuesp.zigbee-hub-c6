#include "./profile_codec.h"

#include <string.h>

namespace {

uint16_t readLe16(const uint8_t* data) {
  return (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

uint32_t readLe32(const uint8_t* data) {
  return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
         ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

bool fixedStringOk(const uint8_t* base, size_t offset, size_t size) {
  return memchr(base + offset, 0, size) != nullptr;
}

bool actionMatches(const ZigbeeActionDef& action, uint8_t endpoint,
                   uint16_t cluster, uint8_t command, bool manufacturerSpecific,
                   uint16_t manufacturerCode, const uint8_t* payload,
                   uint8_t payloadLen) {
  if (action.cluster != cluster || action.command != command) return false;
  if (action.endpoint != 0 && action.endpoint != endpoint) return false;
  if (action.flags & ZIGBEEACTIONFLAGS_MANUFACTURER) {
    if (!manufacturerSpecific) return false;
    if (action.manufacturerCode != manufacturerCode) return false;
  }
  if (action.flags & ZIGBEEACTIONFLAGS_MATCH_PAYLOAD) {
    const uint8_t need = action.payloadLen > sizeof(action.payload)
                             ? (uint8_t)sizeof(action.payload)
                             : action.payloadLen;
    if (payloadLen < need) return false;
    if (need > 0 && (!payload || memcmp(payload, action.payload, need) != 0)) {
      return false;
    }
  }
  return true;
}

}  // namespace

uint32_t zigbeeCrc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  if (data) {
    for (size_t i = 0; i < len; i++) {
      crc ^= data[i];
      for (uint8_t bit = 0; bit < 8; bit++) {
        crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
      }
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

bool zigbeeProfileValidate(const uint8_t* data, size_t len) {
  if (!data) return false;
  if (len != ZIGBEE_PROFILE_TOTAL_SIZE) return false;
  if (memcmp(data, ZIGBEE_PROFILE_MAGIC, 4) != 0) return false;
  if (data[4] != ZIGBEE_PROFILE_FORMAT_VERSION) return false;
  if (data[5] != 0) return false;
  if (readLe16(data + 6) != sizeof(ZigbeeProfile)) return false;

  const uint8_t* s = data + ZIGBEE_PROFILE_HEADER_SIZE;
  const size_t structSize = sizeof(ZigbeeProfile);
  if (readLe32(data + 8) != zigbeeCrc32(s, structSize)) return false;

  if (s[offsetof(ZigbeeProfile, version)] != ZIGBEE_PROFILE_FORMAT_VERSION) {
    return false;
  }
  if (s[offsetof(ZigbeeProfile, bindCount)] > ZIGBEE_PROFILE_MAX_BINDS) {
    return false;
  }
  if (s[offsetof(ZigbeeProfile, reportCount)] > ZIGBEE_PROFILE_MAX_REPORTS) {
    return false;
  }
  if (s[offsetof(ZigbeeProfile, attrCount)] > ZIGBEE_PROFILE_MAX_ATTRS) {
    return false;
  }
  if (s[offsetof(ZigbeeProfile, commandCount)] > ZIGBEE_PROFILE_MAX_COMMANDS) {
    return false;
  }
  if (s[offsetof(ZigbeeProfile, actionCount)] > ZIGBEE_PROFILE_MAX_ACTIONS) {
    return false;
  }
  if (s[offsetof(ZigbeeProfile, gestureCount)] > ZIGBEE_PROFILE_MAX_GESTURES) {
    return false;
  }

  if (!fixedStringOk(s, offsetof(ZigbeeProfile, manufacturer),
                     sizeof(((ZigbeeProfile*)nullptr)->manufacturer))) {
    return false;
  }
  if (!fixedStringOk(s, offsetof(ZigbeeProfile, model),
                     sizeof(((ZigbeeProfile*)nullptr)->model))) {
    return false;
  }

  const uint8_t attrCount = s[offsetof(ZigbeeProfile, attrCount)];
  for (uint8_t i = 0; i < attrCount; i++) {
    const size_t base = offsetof(ZigbeeProfile, attrs) +
                        (size_t)i * sizeof(ZigbeeAttrDef);
    if (!fixedStringOk(s, base + offsetof(ZigbeeAttrDef, name),
                       sizeof(((ZigbeeAttrDef*)nullptr)->name))) {
      return false;
    }
  }

  const uint8_t commandCount = s[offsetof(ZigbeeProfile, commandCount)];
  for (uint8_t i = 0; i < commandCount; i++) {
    const size_t base = offsetof(ZigbeeProfile, commands) +
                        (size_t)i * sizeof(ZigbeeCommandDef);
    if (!fixedStringOk(s, base + offsetof(ZigbeeCommandDef, name),
                       sizeof(((ZigbeeCommandDef*)nullptr)->name))) {
      return false;
    }
  }

  const uint8_t actionCount = s[offsetof(ZigbeeProfile, actionCount)];
  for (uint8_t i = 0; i < actionCount; i++) {
    const size_t base = offsetof(ZigbeeProfile, actions) +
                        (size_t)i * sizeof(ZigbeeActionDef);
    if (!fixedStringOk(s, base + offsetof(ZigbeeActionDef, name),
                       sizeof(((ZigbeeActionDef*)nullptr)->name))) {
      return false;
    }
    if (s[base + offsetof(ZigbeeActionDef, payloadLen)] >
        sizeof(((ZigbeeActionDef*)nullptr)->payload)) {
      return false;
    }
  }

  const uint8_t gestureCount = s[offsetof(ZigbeeProfile, gestureCount)];
  for (uint8_t i = 0; i < gestureCount; i++) {
    const size_t base = offsetof(ZigbeeProfile, gestures) +
                        (size_t)i * sizeof(ZigbeeGestureDef);
    const uint8_t kind = s[base + offsetof(ZigbeeGestureDef, kind)];
    if (kind != ZIGBEEGESTURE_PRESS_RELEASE &&
        kind != ZIGBEEGESTURE_CLICK_COUNT) {
      return false;
    }
  }
  return true;
}

bool zigbeeProfileParse(const uint8_t* data, size_t len, ZigbeeProfile& out) {
  if (!zigbeeProfileValidate(data, len)) return false;
  memcpy(&out, data + ZIGBEE_PROFILE_HEADER_SIZE, sizeof(ZigbeeProfile));
  return true;
}

bool zigbeeProfileNamesMatch(const char* profileManufacturer,
                             const char* profileModel,
                             const char* manufacturer, const char* model) {
  if (!profileModel || !*profileModel || !model || !*model) return false;
  if (strcmp(profileModel, model) != 0) return false;
  if (!manufacturer || !*manufacturer) return true;
  if (!profileManufacturer || !*profileManufacturer) return true;
  return strcmp(profileManufacturer, manufacturer) == 0;
}

const ZigbeeActionDef* zigbeeProfileMatchAction(
    const ZigbeeProfile& profile, uint8_t endpoint, uint16_t cluster,
    uint8_t command, bool manufacturerSpecific, uint16_t manufacturerCode,
    const uint8_t* payload, uint8_t payloadLen) {
  const uint8_t count = profile.actionCount > ZIGBEE_PROFILE_MAX_ACTIONS
                            ? ZIGBEE_PROFILE_MAX_ACTIONS
                            : profile.actionCount;
  for (uint8_t i = 0; i < count; i++) {
    const ZigbeeActionDef& action = profile.actions[i];
    if (action.flags & ZIGBEEACTIONFLAGS_NAMED_ONLY) continue;
    if (actionMatches(action, endpoint, cluster, command, manufacturerSpecific,
                      manufacturerCode, payload, payloadLen)) {
      return &action;
    }
  }
  return nullptr;
}

const ZigbeeAttrDef* zigbeeProfileFindAttr(const ZigbeeProfile& profile,
                                           uint8_t endpoint, uint16_t cluster,
                                           uint16_t attr) {
  const uint8_t count = profile.attrCount > ZIGBEE_PROFILE_MAX_ATTRS
                            ? ZIGBEE_PROFILE_MAX_ATTRS
                            : profile.attrCount;
  for (uint8_t i = 0; i < count; i++) {
    const ZigbeeAttrDef& def = profile.attrs[i];
    if (def.cluster != cluster || def.attr != attr) continue;
    if (endpoint != 0 && def.endpoint != 0 && def.endpoint != endpoint) {
      continue;
    }
    return &def;
  }
  return nullptr;
}

static char profileLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool profileAttrNameMatches(const char* defName, const char* name) {
  if (!defName || !name || *name == '\0') return false;
  for (size_t i = 0; i < 20; i++) {
    const char dc = defName[i];
    const char nc = name[i];
    if (dc == '\0' || nc == '\0') return dc == '\0' && nc == '\0';
    if (profileLowerAscii(dc) != profileLowerAscii(nc)) return false;
  }
  return name[20] == '\0';
}

const ZigbeeAttrDef* zigbeeProfileFindAttrByName(const ZigbeeProfile& profile,
                                                 const char* name) {
  if (!name || *name == '\0') return nullptr;
  const uint8_t count = profile.attrCount > ZIGBEE_PROFILE_MAX_ATTRS
                            ? ZIGBEE_PROFILE_MAX_ATTRS
                            : profile.attrCount;
  for (uint8_t i = 0; i < count; i++) {
    if (profileAttrNameMatches(profile.attrs[i].name, name)) {
      return &profile.attrs[i];
    }
  }
  return nullptr;
}

const ZigbeeCommandDef* zigbeeProfileFindCommand(const ZigbeeProfile& profile,
                                                 uint8_t endpoint,
                                                 uint16_t cluster,
                                                 uint8_t command) {
  const uint8_t count = profile.commandCount > ZIGBEE_PROFILE_MAX_COMMANDS
                            ? ZIGBEE_PROFILE_MAX_COMMANDS
                            : profile.commandCount;
  for (uint8_t i = 0; i < count; i++) {
    const ZigbeeCommandDef& def = profile.commands[i];
    if (def.cluster != cluster || def.command != command) continue;
    if (endpoint != 0 && def.endpoint != 0 && def.endpoint != endpoint) {
      continue;
    }
    return &def;
  }
  return nullptr;
}

const ZigbeeActionDef* zigbeeProfileActionById(const ZigbeeProfile& profile,
                                               uint8_t actionId) {
  if (actionId == 0) return nullptr;
  const uint8_t count = profile.actionCount > ZIGBEE_PROFILE_MAX_ACTIONS
                            ? ZIGBEE_PROFILE_MAX_ACTIONS
                            : profile.actionCount;
  for (uint8_t i = 0; i < count; i++) {
    if (profile.actions[i].actionId == actionId) return &profile.actions[i];
  }
  return nullptr;
}

const ZigbeeGestureDef* zigbeeProfileFindGesture(
    const ZigbeeProfile& profile, uint8_t endpoint, uint16_t cluster,
    uint16_t attr, uint8_t type, bool manufacturerSpecific,
    uint16_t manufacturerCode, uint8_t* outIndex) {
  const uint8_t count = profile.gestureCount > ZIGBEE_PROFILE_MAX_GESTURES
                            ? ZIGBEE_PROFILE_MAX_GESTURES
                            : profile.gestureCount;
  for (uint8_t i = 0; i < count; i++) {
    const ZigbeeGestureDef& def = profile.gestures[i];
    if (def.cluster != cluster || def.attr != attr) continue;
    if (endpoint != 0 && def.endpoint != 0 && def.endpoint != endpoint) {
      continue;
    }
    if (type != 0 && def.type != 0 && def.type != type) continue;
    if (def.flags & 0x01) {
      if (!manufacturerSpecific) continue;
      if (def.manufacturerCode != manufacturerCode) continue;
    }
    if (outIndex) *outIndex = i;
    return &def;
  }
  return nullptr;
}
