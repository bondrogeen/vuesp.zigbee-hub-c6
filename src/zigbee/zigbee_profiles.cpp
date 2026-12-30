#include "./zigbee_profiles.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <stdio.h>
#include <string.h>

#include "./profile_codec.h"
#include "../utils/log.h"

namespace {

const char* kProfileDir = "/zigbee_profiles";
const char* kProfileIndexPath = "/zigbee_profiles/index.txt";
const char* kProfileIndexTmp = "/zigbee_profiles/index.tmp";

struct ProfileCacheSlot {
  uint8_t valid;
  char file[16];
  uint32_t lastUse;
  ZigbeeProfile profile;
};

static ZigbeeProfileEntry g_entries[ZIGBEE_PROFILE_MAX_PROFILES];
static uint8_t g_entryCount = 0;
static ProfileCacheSlot g_cache[ZIGBEE_PROFILE_CACHE_SLOTS];
static uint32_t g_cacheClock = 0;

void profilePath(const char* file, char* out, size_t capacity) {
  if (!out || capacity == 0) return;
  snprintf(out, capacity, "%s/%s", kProfileDir, file ? file : "");
}

void sanitizeName(const char* src, char* out, size_t capacity) {
  if (!out || capacity == 0) return;
  if (!src) {
    out[0] = '\0';
    return;
  }
  size_t n = 0;
  for (const char* p = src; *p && n + 1 < capacity; p++) {
    const unsigned char c = (unsigned char)*p;
    if (c == '|' || c == '\r' || c == '\n' || c < 0x20 || c == 0x7F) {
      out[n++] = '_';
    } else {
      out[n++] = (char)c;
    }
  }
  out[n] = '\0';
}

bool safeFileName(const char* name) {
  if (!name || !*name) return false;
  const size_t len = strlen(name);
  if (len >= sizeof(g_entries[0].file)) return false;
  for (size_t i = 0; i < len; i++) {
    const char c = name[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                    c == '-';
    if (!ok) return false;
  }
  return strstr(name, "..") == nullptr;
}

void invalidateCache(const char* file) {
  if (!file) return;
  for (uint8_t i = 0; i < ZIGBEE_PROFILE_CACHE_SLOTS; i++) {
    if (g_cache[i].valid && strcmp(g_cache[i].file, file) == 0) {
      g_cache[i].valid = 0;
    }
  }
}

ProfileCacheSlot* cacheFind(const char* file) {
  for (uint8_t i = 0; i < ZIGBEE_PROFILE_CACHE_SLOTS; i++) {
    if (g_cache[i].valid && strcmp(g_cache[i].file, file) == 0) {
      g_cache[i].lastUse = ++g_cacheClock;
      return &g_cache[i];
    }
  }
  return nullptr;
}

ProfileCacheSlot* cacheAcquire(const char* file) {
  ProfileCacheSlot* slot = cacheFind(file);
  if (slot) return slot;
  uint8_t victim = 0;
  uint32_t oldest = 0xFFFFFFFFu;
  for (uint8_t i = 0; i < ZIGBEE_PROFILE_CACHE_SLOTS; i++) {
    if (!g_cache[i].valid) {
      victim = i;
      oldest = 0;
      break;
    }
    if (g_cache[i].lastUse < oldest) {
      oldest = g_cache[i].lastUse;
      victim = i;
    }
  }
  slot = &g_cache[victim];
  slot->valid = 0;
  snprintf(slot->file, sizeof(slot->file), "%s", file);
  slot->lastUse = ++g_cacheClock;
  return slot;
}

uint8_t splitIndexLine(char* line, char** fields, uint8_t maxFields) {
  uint8_t count = 0;
  char* cursor = line;
  while (count < maxFields && cursor) {
    fields[count++] = cursor;
    char* sep = strchr(cursor, '|');
    if (sep) {
      *sep = '\0';
      cursor = sep + 1;
    } else {
      cursor = nullptr;
    }
  }
  return count;
}

void loadIndex() {
  g_entryCount = 0;
  File file = LittleFS.open(kProfileIndexPath, "r");
  if (!file) return;

  char line[96];
  size_t pos = 0;
  while (file.available() > 0) {
    const int ch = file.read();
    if (ch < 0) break;
    if (ch == '\r') continue;
    if (ch == '\n') {
      line[pos] = '\0';
      pos = 0;
      // Parsed below through the shared helper.
      char* fields[3];
      if (splitIndexLine(line, fields, 3) != 3) continue;
      if (g_entryCount >= ZIGBEE_PROFILE_MAX_PROFILES) break;
      if (!safeFileName(fields[2])) continue;
      ZigbeeProfileEntry& entry = g_entries[g_entryCount];
      memset(&entry, 0, sizeof(entry));
      sanitizeName(fields[0], entry.manufacturer, sizeof(entry.manufacturer));
      sanitizeName(fields[1], entry.model, sizeof(entry.model));
      snprintf(entry.file, sizeof(entry.file), "%s", fields[2]);
      char path[48];
      profilePath(entry.file, path, sizeof(path));
      File pf = LittleFS.open(path, "r");
      if (!pf) continue;
      entry.size = (uint16_t)pf.size();
      uint8_t header[ZIGBEE_PROFILE_HEADER_SIZE];
      if (pf.size() >= sizeof(header) &&
          pf.read(header, sizeof(header)) == (int)sizeof(header)) {
        entry.version = header[4];
      } else {
        entry.version = 0;
      }
      pf.close();
      if (entry.size != ZIGBEE_PROFILE_TOTAL_SIZE ||
          entry.version != ZIGBEE_PROFILE_FORMAT_VERSION) {
        continue;
      }
      g_entryCount++;
      continue;
    }
    if (pos < sizeof(line) - 1) line[pos++] = (char)ch;
  }
  if (pos > 0) {
    line[pos] = '\0';
    char* fields[3];
    if (splitIndexLine(line, fields, 3) == 3 &&
        g_entryCount < ZIGBEE_PROFILE_MAX_PROFILES &&
        safeFileName(fields[2])) {
      ZigbeeProfileEntry& entry = g_entries[g_entryCount];
      memset(&entry, 0, sizeof(entry));
      sanitizeName(fields[0], entry.manufacturer, sizeof(entry.manufacturer));
      sanitizeName(fields[1], entry.model, sizeof(entry.model));
      snprintf(entry.file, sizeof(entry.file), "%s", fields[2]);
      char path[48];
      profilePath(entry.file, path, sizeof(path));
      File pf = LittleFS.open(path, "r");
      if (pf) {
        entry.size = (uint16_t)pf.size();
        uint8_t header[ZIGBEE_PROFILE_HEADER_SIZE];
        if (pf.size() >= sizeof(header) &&
            pf.read(header, sizeof(header)) == (int)sizeof(header)) {
          entry.version = header[4];
        } else {
          entry.version = 0;
        }
        pf.close();
        if (entry.size == ZIGBEE_PROFILE_TOTAL_SIZE &&
            entry.version == ZIGBEE_PROFILE_FORMAT_VERSION) {
          g_entryCount++;
        }
      }
    }
  }
  file.close();
}

bool writeIndex() {
  File file = LittleFS.open(kProfileIndexTmp, "w");
  if (!file) return false;
  for (uint8_t i = 0; i < g_entryCount; i++) {
    const ZigbeeProfileEntry& entry = g_entries[i];
    file.printf("%s|%s|%s\n", entry.manufacturer, entry.model, entry.file);
  }
  file.close();
  LittleFS.remove(kProfileIndexPath);
  if (!LittleFS.rename(kProfileIndexTmp, kProfileIndexPath)) {
    VUESP_LOG(1, "[zigbee] profile index rename failed\n");
    LittleFS.remove(kProfileIndexTmp);
    return false;
  }
  return true;
}

int findEntry(const char* manufacturer, const char* model) {
  char cleanManufacturer[24];
  char cleanModel[24];
  sanitizeName(manufacturer, cleanManufacturer, sizeof(cleanManufacturer));
  sanitizeName(model, cleanModel, sizeof(cleanModel));
  if (cleanModel[0] == '\0') return -1;
  for (uint8_t i = 0; i < g_entryCount; i++) {
    const ZigbeeProfileEntry& entry = g_entries[i];
    if (!zigbeeProfileNamesMatch(entry.manufacturer, entry.model,
                                 cleanManufacturer, cleanModel)) {
      continue;
    }
    return (int)i;
  }
  return -1;
}

bool nextProfileFile(char* out, size_t capacity) {
  for (uint8_t slot = 0; slot < ZIGBEE_PROFILE_MAX_PROFILES; slot++) {
    char candidate[16];
    snprintf(candidate, sizeof(candidate), "p%u.vpb", (unsigned)slot);
    bool used = false;
    for (uint8_t i = 0; i < g_entryCount; i++) {
      if (strcmp(g_entries[i].file, candidate) == 0) {
        used = true;
        break;
      }
    }
    if (!used) {
      snprintf(out, capacity, "%s", candidate);
      return true;
    }
  }
  return false;
}

}  // namespace

void zigbeeProfilesBegin() {
  memset(g_entries, 0, sizeof(g_entries));
  memset(g_cache, 0, sizeof(g_cache));
  g_entryCount = 0;
  g_cacheClock = 0;
  if (!LittleFS.exists(kProfileDir)) {
    LittleFS.mkdir(kProfileDir);
  }
  loadIndex();
  VUESP_LOG(2, "[zigbee] profiles loaded: %u\n", (unsigned)g_entryCount);
}

uint8_t zigbeeProfileCount() { return g_entryCount; }

const ZigbeeProfileEntry* zigbeeProfileAt(uint8_t index) {
  if (index >= g_entryCount) return nullptr;
  return &g_entries[index];
}

int zigbeeProfileFind(const char* manufacturer, const char* model) {
  return findEntry(manufacturer, model);
}

bool zigbeeProfileNameFor(const char* manufacturer, const char* model,
                          char* out, size_t capacity) {
  if (!out || capacity == 0) return false;
  out[0] = '\0';
  const int index = findEntry(manufacturer, model);
  if (index < 0) return false;
  const ZigbeeProfileEntry& entry = g_entries[index];
  if (entry.manufacturer[0] != '\0') {
    snprintf(out, capacity, "%s/%s", entry.manufacturer, entry.model);
  } else {
    snprintf(out, capacity, "%s", entry.model);
  }
  return true;
}

const ZigbeeProfile* zigbeeProfileGet(int index) {
  if (index < 0 || index >= g_entryCount) return nullptr;
  const ZigbeeProfileEntry& entry = g_entries[index];
  ProfileCacheSlot* cached = cacheFind(entry.file);
  if (cached) {
    cached->lastUse = ++g_cacheClock;
    return &cached->profile;
  }

  char path[48];
  profilePath(entry.file, path, sizeof(path));
  File file = LittleFS.open(path, "r");
  if (!file) return nullptr;
  if (file.size() != ZIGBEE_PROFILE_TOTAL_SIZE) {
    file.close();
    return nullptr;
  }
  uint8_t buffer[ZIGBEE_PROFILE_TOTAL_SIZE];
  const int read = file.read(buffer, sizeof(buffer));
  file.close();
  if (read != (int)sizeof(buffer) ||
      !zigbeeProfileValidate(buffer, sizeof(buffer))) {
    return nullptr;
  }
  ProfileCacheSlot* slot = cacheAcquire(entry.file);
  memcpy(&slot->profile, buffer + ZIGBEE_PROFILE_HEADER_SIZE,
         sizeof(ZigbeeProfile));
  slot->lastUse = ++g_cacheClock;
  slot->valid = 1;
  return &slot->profile;
}

const ZigbeeProfile* zigbeeProfileGetFor(const char* manufacturer,
                                         const char* model) {
  const int index = findEntry(manufacturer, model);
  if (index < 0) return nullptr;
  return zigbeeProfileGet(index);
}

bool zigbeeProfileLoad(int index, ZigbeeProfile& out) {
  const ZigbeeProfile* profile = zigbeeProfileGet(index);
  if (!profile) return false;
  out = *profile;
  return true;
}

bool zigbeeProfileLoadFor(const char* manufacturer, const char* model,
                          ZigbeeProfile& out, int* outIndex) {
  const int index = findEntry(manufacturer, model);
  if (outIndex) *outIndex = index;
  if (index < 0) return false;
  return zigbeeProfileLoad(index, out);
}

TProfileSaveResult zigbeeProfileSave(const uint8_t* data, size_t len) {
  if (!zigbeeProfileValidate(data, len)) return TProfileSaveResult::Invalid;

  ZigbeeProfile profile;
  if (!zigbeeProfileParse(data, len, profile)) {
    return TProfileSaveResult::Invalid;
  }

  char cleanManufacturer[24];
  char cleanModel[24];
  sanitizeName(profile.manufacturer, cleanManufacturer,
               sizeof(cleanManufacturer));
  sanitizeName(profile.model, cleanModel, sizeof(cleanModel));
  if (cleanModel[0] == '\0') return TProfileSaveResult::Invalid;

  int existing = findEntry(cleanManufacturer, cleanModel);
  bool newEntry = existing < 0;
  if (newEntry && g_entryCount >= ZIGBEE_PROFILE_MAX_PROFILES) {
    return TProfileSaveResult::Full;
  }

  char fileName[16];
  if (existing >= 0) {
    snprintf(fileName, sizeof(fileName), "%s", g_entries[existing].file);
  } else if (!nextProfileFile(fileName, sizeof(fileName))) {
    return TProfileSaveResult::Full;
  }

  if (!LittleFS.exists(kProfileDir)) {
    LittleFS.mkdir(kProfileDir);
  }

  char finalPath[48];
  char tmpPath[48];
  profilePath(fileName, finalPath, sizeof(finalPath));
  snprintf(tmpPath, sizeof(tmpPath), "%s/%s.tmp", kProfileDir, fileName);
  File out = LittleFS.open(tmpPath, "w");
  if (!out) return TProfileSaveResult::Io;
  const size_t written = out.write(data, len);
  out.close();
  if (written != len) {
    LittleFS.remove(tmpPath);
    return TProfileSaveResult::Io;
  }
  if (LittleFS.exists(finalPath)) LittleFS.remove(finalPath);
  if (!LittleFS.rename(tmpPath, finalPath)) {
    LittleFS.remove(tmpPath);
    return TProfileSaveResult::Io;
  }

  ZigbeeProfileEntry entry;
  memset(&entry, 0, sizeof(entry));
  snprintf(entry.manufacturer, sizeof(entry.manufacturer), "%s",
           cleanManufacturer);
  snprintf(entry.model, sizeof(entry.model), "%s", cleanModel);
  snprintf(entry.file, sizeof(entry.file), "%s", fileName);
  entry.size = (uint16_t)len;
  entry.version = data[4];

  if (existing >= 0) {
    g_entries[existing] = entry;
  } else {
    g_entries[g_entryCount++] = entry;
  }
  invalidateCache(fileName);

  if (!writeIndex()) {
    if (newEntry) {
      g_entryCount--;
      LittleFS.remove(finalPath);
    }
    return TProfileSaveResult::Io;
  }
  return TProfileSaveResult::Ok;
}

TProfileRemoveResult zigbeeProfileRemove(const char* manufacturer,
                                         const char* model) {
  const int index = findEntry(manufacturer, model);
  if (index < 0) return TProfileRemoveResult::NotFound;

  char fileName[16];
  snprintf(fileName, sizeof(fileName), "%s", g_entries[index].file);
  char path[48];
  profilePath(fileName, path, sizeof(path));
  if (LittleFS.exists(path)) LittleFS.remove(path);
  invalidateCache(fileName);

  for (uint8_t i = (uint8_t)index; i + 1 < g_entryCount; i++) {
    g_entries[i] = g_entries[i + 1];
  }
  if (g_entryCount > 0) g_entryCount--;
  memset(&g_entries[g_entryCount], 0, sizeof(g_entries[0]));
  if (!writeIndex()) return TProfileRemoveResult::Io;
  return TProfileRemoveResult::Ok;
}
