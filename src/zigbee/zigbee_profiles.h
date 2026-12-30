#ifndef ZIGBEE_PROFILES_H
#define ZIGBEE_PROFILES_H

#include <stddef.h>
#include <stdint.h>

#include "./profile_format.h"

#define ZIGBEE_PROFILE_MAX_PROFILES 32
#define ZIGBEE_PROFILE_CACHE_SLOTS 4

enum class TProfileSaveResult : uint8_t {
  Ok = 0,
  Invalid,
  Full,
  Io,
};

enum class TProfileRemoveResult : uint8_t {
  Ok = 0,
  NotFound,
  Io,
};

struct ZigbeeProfileEntry {
  char manufacturer[24];
  char model[24];
  char file[16];
  uint16_t size;
  uint8_t version;
};

// Loads the profile index from LittleFS /zigbee_profiles/index.txt.
void zigbeeProfilesBegin();

uint8_t zigbeeProfileCount();
const ZigbeeProfileEntry* zigbeeProfileAt(uint8_t index);
int zigbeeProfileFind(const char* manufacturer, const char* model);
bool zigbeeProfileNameFor(const char* manufacturer, const char* model,
                          char* out, size_t capacity);

// Loads a parsed profile through the small LRU cache.
const ZigbeeProfile* zigbeeProfileGet(int index);
const ZigbeeProfile* zigbeeProfileGetFor(const char* manufacturer,
                                         const char* model);
bool zigbeeProfileLoad(int index, ZigbeeProfile& out);
bool zigbeeProfileLoadFor(const char* manufacturer, const char* model,
                          ZigbeeProfile& out, int* outIndex = nullptr);

TProfileSaveResult zigbeeProfileSave(const uint8_t* data, size_t len);
TProfileRemoveResult zigbeeProfileRemove(const char* manufacturer,
                                         const char* model);

#endif
