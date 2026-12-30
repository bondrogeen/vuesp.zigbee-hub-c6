#include "./zigbee_api.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "./profile_format.h"
#include "./profile_codec.h"
#include "./zigbee.h"
#include "./zigbee_profiles.h"
#include "./zigbee_zcl.h"
#include "../webserver/webserver.h"

namespace {

static uint8_t* g_profileUpload = nullptr;
static size_t g_profileUploadLen = 0;
static bool g_profileUploadBusy = false;
static uint32_t g_profileUploadSeq = 0;
static bool g_profileUploadError = false;

static void releaseProfileUpload() {
  if (g_profileUpload) {
    free(g_profileUpload);
    g_profileUpload = nullptr;
  }
  g_profileUploadLen = 0;
  g_profileUploadBusy = false;
}

static void sendError(AsyncWebServerRequest* request, int code,
                      const char* message) {
  char body[160];
  snprintf(body, sizeof(body), "{\"state\":false,\"error\":\"%s\"}", message);
  request->send(code, RES_TYPE_JSON, body);
}

static bool rejectBridgeMode(AsyncWebServerRequest* request) {
  if (!zigbeeBridgeMode()) return false;
  sendError(request, 409, "bridge mode");
  return true;
}

static const char* configModeName(uint8_t mode) {
  return mode == ZIGBEE_MODE_BRIDGE ? "bridge" : "native";
}

static void sendConfigJson(AsyncWebServerRequest* request) {
  char body[128];
  snprintf(body, sizeof(body),
           "{\"state\":true,\"mode\":\"%s\",\"port\":%u,\"restartRequired\":%s}",
           configModeName(zigbeeConfigMode()), (unsigned)zigbeeConfigPort(),
           zigbeeRestartRequired() ? "true" : "false");
  request->send(200, RES_TYPE_JSON, body);
}

static void sendNoCache(AsyncResponseStream* response) {
  response->addHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
}

static void printJsonString(Print& out, const char* text) {
  out.print('"');
  if (text) {
    for (const unsigned char* p = (const unsigned char*)text; *p; p++) {
      const unsigned char c = *p;
      switch (c) {
        case '"':
          out.print("\\\"");
          break;
        case '\\':
          out.print("\\\\");
          break;
        case '\b':
          out.print("\\b");
          break;
        case '\f':
          out.print("\\f");
          break;
        case '\n':
          out.print("\\n");
          break;
        case '\r':
          out.print("\\r");
          break;
        case '\t':
          out.print("\\t");
          break;
        default:
          if (c < 0x20) {
            out.printf("\\u%04X", (unsigned)c);
          } else {
            out.write(c);
          }
          break;
      }
    }
  }
  out.print('"');
}

static bool parseUintText(const char* text, uint32_t& out) {
  if (!text || !*text) return false;
  uint32_t base = 10;
  if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    base = 16;
    text += 2;
    if (!*text) return false;
  }
  if (*text == '-' || *text == '+') return false;
  uint32_t value = 0;
  uint8_t digits = 0;
  while (*text) {
    const char c = *text++;
    uint32_t digit;
    if (c >= '0' && c <= '9') {
      digit = (uint32_t)(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      digit = (uint32_t)(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      digit = (uint32_t)(c - 'A' + 10);
    } else {
      return false;
    }
    if (digit >= base) return false;
    if (value > (0xFFFFFFFFu - digit) / base) return false;
    value = value * base + digit;
    digits++;
  }
  if (digits == 0) return false;
  out = value;
  return true;
}

static bool readUintParam(AsyncWebServerRequest* request, const char* name,
                          uint32_t& out, uint32_t defaultValue, bool required) {
  if (!request->hasParam(name)) {
    if (required) return false;
    out = defaultValue;
    return true;
  }
  return parseUintText(request->getParam(name)->value().c_str(), out);
}

struct AttrRender {
  bool numeric;
  bool isFloat;
  bool isSigned;
  uint64_t u;
  int64_t i;
  double f;
  char valueText[64];
  char text[64];
};

static void copyLimited(char* dst, size_t capacity, const char* src,
                        size_t srcLen) {
  if (!dst || capacity == 0) return;
  if (!src) srcLen = 0;
  if (srcLen >= capacity) srcLen = capacity - 1;
  if (srcLen > 0) memcpy(dst, src, srcLen);
  dst[srcLen] = '\0';
}

static void bytesToHex(const uint8_t* data, uint8_t len, char* out,
                       size_t capacity) {
  if (!out || capacity == 0) return;
  static const char kHex[] = "0123456789ABCDEF";
  size_t pos = 0;
  for (uint8_t i = 0; i < len && pos + 2 < capacity; i++) {
    out[pos++] = kHex[(data[i] >> 4) & 0x0F];
    out[pos++] = kHex[data[i] & 0x0F];
  }
  out[pos] = '\0';
}

static bool isSignedType(uint8_t type) {
  return type >= ZCL_TYPE_INT8 && type <= ZCL_TYPE_INT64;
}

static bool isUnsignedType(uint8_t type) {
  return type == ZCL_TYPE_BOOL || type == ZCL_TYPE_BITMAP8 ||
         type == ZCL_TYPE_BITMAP16 || type == ZCL_TYPE_BITMAP24 ||
         type == ZCL_TYPE_BITMAP32 || type == ZCL_TYPE_UINT8 ||
         type == ZCL_TYPE_UINT16 || type == ZCL_TYPE_UINT24 ||
         type == ZCL_TYPE_UINT32 || type == ZCL_TYPE_UINT40 ||
         type == ZCL_TYPE_UINT48 || type == ZCL_TYPE_UINT56 ||
         type == ZCL_TYPE_UINT64 || type == ZCL_TYPE_ENUM8 ||
         type == ZCL_TYPE_ENUM16;
}

static const char* unitSuffix(uint8_t unit) {
  switch (unit) {
    case ZIGBEEUNIT_C:
      return "°C";
    case ZIGBEEUNIT_PERCENT:
      return "%";
    case ZIGBEEUNIT_VOLT:
      return "V";
    case ZIGBEEUNIT_AMP:
      return "A";
    case ZIGBEEUNIT_WATT:
      return "W";
    case ZIGBEEUNIT_HPA:
      return "hPa";
    case ZIGBEEUNIT_LUX:
      return "lx";
    case ZIGBEEUNIT_PPM:
      return "ppm";
    default:
      return nullptr;
  }
}

static void renderAttr(const ZigbeeDevice& dev, const ZigbeeAttr& attr,
                       AttrRender& out,
                       const ZigbeeAttrDef* def = nullptr) {
  memset(&out, 0, sizeof(out));
  const uint8_t* raw = attr.raw;
  uint8_t len = attr.len;
  if (len > ZIGBEE_ATTR_RAW_BYTES) len = ZIGBEE_ATTR_RAW_BYTES;

  uint64_t rawU = 0;
  for (uint8_t i = 0; i < len; i++) {
    rawU |= ((uint64_t)raw[i]) << (8 * i);
  }

  const bool isStringType =
      attr.type == ZCL_TYPE_CHAR_STRING || attr.type == ZCL_TYPE_LONG_CHAR_STRING;
  const bool isBytesType =
      attr.type == ZCL_TYPE_OCTET_STRING ||
      attr.type == ZCL_TYPE_LONG_OCTET_STRING || attr.type == ZCL_TYPE_IEEE;

  if (isStringType) {
    out.numeric = false;
    const char* known = nullptr;
    if (attr.cluster == ZCL_CLUSTER_BASIC) {
      if (attr.attr == 0x0004) known = dev.manufacturer;
      else if (attr.attr == 0x0005) known = dev.model;
    }
    if (known && known[0] != '\0') {
      copyLimited(out.valueText, sizeof(out.valueText), known, strlen(known));
    } else {
      copyLimited(out.valueText, sizeof(out.valueText), (const char*)raw, len);
    }
    snprintf(out.text, sizeof(out.text), "%s", out.valueText);
    return;
  }

  if (isBytesType) {
    out.numeric = false;
    if (attr.type == ZCL_TYPE_IEEE && len == 8) {
      zigbeeFormatIeeeHex(raw, out.valueText);
    } else {
      bytesToHex(raw, len, out.valueText, sizeof(out.valueText));
    }
    snprintf(out.text, sizeof(out.text), "%s", out.valueText);
    return;
  }

  out.numeric = true;
  if (attr.type == ZCL_TYPE_SINGLE) {
    out.isFloat = true;
    float f = 0.0f;
    const uint32_t bits = (uint32_t)rawU;
    memcpy(&f, &bits, sizeof(f));
    if (!isfinite(f)) f = 0.0f;
    out.f = (double)f;
    snprintf(out.text, sizeof(out.text), "%.3f", out.f);
  } else if (isSignedType(attr.type)) {
    out.isSigned = true;
    int64_t signedValue = 0;
    if (len > 0) {
      if (len >= 8) {
        signedValue = (int64_t)rawU;
      } else {
        uint64_t value = rawU;
        const uint64_t sign = (uint64_t)1 << (len * 8 - 1);
        if (value & sign) {
          value |= ~(((uint64_t)1 << (len * 8)) - 1);
        }
        signedValue = (int64_t)value;
      }
    }
    out.i = signedValue;
    snprintf(out.text, sizeof(out.text), "%lld", (long long)signedValue);
  } else if (isUnsignedType(attr.type)) {
    out.u = rawU;
    snprintf(out.text, sizeof(out.text), "%llu", (unsigned long long)rawU);
  } else {
    out.u = rawU;
    snprintf(out.text, sizeof(out.text), "%llu", (unsigned long long)rawU);
  }

  // Human-readable scaling for common sensor attributes.
  if (out.numeric) {
    const double num = out.isFloat ? out.f
                                   : (out.isSigned ? (double)out.i
                                                   : (double)out.u);
    if (attr.cluster == ZCL_CLUSTER_ON_OFF && attr.attr == 0x0000) {
      snprintf(out.text, sizeof(out.text), "%s", num != 0.0 ? "on" : "off");
    } else if (attr.cluster == ZCL_CLUSTER_OCCUPANCY && attr.attr == 0x0000) {
      snprintf(out.text, sizeof(out.text), "%s",
               (out.u & 1u) ? "occupied" : "clear");
    } else if (attr.cluster == ZCL_CLUSTER_TEMPERATURE && attr.attr == 0x0000) {
      snprintf(out.text, sizeof(out.text), "%.1f °C", num / 100.0);
    } else if (attr.cluster == ZCL_CLUSTER_HUMIDITY && attr.attr == 0x0000) {
      snprintf(out.text, sizeof(out.text), "%.1f %%", num / 100.0);
    } else if (attr.cluster == ZCL_CLUSTER_PRESSURE && attr.attr == 0x0000) {
      snprintf(out.text, sizeof(out.text), "%.0f hPa", num);
    } else if (attr.cluster == ZCL_CLUSTER_ILLUMINANCE && attr.attr == 0x0000) {
      const double lux =
          (out.u == 0) ? 0.0 : pow(10.0, ((double)out.u - 1.0) / 10000.0);
      snprintf(out.text, sizeof(out.text), "%.1f lx", lux);
    } else if (attr.cluster == ZCL_CLUSTER_POWER && attr.attr == 0x0020) {
      snprintf(out.text, sizeof(out.text), "%.1f V", num / 10.0);
    } else if (attr.cluster == ZCL_CLUSTER_POWER && attr.attr == 0x0021) {
      snprintf(out.text, sizeof(out.text), "%.0f %%", num / 2.0);
    } else if (attr.cluster == ZCL_CLUSTER_IAS_ZONE && attr.attr == 0x0000) {
      snprintf(out.text, sizeof(out.text), "%s",
               out.u != 0 ? "enrolled" : "not enrolled");
    } else if (attr.cluster == ZCL_CLUSTER_IAS_ZONE && attr.attr == 0x0002) {
      const uint16_t bits = (uint16_t)out.u;
      if (bits == 0) {
        snprintf(out.text, sizeof(out.text), "clear");
      } else {
        char flags[48];
        flags[0] = '\0';
        if (bits & 0x0001) strncat(flags, "alarm1", sizeof(flags) - strlen(flags) - 1);
        if (bits & 0x0002) {
          if (flags[0]) strncat(flags, ",", sizeof(flags) - strlen(flags) - 1);
          strncat(flags, "alarm2", sizeof(flags) - strlen(flags) - 1);
        }
        if (bits & 0x0004) {
          if (flags[0]) strncat(flags, ",", sizeof(flags) - strlen(flags) - 1);
          strncat(flags, "tamper", sizeof(flags) - strlen(flags) - 1);
        }
        if (bits & 0x0008) {
          if (flags[0]) strncat(flags, ",", sizeof(flags) - strlen(flags) - 1);
          strncat(flags, "battery", sizeof(flags) - strlen(flags) - 1);
        }
        snprintf(out.text, sizeof(out.text), "%s", flags);
      }
    } else if (attr.cluster == ZCL_CLUSTER_ELECTRICAL &&
               attr.attr == 0x050B) {
      snprintf(out.text, sizeof(out.text), "%.0f W", num);
    }

    // Profile scaling and unit override the built-in display when present.
    if (def && (def->scale != 0 || def->unit != 0)) {
      const double num2 = out.isFloat ? out.f
                                      : (out.isSigned ? (double)out.i
                                                      : (double)out.u);
      if (def->unit == ZIGBEEUNIT_BOOL) {
        snprintf(out.text, sizeof(out.text), "%s", num2 != 0.0 ? "on" : "off");
      } else {
        const double scaled = num2 * pow(10.0, (double)def->scale);
        int decimals = 0;
        if (def->scale < 0) {
          decimals = -def->scale;
          if (decimals > 4) decimals = 4;
        }
        char buf[48];
        if (decimals > 0) {
          snprintf(buf, sizeof(buf), "%.*f", decimals, scaled);
        } else if (fabs(scaled - (double)(long long)llround(scaled)) < 0.0001) {
          snprintf(buf, sizeof(buf), "%.0f", scaled);
        } else {
          snprintf(buf, sizeof(buf), "%.2f", scaled);
        }
        const char* suffix = unitSuffix(def->unit);
        if (suffix) {
          snprintf(out.text, sizeof(out.text), "%s %s", buf, suffix);
        } else {
          snprintf(out.text, sizeof(out.text), "%s", buf);
        }
      }
    }
  }
}

static void printAttrJson(Print& out, const ZigbeeDevice& dev,
                          const ZigbeeAttr& attr,
                          const ZigbeeProfile* profile) {
  const ZigbeeAttrDef* def =
      profile ? zigbeeProfileFindAttr(*profile, 0, attr.cluster, attr.attr)
              : nullptr;
  AttrRender render;
  renderAttr(dev, attr, render, def);
  double number = 0.0;
  const bool hasNumber = zigbeeAttrNumber(attr.cluster, attr.attr, attr, def,
                                          number);
  out.printf("{\"cluster\":%u,\"attr\":%u,\"type\":%u",
             (unsigned)attr.cluster, (unsigned)attr.attr,
             (unsigned)attr.type);
  if (def && def->name[0] != '\0') {
    out.print(",\"name\":");
    char name[20];
    copyLimited(name, sizeof(name), def->name, sizeof(def->name));
    printJsonString(out, name);
  }
  out.print(",\"value\":");
  if (render.numeric) {
    if (render.isFloat) {
      out.printf("%.3f", render.f);
    } else if (render.isSigned) {
      out.printf("%lld", (long long)render.i);
    } else {
      out.printf("%llu", (unsigned long long)render.u);
    }
  } else {
    printJsonString(out, render.valueText);
  }
  out.print(",\"text\":");
  printJsonString(out, render.text);
  if (hasNumber) {
    out.print(",\"number\":");
    out.printf("%.3f", number);
  }
  out.print('}');
}

static void printDeviceJson(Print& out, const ZigbeeDevice& dev,
                            uint32_t now) {
  char ieeeHex[17];
  zigbeeFormatIeeeHex(dev.ieee, ieeeHex);
  const uint32_t age = now - dev.lastSeen;
  const ZigbeeProfile* profile =
      dev.profileApplied ? zigbeeProfileGetFor(dev.manufacturer, dev.model)
                         : nullptr;
  const bool hasProfile = profile != nullptr;
  out.printf("{\"short\":%u,\"ieee\":", (unsigned)dev.shortAddr);
  printJsonString(out, ieeeHex);
  out.print(",\"name\":");
  printJsonString(out, dev.name);
  out.print(",\"manufacturer\":");
  printJsonString(out, dev.manufacturer);
  out.print(",\"model\":");
  printJsonString(out, dev.model);
  out.print(",\"profile\":");
  if (hasProfile) {
    char profileName[52];
    if (!zigbeeProfileNameFor(dev.manufacturer, dev.model, profileName,
                              sizeof(profileName))) {
      profileName[0] = '\0';
    }
    printJsonString(out, profileName);
  } else {
    out.print("null");
  }
  out.printf(",\"profileApplied\":%s", hasProfile ? "true" : "false");
  out.printf(",\"online\":%s,\"lastSeen\":%lu,\"endpoints\":[",
             dev.online ? "true" : "false",
             (unsigned long)(age / 1000u));
  for (uint8_t i = 0; i < dev.endpointCount && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    const ZigbeeEndpoint& ep = dev.endpoints[i];
    if (i > 0) out.print(',');
    out.printf("{\"endpoint\":%u,\"profile\":%u,\"deviceId\":%u,\"in\":[",
               (unsigned)ep.endpoint, (unsigned)ep.profile,
               (unsigned)ep.deviceId);
    for (uint8_t c = 0; c < ep.inCount && c < ZIGBEE_MAX_IN_CLUSTERS; c++) {
      if (c > 0) out.print(',');
      out.printf("%u", (unsigned)ep.inClusters[c]);
    }
    out.print("],\"out\":[");
    for (uint8_t c = 0; c < ep.outCount && c < ZIGBEE_MAX_OUT_CLUSTERS; c++) {
      if (c > 0) out.print(',');
      out.printf("%u", (unsigned)ep.outClusters[c]);
    }
    out.print("]}");
  }
  out.print("],\"attrs\":[");
  bool first = true;
  for (uint8_t i = 0; i < dev.attrCount && i < ZIGBEE_MAX_ATTRS; i++) {
    if (!dev.attrs[i].valid) continue;
    if (!first) out.print(',');
    first = false;
    printAttrJson(out, dev, dev.attrs[i], profile);
  }
  out.print("]}");
}

static void onZigbeeStatus(AsyncWebServerRequest* request) {
  AsyncResponseStream* response = request->beginResponseStream(RES_TYPE_JSON);
  if (zigbeeBridgeMode()) {
    response->print("{\"state\":true,\"mode\":\"bridge\"");
    response->printf(
        ",\"port\":%u,\"ready\":false,\"deviceState\":0,\"stateName\":\"bridge\","
        "\"version\":\"\",\"permit\":0,\"devices\":0,\"tx\":0,\"rx\":0,"
        "\"errors\":0,\"lastError\":0,\"bridgeClient\":%s,\"bridgeClientIp\":",
        (unsigned)zigbeeBridgePort(),
        zigbeeBridgeClientConnected() ? "true" : "false");
    printJsonString(*response, zigbeeBridgeClientIp());
    response->print('}');
    sendNoCache(response);
    request->send(response);
    return;
  }
  response->printf(
      "{\"state\":true,\"mode\":\"native\",\"port\":%u,\"ready\":%s,"
      "\"deviceState\":%u,\"stateName\":",
      (unsigned)zigbeeBridgePort(), zigbeeReady() ? "true" : "false",
      (unsigned)zigbeeZdoState());
  printJsonString(*response, zigbeeStateName());
  response->print(",\"version\":");
  printJsonString(*response, zigbeeVersion());
  response->printf(
      ",\"permit\":%u,\"devices\":%u,\"tx\":%lu,\"rx\":%lu,\"errors\":%lu,"
      "\"lastError\":%u}",
      (unsigned)zigbeePermitRemaining(), (unsigned)zigbeeDeviceCount(),
      (unsigned long)zigbeeTxCount(), (unsigned long)zigbeeRxCount(),
      (unsigned long)zigbeeErrorCount(), (unsigned)zigbeeLastError());
  sendNoCache(response);
  request->send(response);
}

static void onZigbeeConfigGet(AsyncWebServerRequest* request) {
  sendConfigJson(request);
}

static void onZigbeeConfigPost(AsyncWebServerRequest* request) {
  uint8_t mode = zigbeeConfigMode();
  uint16_t port = zigbeeConfigPort();
  const bool hasMode = request->hasParam("mode");
  const bool hasPort = request->hasParam("port");
  if (!hasMode && !hasPort) {
    sendError(request, 400, "mode or port required");
    return;
  }
  if (hasMode) {
    const String value = request->getParam("mode")->value();
    if (value == "native") {
      mode = ZIGBEE_MODE_NATIVE;
    } else if (value == "bridge") {
      mode = ZIGBEE_MODE_BRIDGE;
    } else {
      sendError(request, 400, "invalid mode");
      return;
    }
  }
  if (hasPort) {
    uint32_t value = 0;
    if (!parseUintText(request->getParam("port")->value().c_str(), value) ||
        value < 1 || value > 65535u) {
      sendError(request, 400, "invalid port");
      return;
    }
    port = (uint16_t)value;
  }
  if (!zigbeeSetConfig(mode, port)) {
    sendError(request, 500, "storage error");
    return;
  }
  sendConfigJson(request);
}

static void onZigbeeDevices(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  const uint32_t now = millis();
  AsyncResponseStream* response = request->beginResponseStream(RES_TYPE_JSON);
  response->print("{\"state\":true,\"devices\":[");
  bool first = true;
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    const ZigbeeDevice* dev = zigbeeDeviceAt(i);
    if (!dev) continue;
    if (!first) response->print(',');
    first = false;
    printDeviceJson(*response, *dev, now);
  }
  response->print("]}");
  sendNoCache(response);
  request->send(response);
}

static void onZigbeeDevice(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  int idx = -1;
  if (request->hasParam("short")) {
    uint32_t shortAddr = 0;
    if (!parseUintText(request->getParam("short")->value().c_str(),
                       shortAddr) ||
        shortAddr > 0xFFFFu) {
      sendError(request, 400, "invalid short");
      return;
    }
    idx = zigbeeFindDeviceByShort((uint16_t)shortAddr);
  } else if (request->hasParam("ieee")) {
    const String ieee = request->getParam("ieee")->value();
    uint8_t parsed[8];
    if (!zigbeeParseIeeeHex(ieee.c_str(), parsed)) {
      sendError(request, 400, "invalid ieee");
      return;
    }
    idx = zigbeeFindDeviceByIeeeHex(ieee.c_str());
  } else {
    sendError(request, 400, "short or ieee required");
    return;
  }

  if (idx < 0) {
    sendError(request, 404, "device not found");
    return;
  }
  const ZigbeeDevice* dev = zigbeeDeviceAt((uint8_t)idx);
  if (!dev) {
    sendError(request, 404, "device not found");
    return;
  }
  AsyncResponseStream* response = request->beginResponseStream(RES_TYPE_JSON);
  response->print("{\"state\":true,\"device\":");
  printDeviceJson(*response, *dev, millis());
  response->print('}');
  sendNoCache(response);
  request->send(response);
}

static void onZigbeePermit(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  uint32_t duration = 0;
  if (!readUintParam(request, "duration", duration, 0, true) ||
      duration > 254u) {
    sendError(request, 400, "invalid duration");
    return;
  }
  if (!zigbeeReady()) {
    sendError(request, 409, "not ready");
    return;
  }
  if (!zigbeePermitJoin((uint8_t)duration)) {
    sendError(request, 409, "busy");
    return;
  }
  char body[64];
  snprintf(body, sizeof(body), "{\"state\":true,\"duration\":%u}",
           (unsigned)duration);
  request->send(200, RES_TYPE_JSON, body);
}

static void onZigbeeReset(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  if (!zigbeeReady()) {
    sendError(request, 409, "not ready");
    return;
  }
  if (!zigbeeResetNetwork()) {
    sendError(request, 409, "busy");
    return;
  }
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

static void onZigbeeCmd(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  uint32_t shortAddr = 0;
  uint32_t endpoint = 1;
  if (!readUintParam(request, "short", shortAddr, 0, true) ||
      shortAddr > 0xFFFFu ||
      !readUintParam(request, "endpoint", endpoint, 1, false) ||
      endpoint == 0 || endpoint > 255u) {
    sendError(request, 400, "invalid address");
    return;
  }
  if (!request->hasParam("cmd")) {
    sendError(request, 400, "cmd required");
    return;
  }
  const String cmd = request->getParam("cmd")->value();
  if (zigbeeFindDeviceByShort((uint16_t)shortAddr) < 0) {
    sendError(request, 404, "device not found");
    return;
  }
  if (!zigbeeReady()) {
    sendError(request, 409, "not ready");
    return;
  }

  bool ok = false;
  if (cmd == "on" || cmd == "off" || cmd == "toggle") {
    uint8_t action = ZCL_ONOFF_CMD_OFF;
    if (cmd == "on") action = ZCL_ONOFF_CMD_ON;
    else if (cmd == "toggle") action = ZCL_ONOFF_CMD_TOGGLE;
    ok = zigbeeOnOff((uint16_t)shortAddr, (uint8_t)endpoint, action);
  } else if (cmd == "level") {
    uint32_t value = 0;
    uint32_t transition = 0;
    if (!readUintParam(request, "value", value, 0, true) || value > 254u ||
        !readUintParam(request, "transition", transition, 0, false) ||
        transition > 0xFFFFu) {
      sendError(request, 400, "invalid level");
      return;
    }
    ok = zigbeeLevel((uint16_t)shortAddr, (uint8_t)endpoint, (uint8_t)value,
                     (uint16_t)transition);
  } else {
    sendError(request, 400, "invalid cmd");
    return;
  }

  if (!ok) {
    sendError(request, 409, "busy");
    return;
  }
  if (cmd == "level") {
    zigbeeReadAttr((uint16_t)shortAddr, (uint8_t)endpoint, ZCL_CLUSTER_LEVEL,
                   0x0000);
  } else {
    zigbeeReadAttr((uint16_t)shortAddr, (uint8_t)endpoint, ZCL_CLUSTER_ON_OFF,
                   0x0000);
  }
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

static void onZigbeeRead(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  uint32_t shortAddr = 0;
  uint32_t endpoint = 1;
  uint32_t cluster = 0;
  uint32_t attr = 0;
  if (!readUintParam(request, "short", shortAddr, 0, true) ||
      shortAddr > 0xFFFFu ||
      !readUintParam(request, "endpoint", endpoint, 1, false) ||
      endpoint == 0 || endpoint > 255u ||
      !readUintParam(request, "cluster", cluster, 0, true) || cluster > 0xFFFFu ||
      !readUintParam(request, "attr", attr, 0, true) || attr > 0xFFFFu) {
    sendError(request, 400, "invalid parameters");
    return;
  }
  if (zigbeeFindDeviceByShort((uint16_t)shortAddr) < 0) {
    sendError(request, 404, "device not found");
    return;
  }
  if (!zigbeeReady()) {
    sendError(request, 409, "not ready");
    return;
  }
  if (!zigbeeReadAttr((uint16_t)shortAddr, (uint8_t)endpoint,
                      (uint16_t)cluster, (uint16_t)attr)) {
    sendError(request, 409, "busy");
    return;
  }
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

static void onZigbeeRemove(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  uint32_t shortAddr = 0;
  if (!readUintParam(request, "short", shortAddr, 0, true) ||
      shortAddr > 0xFFFFu) {
    sendError(request, 400, "invalid short");
    return;
  }
  if (zigbeeFindDeviceByShort((uint16_t)shortAddr) < 0) {
    sendError(request, 404, "device not found");
    return;
  }
  if (!zigbeeReady()) {
    sendError(request, 409, "not ready");
    return;
  }
  if (!zigbeeRemove((uint16_t)shortAddr)) {
    sendError(request, 409, "busy");
    return;
  }
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

static bool parseHexBytes(const char* text, uint8_t* out, uint8_t maxLen,
                          uint8_t& outLen) {
  outLen = 0;
  if (!text || !*text) return true;
  const size_t len = strlen(text);
  if (len % 2 != 0 || len / 2 > maxLen) return false;
  for (size_t i = 0; i < len; i += 2) {
    int hi = -1;
    int lo = -1;
    const char a = text[i];
    const char b = text[i + 1];
    if (a >= '0' && a <= '9') hi = a - '0';
    else if (a >= 'a' && a <= 'f') hi = a - 'a' + 10;
    else if (a >= 'A' && a <= 'F') hi = a - 'A' + 10;
    if (b >= '0' && b <= '9') lo = b - '0';
    else if (b >= 'a' && b <= 'f') lo = b - 'a' + 10;
    else if (b >= 'A' && b <= 'F') lo = b - 'A' + 10;
    if (hi < 0 || lo < 0) return false;
    out[outLen++] = (uint8_t)((hi << 4) | lo);
  }
  return true;
}

static void onZigbeeProfiles(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  AsyncResponseStream* response = request->beginResponseStream(RES_TYPE_JSON);
  response->print("{\"state\":true,\"profiles\":[");
  bool first = true;
  const uint8_t count = zigbeeProfileCount();
  for (uint8_t i = 0; i < count; i++) {
    const ZigbeeProfileEntry* entry = zigbeeProfileAt(i);
    if (!entry) continue;
    if (!first) response->print(',');
    first = false;
    response->print("{\"manufacturer\":");
    printJsonString(*response, entry->manufacturer);
    response->print(",\"model\":");
    printJsonString(*response, entry->model);
    response->printf(",\"size\":%u,\"version\":%u}",
                     (unsigned)entry->size, (unsigned)entry->version);
  }
  response->print("]}");
  sendNoCache(response);
  request->send(response);
}

static void onZigbeeProfileBody(AsyncWebServerRequest* request, uint8_t* data,
                                size_t len, size_t index, size_t total) {
  if (zigbeeBridgeMode()) return;
  if (index == 0) {
    if (g_profileUploadBusy) {
      request->_tempObject = (void*)1;
      return;
    }
    g_profileUploadBusy = true;
    const uint32_t seq = ++g_profileUploadSeq;
    g_profileUploadLen = 0;
    g_profileUploadError = false;
    if (g_profileUpload) {
      free(g_profileUpload);
      g_profileUpload = nullptr;
    }
    g_profileUpload = (uint8_t*)malloc(ZIGBEE_PROFILE_TOTAL_SIZE);
    if (!g_profileUpload) {
      g_profileUploadError = true;
    } else if (total > ZIGBEE_PROFILE_TOTAL_SIZE) {
      g_profileUploadError = true;
    }
    request->onDisconnect([seq]() {
      if (seq == g_profileUploadSeq && g_profileUploadBusy) {
        releaseProfileUpload();
      }
    });
  }
  if (request->_tempObject == (void*)1) return;
  if (g_profileUploadError || !g_profileUpload) return;
  if (index > ZIGBEE_PROFILE_TOTAL_SIZE ||
      len > ZIGBEE_PROFILE_TOTAL_SIZE - index) {
    g_profileUploadError = true;
    return;
  }
  if (len > 0 && data) memcpy(g_profileUpload + index, data, len);
  const size_t end = index + len;
  if (end > g_profileUploadLen) g_profileUploadLen = end;
}

static void onZigbeeProfilePost(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  if (request->_tempObject == (void*)1) {
    sendError(request, 409, "busy");
    return;
  }
  struct UploadGuard {
    ~UploadGuard() { releaseProfileUpload(); }
  } guard;

  if (request->hasHeader("Content-Type")) {
    const String ct = request->header("Content-Type");
    if (ct.indexOf("json") >= 0 || ct.startsWith("text/")) {
      sendError(request, 400, "binary body required");
      return;
    }
  }
  if (g_profileUploadError) {
    sendError(request, 400, "invalid profile size");
    return;
  }
  if (!g_profileUpload ||
      g_profileUploadLen != ZIGBEE_PROFILE_TOTAL_SIZE ||
      !zigbeeProfileValidate(g_profileUpload, g_profileUploadLen)) {
    sendError(request, 400, "invalid profile");
    return;
  }
  const TProfileSaveResult result =
      zigbeeProfileSave(g_profileUpload, g_profileUploadLen);
  if (result == TProfileSaveResult::Ok) {
    zigbeeReapplyProfiles();
    request->send(200, RES_TYPE_JSON, "{\"state\":true}");
  } else if (result == TProfileSaveResult::Invalid) {
    sendError(request, 400, "invalid profile");
  } else if (result == TProfileSaveResult::Full) {
    sendError(request, 409, "profile limit");
  } else {
    sendError(request, 409, "storage error");
  }
}

static void onZigbeeProfileRemove(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  if (request->method() != HTTP_POST && request->method() != HTTP_DELETE) {
    sendError(request, 405, "method not allowed");
    return;
  }
  if (!request->hasParam("manufacturer") || !request->hasParam("model")) {
    sendError(request, 400, "manufacturer and model required");
    return;
  }
  const String manufacturer = request->getParam("manufacturer")->value();
  const String model = request->getParam("model")->value();
  const TProfileRemoveResult result =
      zigbeeProfileRemove(manufacturer.c_str(), model.c_str());
  if (result == TProfileRemoveResult::Ok) {
    zigbeeReapplyProfiles();
    request->send(200, RES_TYPE_JSON, "{\"state\":true}");
  } else if (result == TProfileRemoveResult::NotFound) {
    sendError(request, 404, "profile not found");
  } else {
    sendError(request, 500, "storage error");
  }
}

static void onZigbeeRaw(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  AsyncResponseStream* response = request->beginResponseStream(RES_TYPE_JSON);
  response->print("{\"state\":true,\"frames\":[");
  const uint8_t count = zigbeeRawCount();
  bool first = true;
  for (uint8_t i = 0; i < count; i++) {
    ZigbeeRawFrame frame;
    if (!zigbeeRawAt(i, frame)) continue;
    if (!first) response->print(',');
    first = false;
    char payloadHex[ZIGBEE_RAW_PAYLOAD * 2 + 1];
    bytesToHex(frame.payload, frame.payloadLen, payloadHex, sizeof(payloadHex));
    response->printf(
        "{\"short\":%u,\"srcEndpoint\":%u,\"dstEndpoint\":%u,"
        "\"cluster\":%u,\"frameControl\":%u,\"manufacturerCode\":%u,"
        "\"manufacturerSpecific\":%s,\"tsn\":%u,\"command\":%u,"
        "\"payload\":\"%s\",\"payloadLen\":%u,\"time\":%lu}",
        (unsigned)frame.shortAddr, (unsigned)frame.srcEndpoint,
        (unsigned)frame.dstEndpoint, (unsigned)frame.cluster,
        (unsigned)frame.frameControl, (unsigned)frame.manufacturerCode,
        (frame.frameControl & ZCL_FC_MANUFACTURER) ? "true" : "false",
        (unsigned)frame.tsn, (unsigned)frame.command, payloadHex,
        (unsigned)frame.payloadLen, (unsigned long)frame.time);
  }
  response->print("]}");
  sendNoCache(response);
  request->send(response);
}

static void onZigbeeRawClear(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  zigbeeRawClear();
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

static void onZigbeeActions(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  AsyncResponseStream* response = request->beginResponseStream(RES_TYPE_JSON);
  response->print("{\"state\":true,\"actions\":[");
  const uint8_t count = zigbeeActionCount();
  bool first = true;
  for (uint8_t i = 0; i < count; i++) {
    ZigbeeActionEvent action;
    if (!zigbeeActionAt(i, action)) continue;
    if (!first) response->print(',');
    first = false;
    response->printf("{\"short\":%u,\"actionId\":%u,\"value\":%u,\"time\":%lu,\"name\":",
                     (unsigned)action.shortAddr, (unsigned)action.actionId,
                     (unsigned)action.value, (unsigned long)action.time);
    printJsonString(*response, action.name);
    response->print('}');
  }
  response->print("]}");
  sendNoCache(response);
  request->send(response);
}

static void onZigbeeRawCmd(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  uint32_t shortAddr = 0;
  uint32_t endpoint = 1;
  uint32_t cluster = 0;
  uint32_t command = 0;
  uint32_t manufacturer = 0;
  uint32_t frame = 0;
  if (!readUintParam(request, "short", shortAddr, 0, true) ||
      shortAddr > 0xFFFFu ||
      !readUintParam(request, "endpoint", endpoint, 1, false) ||
      endpoint == 0 || endpoint > 255u ||
      !readUintParam(request, "cluster", cluster, 0, true) ||
      cluster > 0xFFFFu ||
      !readUintParam(request, "command", command, 0, true) ||
      command > 255u ||
      !readUintParam(request, "manufacturer", manufacturer, 0, false) ||
      manufacturer > 0xFFFFu ||
      !readUintParam(request, "frame", frame, 0, false) || frame > 1) {
    sendError(request, 400, "invalid parameters");
    return;
  }
  uint8_t payload[ZIGBEE_RAWCMD_MAX_PAYLOAD];
  uint8_t payloadLen = 0;
  if (request->hasParam("payload")) {
    const String text = request->getParam("payload")->value();
    if (!parseHexBytes(text.c_str(), payload, sizeof(payload), payloadLen)) {
      sendError(request, 400, "invalid payload");
      return;
    }
  }
  if (!zigbeeReady()) {
    sendError(request, 409, "not ready");
    return;
  }
  if (!zigbeeRawCommand((uint16_t)shortAddr, (uint8_t)endpoint,
                        (uint16_t)cluster, (uint8_t)command, payload,
                        payloadLen, (uint16_t)manufacturer, frame == 1)) {
    sendError(request, 409, "busy");
    return;
  }
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

static void onZigbeeName(AsyncWebServerRequest* request) {
  if (rejectBridgeMode(request)) return;
  uint32_t shortAddr = 0;
  if (!readUintParam(request, "short", shortAddr, 0, true) ||
      shortAddr > 0xFFFFu) {
    sendError(request, 400, "invalid short");
    return;
  }
  if (!request->hasParam("name")) {
    sendError(request, 400, "name required");
    return;
  }
  if (zigbeeFindDeviceByShort((uint16_t)shortAddr) < 0) {
    sendError(request, 404, "device not found");
    return;
  }
  const String name = request->getParam("name")->value();
  if (!zigbeeSetName((uint16_t)shortAddr, name.c_str())) {
    sendError(request, 409, "failed");
    return;
  }
  request->send(200, RES_TYPE_JSON, "{\"state\":true}");
}

}  // namespace

void setupZigbeeApi(AsyncWebServer& server) {
  server.on("/api/zigbee/config", HTTP_GET, onZigbeeConfigGet);
  server.on("/api/zigbee/config", HTTP_POST, onZigbeeConfigPost);
  server.on("/api/zigbee/devices", HTTP_GET, onZigbeeDevices);
  server.on("/api/zigbee/device", HTTP_GET, onZigbeeDevice);
  server.on("/api/zigbee/permit", HTTP_POST, onZigbeePermit);
  server.on("/api/zigbee/reset", HTTP_POST, onZigbeeReset);
  server.on("/api/zigbee/cmd", HTTP_POST, onZigbeeCmd);
  server.on("/api/zigbee/read", HTTP_POST, onZigbeeRead);
  server.on("/api/zigbee/remove", HTTP_POST, onZigbeeRemove);
  server.on("/api/zigbee/name", HTTP_POST, onZigbeeName);
  server.on("/api/zigbee/profiles", HTTP_GET, onZigbeeProfiles);
  server.on("/api/zigbee/profile/remove", HTTP_ANY, onZigbeeProfileRemove);
  server.on("/api/zigbee/profile", HTTP_POST, onZigbeeProfilePost, nullptr,
            onZigbeeProfileBody);
  server.on("/api/zigbee/raw/clear", HTTP_POST, onZigbeeRawClear);
  server.on("/api/zigbee/rawcmd", HTTP_POST, onZigbeeRawCmd);
  server.on("/api/zigbee/raw", HTTP_GET, onZigbeeRaw);
  server.on("/api/zigbee/actions", HTTP_GET, onZigbeeActions);
  // ESPAsyncWebServer matches URI as prefix, so the base route must come last.
  server.on("/api/zigbee", HTTP_GET, onZigbeeStatus);
}
