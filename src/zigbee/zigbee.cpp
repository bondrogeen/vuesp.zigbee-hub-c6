#include "./zigbee.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <esp_zigbee_core.h>
#include <esp_coexist.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "./profile_codec.h"
#include "./zigbee_bridge_config.h"
#include "./zigbee_profiles.h"
#include "./zigbee_zcl.h"
#include "./znp_frame.h"
#include "../const/features.h"
#include "../utils/log.h"
#if VUESP_SCRIPT
#include "../runner/bytecode/BytecodeService.h"
#endif

// Z-Stack AF_DATA_REQUEST transmit options and radius. Zigbee2MQTT sends with
// options=0x00 and radius=0x1E so the stack discovers routes for sleepy devices.
static const uint8_t kAfOptions = 0x00;
static const uint8_t kAfRadius = 0x1E;

static const char* kStorePath = "/zigbee.txt";
static const char* kStoreTmpPath = "/zigbee.tmp";

static const uint32_t kInitRetryMs = 5000;
static const uint32_t kResetDelayMs = 400;
static const uint32_t kResetTimeoutMs = 6000;
static const uint32_t kPostResetDelayMs = 500;
static const uint32_t kBdbStartTimeoutMs = 8000;
static const uint32_t kWaitCoordinatorMs = 4000;
static const uint32_t kStartupTimeoutMs = 5000;
static const uint32_t kWaitCoordinator2Ms = 15000;
static const uint32_t kPollIntervalMs = 60000;
static const uint32_t kChannelMask = 0x07FFF800UL;
static const uint32_t kStoreSaveDelayMs = 750;

#define ZIGBEE_JOB_QUEUE 64
#define ZIGBEE_PROFILE_QUEUE_LIMIT 48

#define ZIGBEE_PENDING_NONE 0
#define ZIGBEE_PENDING_INIT 1
#define ZIGBEE_PENDING_JOB 2

enum class JobType : uint8_t {
  ActiveEp = 1,
  SimpleDesc,
  ReadAttr,
  OnOff,
  Level,
  ZoneEnrollResp,
  PermitJoin,
  MgmtLeave,
  IeeeAddr,
  MgmtLqi,
  Bind,
  ConfigReport,
  RawCmd,
  RouteDisc,
  NodeDesc,
  SecDeviceRemove,
  ExtSecApsRemove,
};

enum class InitStep : uint8_t {
  ResetDelay = 0,
  WaitReset,
  PostResetDelay,
  Ping,
  Version,
  AfRegister,
  AfDelete,
  BdbSetChannel,
  BdbStart,
  WaitCoordinator,
  StartupFromApp,
  WaitCoordinator2,
  Done,
  NvLengthNib,
  NvDeleteNib,
  WipeNvLength,
  WipeNvDelete,
  ExtWipeNvLength,
  ExtWipeNvDelete,
  NvWriteResetOption,
  NvClearResetOption,
};

struct ZigbeeJob {
  uint8_t type;
  uint8_t endpoint;
  uint8_t count;
  uint8_t arg;
  uint8_t zoneId;
  uint16_t shortAddr;
  uint16_t cluster;
  uint16_t extra;
  uint16_t attrs[4];
  uint8_t ieee[8];
  uint16_t attr;
  uint16_t manufacturerCode;
  uint16_t minInterval;
  uint16_t maxInterval;
  uint16_t reportable;
  uint8_t attrType;
  uint8_t flags;
  uint8_t frameControl;
  uint8_t payloadLen;
  uint8_t payload[ZIGBEE_RAWCMD_MAX_PAYLOAD];
};

struct ClusterReadSpec {
  uint16_t cluster;
  uint8_t count;
  uint16_t attrs[4];
};

static const ClusterReadSpec kReadSpecs[] = {
    {ZCL_CLUSTER_BASIC, 2, {0x0004, 0x0005}},
    {ZCL_CLUSTER_POWER, 2, {0x0020, 0x0021}},
    {ZCL_CLUSTER_ON_OFF, 1, {0x0000}},
    {ZCL_CLUSTER_LEVEL, 1, {0x0000}},
    {ZCL_CLUSTER_ANALOG_INPUT, 1, {0x0055}},
    {ZCL_CLUSTER_ILLUMINANCE, 1, {0x0000}},
    {ZCL_CLUSTER_TEMPERATURE, 1, {0x0000}},
    {ZCL_CLUSTER_PRESSURE, 1, {0x0000}},
    {ZCL_CLUSTER_HUMIDITY, 1, {0x0000}},
    {ZCL_CLUSTER_OCCUPANCY, 1, {0x0000}},
    {ZCL_CLUSTER_IAS_ZONE, 3, {0x0000, 0x0001, 0x0002}},
    {ZCL_CLUSTER_METERING, 1, {0x0000}},
    {ZCL_CLUSTER_ELECTRICAL, 3, {0x050B, 0x0508, 0x0505}},
};

static const uint16_t kInputClusters[] = {
    ZCL_CLUSTER_BASIC,       ZCL_CLUSTER_POWER,   0x0003,
    ZCL_CLUSTER_ON_OFF,      ZCL_CLUSTER_LEVEL,   ZCL_CLUSTER_ANALOG_INPUT,
    ZCL_CLUSTER_ILLUMINANCE, ZCL_CLUSTER_TEMPERATURE, ZCL_CLUSTER_PRESSURE,
    ZCL_CLUSTER_HUMIDITY,    ZCL_CLUSTER_OCCUPANCY, ZCL_CLUSTER_IAS_ZONE,
    ZCL_CLUSTER_METERING,    ZCL_CLUSTER_ELECTRICAL,
};
static const uint16_t kOutputClusters[] = {ZCL_CLUSTER_ON_OFF, ZCL_CLUSTER_LEVEL};

static ZigbeeModeConfig g_modeConfig = {0, ZIGBEE_MODE_NATIVE,
                                        ZIGBEE_BRIDGE_DEFAULT_PORT};
static uint8_t g_activeMode = ZIGBEE_MODE_NATIVE;
static uint16_t g_activePort = ZIGBEE_BRIDGE_DEFAULT_PORT;
static bool g_restartRequired = false;

static ZigbeeDevice* g_devices = nullptr;
static bool g_devicesDirty = false;
static uint32_t g_lastDevicesSave = 0;
static portMUX_TYPE g_storeMux = portMUX_INITIALIZER_UNLOCKED;

static ZigbeeJob g_jobs[ZIGBEE_JOB_QUEUE];
static volatile uint8_t g_jobHead = 0;
static volatile uint8_t g_jobTail = 0;
static portMUX_TYPE g_jobMux = portMUX_INITIALIZER_UNLOCKED;

static ZigbeeRawFrame g_rawFrames[ZIGBEE_RAW_FRAMES];
static uint8_t g_rawHead = 0;
static uint8_t g_rawCount = 0;
static ZigbeeActionEvent g_actions[ZIGBEE_LAST_ACTIONS];
static uint8_t g_actionHead = 0;
static uint8_t g_actionCount = 0;

static uint8_t g_state = ZIGBEE_STATE_INIT;
static uint8_t g_zdoState = 0;
static char g_version[16] = "";
static volatile uint32_t g_permitUntilMs = 0;
static uint32_t g_moduleErrors = 0;
static uint8_t g_lastError = ZIGBEE_ERR_NONE;
static uint32_t g_nowMs = 0;

static InitStep g_step = InitStep::ResetDelay;
static uint8_t g_pendingType = ZIGBEE_PENDING_NONE;
static bool g_sreqSent = false;
static uint32_t g_retryAt = 0;
static uint32_t g_stepRetryAt = 0;
static uint32_t g_stepDeadline = 0;
static uint8_t g_pingAttempts = 0;
static uint8_t g_versionAttempts = 0;
static uint8_t g_afRegisterAttempts = 0;
static bool g_resetSeen = false;
static uint8_t g_resetReason = 0;
static uint8_t g_resetAttempts = 0;
static uint8_t g_nvWriteAttempts = 0;
static uint8_t g_nvClearAttempts = 0;
static uint8_t g_nvNibAttempts = 0;
static uint16_t g_nibLen = 0;
static uint8_t g_znpProduct = 0;
static uint8_t g_nvWipePhase = 0;
static uint16_t g_nvWipeIndex = 0;
static uint16_t g_nvWipeId = 0;
static uint16_t g_nvWipeLen = 0;
static uint16_t g_nvWipeDeleted = 0;
static uint8_t g_nvWipeAttempts = 0;
static uint8_t g_extItemIdx = 0;
static uint16_t g_extSubId = 0;
static uint16_t g_extItemRemoved = 0;
static uint8_t g_extWipeAttempts = 0;
static volatile bool g_resetPending = false;
static bool g_clearStartupOption = false;
static bool g_commissioningSeen = false;
static uint8_t g_commissioningStatus = 0xFF;
static ZigbeeJob g_activeJob;
static uint8_t g_tsn = 0;
static uint32_t g_lastPoll = 0;
static uint8_t g_pollCursor = 0;
static uint8_t g_lqiPagesRequested = 0;
static uint32_t g_lastProfileRetry = 0;
static uint8_t g_profileRetryCursor = 0;

struct ZigbeeProbe {
  uint8_t active;
  uint8_t attempts;
  uint16_t shortAddr;
  uint32_t nextAt;
};
static ZigbeeProbe g_probe = {};

static bool pushJob(const ZigbeeJob& job);
static void markReady();
static void failInit(uint8_t error);
static void enqueueActiveEp(uint16_t shortAddr);
static void enqueueBasicReads(uint16_t shortAddr);
static void enqueueIeeeAddr(uint16_t shortAddr);
static void enqueueMgmtLqi(uint8_t startIndex);
static void enqueueReadsForEndpoint(ZigbeeDevice& dev, const ZigbeeEndpoint& ep,
                                    uint8_t queueLimit);
static void handleAfIncoming(const uint8_t* p, uint8_t len, uint32_t now);
static void markDevicesDirty();
static void loadDevices();
static void saveDevices();
static void applyProfileToDevice(ZigbeeDevice& dev);
static void maybeScheduleProfileJobs(ZigbeeDevice& dev);
static int findAttrIndex(const ZigbeeDevice& dev, uint16_t cluster, uint16_t attr);

// Native ESP32-C6 Zigbee coordinator transport helpers.
#define NATIVE_EVENT_QUEUE 24
#define NATIVE_EVENT_DATA 128
#define NATIVE_TX_SLOTS 8
#define NATIVE_TX_DATA 128
#define NATIVE_AF_RADIUS 0x1E

enum NativeEventType : uint8_t {
  NE_ANNOUNCE = 1,
  NE_LEAVE,
  NE_PERMIT,
  NE_READY,
  NE_ACTIVE_EP,
  NE_SIMPLE_DESC,
  NE_IEEE,
  NE_LQI,
  NE_AF,
  NE_LEAVE_DONE,
};

struct NativeEvent {
  uint8_t type;
  uint8_t status;
  uint8_t arg;
  uint8_t len;
  uint16_t shortAddr;
  uint16_t cluster;
  uint8_t data[NATIVE_EVENT_DATA];
};

static NativeEvent g_nativeEvents[NATIVE_EVENT_QUEUE];
static volatile uint8_t g_nativeHead = 0;
static volatile uint8_t g_nativeTail = 0;
static portMUX_TYPE g_nativeEventMux = portMUX_INITIALIZER_UNLOCKED;

static volatile uint32_t g_nativeTx = 0;
static volatile uint32_t g_nativeRx = 0;
static volatile uint32_t g_nativeErrors = 0;

static uint8_t g_afTxBuffers[NATIVE_TX_SLOTS][NATIVE_TX_DATA];
static uint8_t g_afTxIndex = 0;

static bool pushNativeEvent(const NativeEvent& ev) {
  bool ok = false;
  portENTER_CRITICAL(&g_nativeEventMux);
  const uint8_t next = (uint8_t)((g_nativeHead + 1) % NATIVE_EVENT_QUEUE);
  if (next != g_nativeTail) {
    g_nativeEvents[g_nativeHead] = ev;
    g_nativeHead = next;
    ok = true;
  }
  portEXIT_CRITICAL(&g_nativeEventMux);
  return ok;
}

static bool popNativeEvent(NativeEvent& ev) {
  bool ok = false;
  portENTER_CRITICAL(&g_nativeEventMux);
  if (g_nativeHead != g_nativeTail) {
    ev = g_nativeEvents[g_nativeTail];
    g_nativeTail = (uint8_t)((g_nativeTail + 1) % NATIVE_EVENT_QUEUE);
    ok = true;
  }
  portEXIT_CRITICAL(&g_nativeEventMux);
  return ok;
}

static bool nativeStackLock() {
  return esp_zb_lock_acquire(pdMS_TO_TICKS(1000));
}

static void nativeStackUnlock() { esp_zb_lock_release(); }

static bool sendAfDataReq(uint16_t shortAddr, uint8_t endpoint,
                          uint16_t cluster, uint8_t tsn, const uint8_t* zcl,
                          uint8_t zclLen) {
  (void)tsn;
  if (!zcl || zclLen == 0 || zclLen > NATIVE_TX_DATA) return false;
  uint8_t* buffer = g_afTxBuffers[g_afTxIndex];
  g_afTxIndex = (uint8_t)((g_afTxIndex + 1) % NATIVE_TX_SLOTS);
  memcpy(buffer, zcl, zclLen);
  esp_zb_apsde_data_req_t req;
  memset(&req, 0, sizeof(req));
  req.dst_addr_mode = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT;
  req.dst_addr.addr_short = shortAddr;
  req.dst_endpoint = endpoint;
  req.profile_id = ZIGBEE_PROFILE_HA;
  req.cluster_id = cluster;
  req.src_endpoint = ZIGBEE_ENDPOINT;
  req.asdu_length = zclLen;
  req.asdu = buffer;
  req.tx_options = ESP_ZB_APSDE_TX_OPT_SECURITY_ENABLED;
  req.radius = NATIVE_AF_RADIUS;
  if (!nativeStackLock()) {
    g_nativeErrors++;
    return false;
  }
  const esp_err_t err = esp_zb_aps_data_request(&req);
  nativeStackUnlock();
  if (err != ESP_OK) {
    g_nativeErrors++;
    VUESP_LOG(2, "[zigbee] aps send failed: %d\n", (int)err);
    return false;
  }
  g_nativeTx++;
  return true;
}

static bool ieeeIsZero(const uint8_t* ieee) {
  if (!ieee) return true;
  for (uint8_t i = 0; i < 8; i++) {
    if (ieee[i] != 0) return false;
  }
  return true;
}

static void copyText(char* dst, size_t capacity, const uint8_t* src, size_t len) {
  if (!dst || capacity == 0) return;
  if (!src) len = 0;
  if (len >= capacity) len = capacity - 1;
  if (len > 0) memcpy(dst, src, len);
  dst[len] = '\0';
}

static void copyTextCString(char* dst, size_t capacity, const char* src) {
  if (!dst || capacity == 0) return;
  if (!src) src = "";
  const size_t len = strlen(src);
  copyText(dst, capacity, (const uint8_t*)src, len);
}

static void pushRawFrame(uint16_t shortAddr, uint8_t srcEndpoint,
                         uint8_t dstEndpoint, uint16_t cluster,
                         const ZclHeader& header, const uint8_t* payload,
                         size_t payloadLen, uint32_t now) {
  ZigbeeRawFrame& frame = g_rawFrames[g_rawHead];
  memset(&frame, 0, sizeof(frame));
  frame.shortAddr = shortAddr;
  frame.srcEndpoint = srcEndpoint;
  frame.dstEndpoint = dstEndpoint;
  frame.cluster = cluster;
  frame.frameControl = header.frameControl;
  frame.manufacturerCode = header.manufacturer;
  frame.tsn = header.tsn;
  frame.command = header.command;
  const size_t copyLen =
      payloadLen > ZIGBEE_RAW_PAYLOAD ? ZIGBEE_RAW_PAYLOAD : payloadLen;
  frame.payloadLen = (uint8_t)copyLen;
  if (copyLen > 0 && payload) memcpy(frame.payload, payload, copyLen);
  frame.time = now;
  g_rawHead = (uint8_t)((g_rawHead + 1) % ZIGBEE_RAW_FRAMES);
  if (g_rawCount < ZIGBEE_RAW_FRAMES) g_rawCount++;
}

static void pushActionEvent(uint16_t shortAddr, const ZigbeeActionDef& action,
                            uint8_t value, uint32_t now) {
  ZigbeeActionEvent& event = g_actions[g_actionHead];
  memset(&event, 0, sizeof(event));
  event.shortAddr = shortAddr;
  event.actionId = action.actionId;
  event.value = value;
  event.time = now;
  copyTextCString(event.name, sizeof(event.name), action.name);
  g_actionHead = (uint8_t)((g_actionHead + 1) % ZIGBEE_LAST_ACTIONS);
  if (g_actionCount < ZIGBEE_LAST_ACTIONS) g_actionCount++;
}

static void emitGestureAction(ZigbeeDevice& dev, const ZigbeeProfile& profile,
                              uint8_t actionId, uint8_t value, uint32_t now) {
  if (actionId == 0) return;
  const ZigbeeActionDef* action = zigbeeProfileActionById(profile, actionId);
  ZigbeeActionDef eventAction;
  memset(&eventAction, 0, sizeof(eventAction));
  eventAction.actionId = actionId;
  if (action && action->name[0] != '\0') {
    copyTextCString(eventAction.name, sizeof(eventAction.name), action->name);
  } else {
    copyTextCString(eventAction.name, sizeof(eventAction.name), "action");
  }
  VUESP_LOG(2, "[zigbee] action %04X %s id=%u\n", (unsigned)dev.shortAddr,
            eventAction.name, (unsigned)actionId);
  pushActionEvent(dev.shortAddr, eventAction, value, now);
#if VUESP_SCRIPT
  bytecodeService.vm().emitEvent("zigbee_action", 3, (int32_t)dev.shortAddr,
                                 (int32_t)actionId, (int32_t)value);
#endif
}

static void handleGestureItem(ZigbeeDevice& dev, const ZigbeeProfile& profile,
                              const ZigbeeGestureDef& gesture, uint8_t index,
                              const ZclAttrItem& item, uint32_t now) {
  if (index >= ZIGBEE_PROFILE_MAX_GESTURES) return;
  if (item.status != 0 || !item.value || item.valueLen == 0) return;
  ZclValue parsed;
  size_t consumed = 0;
  if (!zclDecodeValue(item.value, item.valueLen, item.type, parsed,
                      consumed)) {
    return;
  }
  uint64_t raw = 0;
  if (parsed.kind == ZclValueKind::Bool ||
      parsed.kind == ZclValueKind::Unsigned) {
    raw = parsed.uintValue;
  } else if (parsed.kind == ZclValueKind::Signed) {
    raw = (uint64_t)parsed.intValue;
  } else {
    return;
  }

  ZigbeeGestureState& state = dev.gestures[index];
  if (gesture.kind == ZIGBEEGESTURE_PRESS_RELEASE) {
    if (raw == gesture.pressValue) {
      state.downAt = now;
      state.down = 1;
      state.hold = 0;
    } else if (raw == gesture.releaseValue) {
      if (state.hold) {
        emitGestureAction(dev, profile, gesture.releaseActionId, 0, now);
      } else if (state.down) {
        emitGestureAction(dev, profile, gesture.singleActionId, 1, now);
      }
      state.down = 0;
      state.hold = 0;
    }
  } else if (gesture.kind == ZIGBEEGESTURE_CLICK_COUNT) {
    const uint8_t clicks = raw > 255 ? 255 : (uint8_t)raw;
    uint8_t actionId = gesture.manyActionId;
    switch (clicks) {
      case 1:
        actionId = gesture.singleActionId;
        break;
      case 2:
        actionId = gesture.doubleActionId;
        break;
      case 3:
        actionId = gesture.tripleActionId;
        break;
      case 4:
        actionId = gesture.quadrupleActionId;
        break;
      default:
        break;
    }
    emitGestureAction(dev, profile, actionId, clicks, now);
  }
}

static char hexDigit(uint8_t value) {
  return (char)(value < 10 ? ('0' + value) : ('A' + (value - 10)));
}

static int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

#if VUESP_SCRIPT
static bool zigbeeValueToUint(const Value& value, uint32_t& out) {
  if (value.type == VAL_UINT) {
    out = value.uintVal;
    return true;
  }
  if (value.type == VAL_INT) {
    if (value.intVal < 0) return false;
    out = (uint32_t)value.intVal;
    return true;
  }
  if (value.type == VAL_FLOAT) {
    if (!isfinite(value.floatVal) || value.floatVal < 0.0f) return false;
    out = (uint32_t)value.floatVal;
    return true;
  }
  return false;
}

static bool zigbeeValueToNumber(const Value& value, double& out) {
  if (value.type == VAL_UINT) {
    out = (double)value.uintVal;
    return true;
  }
  if (value.type == VAL_INT) {
    out = (double)value.intVal;
    return true;
  }
  if (value.type == VAL_FLOAT) {
    if (!isfinite(value.floatVal)) return false;
    out = (double)value.floatVal;
    return true;
  }
  return false;
}

static bool zigbeeParamString(const Value& value, char* out, size_t capacity) {
  if (!out || capacity == 0 || value.type != VAL_STRING) return false;
  size_t len = value.stringVal.len;
  if (len >= capacity) len = capacity - 1;
  if (len > 0) {
    if (!value.stringVal.data) return false;
    memcpy(out, value.stringVal.data, len);
  }
  out[len] = '\0';
  return true;
}

struct ZigbeeScriptAttr {
  uint16_t cluster;
  uint16_t attr;
  uint8_t endpoint;
  bool hasDef;
  ZigbeeAttrDef def;
};

static bool resolveZigbeeScriptAttr(const ZigbeeDevice& dev, const char* name,
                                    ZigbeeScriptAttr& out) {
  memset(&out, 0, sizeof(out));
  if (!name || *name == '\0') return false;
  if (dev.profileApplied) {
    ZigbeeProfile profile;
    if (zigbeeProfileLoadFor(dev.manufacturer, dev.model, profile)) {
      const ZigbeeAttrDef* def = zigbeeProfileFindAttrByName(profile, name);
      if (def) {
        out.cluster = def->cluster;
        out.attr = def->attr;
        out.endpoint = def->endpoint;
        out.hasDef = true;
        out.def = *def;
        return true;
      }
    }
  }
  uint16_t cluster = 0;
  uint16_t attr = 0;
  if (!zclResolveAttrName(name, cluster, attr)) return false;
  out.cluster = cluster;
  out.attr = attr;
  out.endpoint = 0;
  out.hasDef = false;
  return true;
}

static uint8_t findDeviceClusterEndpoint(const ZigbeeDevice& dev,
                                         uint16_t cluster) {
  for (uint8_t i = 0; i < dev.endpointCount && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    const ZigbeeEndpoint& ep = dev.endpoints[i];
    if (ep.endpoint == 0) continue;
    for (uint8_t c = 0; c < ep.inCount && c < ZIGBEE_MAX_IN_CLUSTERS; c++) {
      if (ep.inClusters[c] == cluster) return ep.endpoint;
    }
  }
  for (uint8_t i = 0; i < dev.endpointCount && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    const ZigbeeEndpoint& ep = dev.endpoints[i];
    if (ep.endpoint == 0) continue;
    for (uint8_t c = 0; c < ep.outCount && c < ZIGBEE_MAX_OUT_CLUSTERS; c++) {
      if (ep.outClusters[c] == cluster) return ep.endpoint;
    }
  }
  return 0;
}

static bool zigbeePermitHandler(uint8_t paramCount, const Value* params,
                                Value& result, void*) {
  if (paramCount != 1 || !params) return false;
  result.type = VAL_INT;
  result.intVal = 0;
  uint32_t seconds = 0;
  if (!zigbeeValueToUint(params[0], seconds)) return true;
  if (seconds > 254u) return true;
  result.intVal = zigbeePermitJoin((uint8_t)seconds) ? 1 : 0;
  return true;
}

static bool zigbeeCmdHandler(uint8_t paramCount, const Value* params,
                             Value& result, void*) {
  if (paramCount < 2 || paramCount > 4 || !params) return false;
  result.type = VAL_INT;
  result.intVal = 0;
  uint32_t shortAddr = 0;
  uint32_t command = 0;
  if (!zigbeeValueToUint(params[0], shortAddr) ||
      !zigbeeValueToUint(params[1], command)) {
    return true;
  }
  if (shortAddr > 0xFFFFu || command > 11u) return true;
  double value = 0.0;
  if (paramCount >= 3 && !zigbeeValueToNumber(params[2], value)) return true;
  uint32_t endpointParam = 0;
  if (paramCount >= 4 &&
      (!zigbeeValueToUint(params[3], endpointParam) ||
       endpointParam > 255u)) {
    return true;
  }
  const int idx = zigbeeFindDeviceByShort((uint16_t)shortAddr);
  if (idx < 0) return true;
  const ZigbeeDevice* dev = zigbeeDeviceAt((uint8_t)idx);
  if (!dev) return true;
  if (!zigbeeReady()) return true;

  uint16_t cluster = 0;
  if (command <= 2) {
    cluster = ZCL_CLUSTER_ON_OFF;
  } else if (command == 3) {
    cluster = ZCL_CLUSTER_LEVEL;
  } else if (command == 4) {
    cluster = ZCL_CLUSTER_COLOR_CONTROL;
  } else if (command >= 5 && command <= 8) {
    cluster = ZCL_CLUSTER_WINDOW_COVERING;
  } else if (command == 9 || command == 10) {
    cluster = ZCL_CLUSTER_DOOR_LOCK;
  } else if (command == 11) {
    cluster = ZCL_CLUSTER_THERMOSTAT;
  }
  if (cluster == 0) return true;

  uint8_t endpoint = 0;
  if (endpointParam != 0) {
    endpoint = (uint8_t)endpointParam;
  } else {
    endpoint = findDeviceClusterEndpoint(*dev, cluster);
  }
  if (endpoint == 0) return true;

  const uint16_t short16 = (uint16_t)shortAddr;
  bool ok = false;
  if (command <= 2) {
    ok = zigbeeOnOff(short16, endpoint, (uint8_t)command);
  } else if (command == 3) {
    if (value < 0.0 || value > 254.0) return true;
    const long rounded = lround(value);
    if (rounded < 0 || rounded > 254) return true;
    ok = zigbeeLevel(short16, endpoint, (uint8_t)rounded, 10);
  } else if (command == 4) {
    if (value < 0.0 || value > 65535.0) return true;
    const long rounded = lround(value);
    if (rounded < 0 || rounded > 65535) return true;
    const uint16_t mireds = (uint16_t)rounded;
    uint8_t payload[4] = {
        (uint8_t)(mireds & 0xFF),
        (uint8_t)((mireds >> 8) & 0xFF),
        10,
        0,
    };
    ok = zigbeeRawCommand(short16, endpoint, cluster,
                          ZCL_COLOR_CMD_MOVE_TO_COLOR_TEMPERATURE, payload,
                          sizeof(payload), 0, true);
  } else if (command >= 5 && command <= 7) {
    const uint8_t cmd =
        command == 5
            ? ZCL_COVER_CMD_UP_OPEN
            : (command == 6 ? ZCL_COVER_CMD_DOWN_CLOSE : ZCL_COVER_CMD_STOP);
    ok = zigbeeRawCommand(short16, endpoint, cluster, cmd, nullptr, 0, 0, true);
  } else if (command == 8) {
    if (value < 0.0 || value > 100.0) return true;
    const long rounded = lround(value);
    if (rounded < 0 || rounded > 100) return true;
    uint8_t payload[1] = {(uint8_t)rounded};
    ok = zigbeeRawCommand(short16, endpoint, cluster,
                          ZCL_COVER_CMD_GO_TO_LIFT_PERCENTAGE, payload,
                          sizeof(payload), 0, true);
  } else if (command == 9 || command == 10) {
    const uint8_t cmd =
        command == 9 ? ZCL_LOCK_CMD_LOCK_DOOR : ZCL_LOCK_CMD_UNLOCK_DOOR;
    uint8_t payload[1] = {0x00};
    ok = zigbeeRawCommand(short16, endpoint, cluster, cmd, payload,
                          sizeof(payload), 0, true);
  } else if (command == 11) {
    if (!isfinite(value)) return true;
    const double scaled = value * 100.0;
    if (scaled < -32768.0 || scaled > 32767.0) return true;
    const long rounded = lround(scaled);
    if (rounded < -32768 || rounded > 32767) return true;
    const uint16_t raw = (uint16_t)(int16_t)rounded;
    uint8_t payload[5] = {
        (uint8_t)(ZCL_THERMOSTAT_ATTR_OCCUPIED_HEATING_SETPOINT & 0xFF),
        (uint8_t)((ZCL_THERMOSTAT_ATTR_OCCUPIED_HEATING_SETPOINT >> 8) & 0xFF),
        ZCL_TYPE_INT16,
        (uint8_t)(raw & 0xFF),
        (uint8_t)((raw >> 8) & 0xFF),
    };
    ok = zigbeeRawCommand(short16, endpoint, cluster, ZCL_CMD_WRITE_ATTRIBUTES,
                          payload, sizeof(payload), 0, false);
  }
  result.intVal = ok ? 1 : 0;
  return true;
}

static bool zigbeeReadHandler(uint8_t paramCount, const Value* params,
                              Value& result, void*) {
  if (paramCount != 2 || !params) return false;
  result.type = VAL_INT;
  result.intVal = 0;
  uint32_t shortAddr = 0;
  if (!zigbeeValueToUint(params[0], shortAddr) || shortAddr > 0xFFFFu) {
    return true;
  }
  if (params[1].type != VAL_STRING) return true;
  char name[32];
  if (!zigbeeParamString(params[1], name, sizeof(name))) return true;
  const int idx = zigbeeFindDeviceByShort((uint16_t)shortAddr);
  if (idx < 0) return true;
  const ZigbeeDevice* dev = zigbeeDeviceAt((uint8_t)idx);
  if (!dev) return true;
  ZigbeeScriptAttr resolved;
  if (!resolveZigbeeScriptAttr(*dev, name, resolved)) return true;
  uint8_t endpoint = resolved.endpoint;
  if (endpoint == 0) {
    endpoint = findDeviceClusterEndpoint(*dev, resolved.cluster);
  }
  if (endpoint == 0) return true;
  result.intVal = zigbeeReadAttr((uint16_t)shortAddr, endpoint,
                                 resolved.cluster, resolved.attr)
                      ? 1
                      : 0;
  return true;
}

static bool zigbeeValueHandler(uint8_t paramCount, const Value* params,
                               Value& result, void*) {
  result.type = VAL_FLOAT;
  result.floatVal = 0.0f;
  if (paramCount != 2 || !params) return true;
  uint32_t shortAddr = 0;
  if (!zigbeeValueToUint(params[0], shortAddr) || shortAddr > 0xFFFFu) {
    return true;
  }
  if (params[1].type != VAL_STRING) return true;
  char name[32];
  if (!zigbeeParamString(params[1], name, sizeof(name))) return true;
  const int idx = zigbeeFindDeviceByShort((uint16_t)shortAddr);
  if (idx < 0) return true;
  const ZigbeeDevice* dev = zigbeeDeviceAt((uint8_t)idx);
  if (!dev) return true;
  ZigbeeScriptAttr resolved;
  if (!resolveZigbeeScriptAttr(*dev, name, resolved)) return true;
  const int attrIdx = findAttrIndex(*dev, resolved.cluster, resolved.attr);
  if (attrIdx < 0) return true;
  const ZigbeeAttr& item = dev->attrs[attrIdx];
  if (!item.valid) return true;
  double number = 0.0;
  if (!zigbeeAttrNumber(resolved.cluster, resolved.attr, item,
                        resolved.hasDef ? &resolved.def : nullptr, number)) {
    return true;
  }
  result.floatVal = (float)number;
  return true;
}

static bool zigbeeRawHandler(uint8_t paramCount, const Value* params,
                             Value& result, void*) {
  if (paramCount < 4 || paramCount > 5 || !params) return false;
  result.type = VAL_INT;
  result.intVal = 0;
  uint32_t shortAddr = 0;
  uint32_t endpoint = 0;
  uint32_t cluster = 0;
  uint32_t command = 0;
  if (!zigbeeValueToUint(params[0], shortAddr) ||
      !zigbeeValueToUint(params[1], endpoint) ||
      !zigbeeValueToUint(params[2], cluster) ||
      !zigbeeValueToUint(params[3], command)) {
    return true;
  }
  if (shortAddr > 0xFFFFu || endpoint == 0 || endpoint > 255u ||
      cluster > 0xFFFFu || command > 0xFFu) {
    return true;
  }
  uint8_t payload[ZIGBEE_RAWCMD_MAX_PAYLOAD];
  uint8_t payloadLen = 0;
  if (paramCount >= 5) {
    if (params[4].type != VAL_STRING) return true;
    const char* data = params[4].stringVal.data;
    const uint8_t len = params[4].stringVal.len;
    if (len > 0 && !data) return true;
    uint8_t nibble = 0;
    bool hasNibble = false;
    for (uint8_t i = 0; i < len; i++) {
      const char c = data[i];
      if (c == ' ' || c == '\t') continue;
      const int v = hexValue(c);
      if (v < 0) return true;
      if (!hasNibble) {
        nibble = (uint8_t)v;
        hasNibble = true;
      } else {
        if (payloadLen >= ZIGBEE_RAWCMD_MAX_PAYLOAD) return true;
        payload[payloadLen++] = (uint8_t)((nibble << 4) | v);
        hasNibble = false;
      }
    }
    if (hasNibble) return true;
  }
  result.intVal = zigbeeRawCommand((uint16_t)shortAddr, (uint8_t)endpoint,
                                   (uint16_t)cluster, (uint8_t)command,
                                   payload, payloadLen, 0, true)
                      ? 1
                      : 0;
  return true;
}

static bool zigbeeCountHandler(uint8_t, const Value*, Value& result, void*) {
  result.type = VAL_UINT;
  result.uintVal = zigbeeDeviceCount();
  return true;
}

static void emitZigbeeAttrValue(const ZigbeeDevice& dev, uint16_t cluster,
                                uint16_t attr, int32_t value) {
  bytecodeService.vm().emitEvent("zigbee_attr", 4, (int32_t)dev.shortAddr,
                                 (int32_t)cluster, (int32_t)attr, value);
}

static void emitZigbeeAttr(const ZigbeeDevice& dev, uint16_t cluster,
                           uint16_t attr, const ZclValue& value) {
  int32_t out = 0;
  switch (value.kind) {
    case ZclValueKind::Bool:
      out = value.uintValue ? 1 : 0;
      break;
    case ZclValueKind::Unsigned:
      out = (int32_t)value.uintValue;
      break;
    case ZclValueKind::Signed:
      out = (int32_t)value.intValue;
      break;
    case ZclValueKind::Float: {
      // Float ZCL values are exposed in hundredths (same scale as the common
      // temperature and humidity attributes).
      double scaled = value.floatValue * 100.0;
      if (scaled > 2147483647.0) scaled = 2147483647.0;
      if (scaled < -2147483648.0) scaled = -2147483648.0;
      out = (int32_t)(scaled >= 0 ? scaled + 0.5 : scaled - 0.5);
      break;
    }
    default:
      return;
  }
  emitZigbeeAttrValue(dev, cluster, attr, out);
}

static void emitZigbeeJoin(const ZigbeeDevice& dev) {
  const uint8_t* ieee = dev.ieee;
  const uint32_t lo = (uint32_t)ieee[0] | ((uint32_t)ieee[1] << 8) |
                      ((uint32_t)ieee[2] << 16) | ((uint32_t)ieee[3] << 24);
  const uint32_t hi = (uint32_t)ieee[4] | ((uint32_t)ieee[5] << 8) |
                      ((uint32_t)ieee[6] << 16) | ((uint32_t)ieee[7] << 24);
  bytecodeService.vm().emitEvent("zigbee_join", 3, (int32_t)dev.shortAddr,
                                 (int32_t)lo, (int32_t)hi);
}

static void emitZigbeeLeave(uint16_t shortAddr) {
  bytecodeService.vm().emitEvent("zigbee_leave", 1, (int32_t)shortAddr);
}
#endif

void zigbeeFormatIeeeHex(const uint8_t ieee[8], char out[17]) {
  if (!out) return;
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t b = ieee[7 - i];
    out[i * 2] = hexDigit((uint8_t)(b >> 4));
    out[i * 2 + 1] = hexDigit((uint8_t)(b & 0x0F));
  }
  out[16] = '\0';
}

bool zigbeeParseIeeeHex(const char* text, uint8_t ieee[8]) {
  if (!text || !ieee) return false;
  uint8_t nibbles[16];
  uint8_t count = 0;
  while (*text && count < 16) {
    const char c = *text++;
    if (c == ':' || c == '-' || c == ' ' || c == '\t') continue;
    const int v = hexValue(c);
    if (v < 0) return false;
    nibbles[count++] = (uint8_t)v;
  }
  if (count != 16) return false;
  while (*text) {
    const char c = *text++;
    if (c == ':' || c == '-' || c == ' ' || c == '\t') continue;
    return false;
  }
  for (uint8_t i = 0; i < 8; i++) {
    const uint8_t value =
        (uint8_t)((nibbles[i * 2] << 4) | nibbles[i * 2 + 1]);
    ieee[7 - i] = value;
  }
  return true;
}

static int jobQueueSize() {
  portENTER_CRITICAL(&g_jobMux);
  uint8_t head = g_jobHead;
  uint8_t tail = g_jobTail;
  portEXIT_CRITICAL(&g_jobMux);
  if (head >= tail) return (int)(head - tail);
  return (int)(ZIGBEE_JOB_QUEUE - tail + head);
}

static bool pushJob(const ZigbeeJob& job) {
  bool ok = false;
  portENTER_CRITICAL(&g_jobMux);
  const uint8_t next = (uint8_t)((g_jobHead + 1) % ZIGBEE_JOB_QUEUE);
  if (next != g_jobTail) {
    g_jobs[g_jobHead] = job;
    g_jobHead = next;
    ok = true;
  }
  portEXIT_CRITICAL(&g_jobMux);
  return ok;
}

static bool popJob(ZigbeeJob& job) {
  bool ok = false;
  portENTER_CRITICAL(&g_jobMux);
  if (g_jobHead != g_jobTail) {
    job = g_jobs[g_jobTail];
    g_jobTail = (uint8_t)((g_jobTail + 1) % ZIGBEE_JOB_QUEUE);
    ok = true;
  }
  portEXIT_CRITICAL(&g_jobMux);
  return ok;
}

static int findDeviceByShortInternal(uint16_t shortAddr) {
  if (!g_devices) return -1;
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used && g_devices[i].shortAddr == shortAddr) return (int)i;
  }
  return -1;
}

static int findDeviceByIeeeInternal(const uint8_t* ieee) {
  if (!ieee || ieeeIsZero(ieee) || !g_devices) return -1;
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used && memcmp(g_devices[i].ieee, ieee, 8) == 0) {
      return (int)i;
    }
  }
  return -1;
}

static void resetDevice(ZigbeeDevice& dev) {
  memset(&dev, 0, sizeof(dev));
  dev.used = 1;
}

static void markDevicesDirty() {
  portENTER_CRITICAL(&g_storeMux);
  g_devicesDirty = true;
  portEXIT_CRITICAL(&g_storeMux);
}

static bool setDeviceName(ZigbeeDevice& dev, const char* name) {
  char clean[ZIGBEE_NAME_LEN];
  clean[0] = '\0';
  copyTextCString(clean, sizeof(clean), name);

  bool changed = false;
  portENTER_CRITICAL(&g_storeMux);
  if (memcmp(dev.name, clean, ZIGBEE_NAME_LEN) != 0) {
    memcpy(dev.name, clean, ZIGBEE_NAME_LEN);
    changed = true;
  }
  portEXIT_CRITICAL(&g_storeMux);
  if (changed) markDevicesDirty();
  return true;
}

static bool updateTextIfChanged(char* dst, size_t capacity,
                                const uint8_t* data, size_t len) {
  char tmp[ZIGBEE_NAME_LEN];
  tmp[0] = '\0';
  copyText(tmp, capacity, data, len);
  if (strncmp(dst, tmp, capacity) == 0) return false;
  memcpy(dst, tmp, capacity);
  return true;
}

static int addOrUpdateDevice(uint16_t shortAddr, const uint8_t* ieee,
                             bool hasIeee, uint32_t now,
                             bool* outJoined = nullptr) {
  if (outJoined) *outJoined = false;
  const bool validIeee = hasIeee && ieee && !ieeeIsZero(ieee);
  int idx = -1;
  if (validIeee) idx = findDeviceByIeeeInternal(ieee);
  if (idx >= 0) {
    ZigbeeDevice& dev = g_devices[idx];
    if (dev.shortAddr != shortAddr) {
      dev.shortAddr = shortAddr;
      markDevicesDirty();
    }
    dev.online = 1;
    dev.lastSeen = now;
    return idx;
  }

  bool joined = false;
  const int byShort = findDeviceByShortInternal(shortAddr);
  if (byShort >= 0) {
    ZigbeeDevice& dev = g_devices[byShort];
    if (validIeee) {
      if (ieeeIsZero(dev.ieee)) {
        memcpy(dev.ieee, ieee, 8);
        joined = true;
        markDevicesDirty();
      } else if (memcmp(dev.ieee, ieee, 8) != 0) {
        uint8_t ieeeCopy[8];
        memcpy(ieeeCopy, ieee, 8);
        resetDevice(dev);
        memcpy(dev.ieee, ieeeCopy, 8);
        dev.shortAddr = shortAddr;
        joined = true;
        markDevicesDirty();
      }
    }
    dev.online = 1;
    dev.lastSeen = now;
    if (outJoined) *outJoined = joined;
    return byShort;
  }

  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used) continue;
    ZigbeeDevice& dev = g_devices[i];
    resetDevice(dev);
    dev.shortAddr = shortAddr;
    if (validIeee) memcpy(dev.ieee, ieee, 8);
    dev.online = 1;
    dev.lastSeen = now;
    if (validIeee) markDevicesDirty();
    if (outJoined) *outJoined = true;
    return (int)i;
  }
  return -1;
}

static void removeDeviceAt(int index) {
  if (index < 0 || index >= ZIGBEE_MAX_DEVICES) return;
  if (!g_devices[index].used) return;
  memset(&g_devices[index], 0, sizeof(g_devices[index]));
  markDevicesDirty();
}

static int findAttrIndex(const ZigbeeDevice& dev, uint16_t cluster,
                         uint16_t attr) {
  for (uint8_t i = 0; i < dev.attrCount && i < ZIGBEE_MAX_ATTRS; i++) {
    if (dev.attrs[i].cluster == cluster && dev.attrs[i].attr == attr) {
      return (int)i;
    }
  }
  return -1;
}

static void writeAttr(ZigbeeDevice& dev, uint16_t cluster, uint16_t attr,
                      uint8_t type, const uint8_t* data, uint16_t len,
                      uint32_t now) {
  int idx = findAttrIndex(dev, cluster, attr);
  if (idx < 0) {
    if (dev.attrCount < ZIGBEE_MAX_ATTRS) {
      idx = (int)dev.attrCount++;
    } else {
      uint8_t oldest = 0;
      uint32_t oldestAge = 0;
      for (uint8_t i = 0; i < ZIGBEE_MAX_ATTRS; i++) {
        const uint32_t age = now - dev.attrs[i].updated;
        if (age >= oldestAge) {
          oldestAge = age;
          oldest = i;
        }
      }
      idx = (int)oldest;
    }
  }
  ZigbeeAttr& item = dev.attrs[idx];
  item.cluster = cluster;
  item.attr = attr;
  item.updated = now;
  item.type = type;
  item.valid = 1;
  memset(item.raw, 0, sizeof(item.raw));
  const uint8_t copyLen =
      len > ZIGBEE_ATTR_RAW_BYTES ? (uint8_t)ZIGBEE_ATTR_RAW_BYTES : (uint8_t)len;
  item.len = copyLen;
  if (copyLen > 0 && data) memcpy(item.raw, data, copyLen);
  markDevicesDirty();
}

static void applyXiaomiBasicStruct(ZigbeeDevice& dev, const uint8_t* data,
                                   size_t len, uint32_t now) {
  if (!data || len < 2) return;
  const uint16_t count = (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
  int64_t values[16];
  bool present[16];
  memset(values, 0, sizeof(values));
  memset(present, 0, sizeof(present));
  size_t pos = 2;
  for (uint16_t i = 0; i < count && i < 16; i++) {
    if (pos >= len) break;
    const uint8_t etype = data[pos++];
    ZclValue value;
    size_t consumed = 0;
    if (!zclDecodeValue(data + pos, len - pos, etype, value, consumed)) break;
    if (consumed > len - pos) break;
    if (value.kind == ZclValueKind::Bool ||
        value.kind == ZclValueKind::Unsigned) {
      values[i] = (int64_t)value.uintValue;
      present[i] = true;
    } else if (value.kind == ZclValueKind::Signed) {
      values[i] = value.intValue;
      present[i] = true;
    }
    pos += consumed;
  }

  if (present[1]) {
    const int64_t voltageMv = values[1];
    double percent =
        ((double)voltageMv - 2850.0) * 100.0 / (3000.0 - 2850.0);
    if (percent < 0.0) percent = 0.0;
    if (percent > 100.0) percent = 100.0;
    const uint8_t batteryPercent = (uint8_t)(percent + 0.5);
    double volts = (double)voltageMv / 100.0;
    if (volts < 0.0) volts = 0.0;
    if (volts > 255.0) volts = 255.0;
    const uint8_t batteryVoltage = (uint8_t)(volts + 0.5);
    int remaining = (int)batteryPercent * 2;
    if (remaining > 200) remaining = 200;
    const uint8_t batteryPercentageRemaining = (uint8_t)remaining;

    writeAttr(dev, ZCL_CLUSTER_POWER, 0x0020, ZCL_TYPE_UINT8, &batteryVoltage,
              1, now);
#if VUESP_SCRIPT
    emitZigbeeAttrValue(dev, ZCL_CLUSTER_POWER, 0x0020, (int32_t)batteryVoltage);
#endif
    writeAttr(dev, ZCL_CLUSTER_POWER, 0x0021, ZCL_TYPE_UINT8,
              &batteryPercentageRemaining, 1, now);
#if VUESP_SCRIPT
    emitZigbeeAttrValue(dev, ZCL_CLUSTER_POWER, 0x0021,
                    (int32_t)batteryPercentageRemaining);
#endif
  }

  if (present[4]) {
    const uint64_t rawOutage = values[4] > 0 ? (uint64_t)values[4] : 0;
    const uint32_t outage =
        rawOutage > 0 ? (uint32_t)(rawOutage - 1) : 0;
    uint8_t raw[4];
    raw[0] = (uint8_t)(outage & 0xFF);
    raw[1] = (uint8_t)((outage >> 8) & 0xFF);
    raw[2] = (uint8_t)((outage >> 16) & 0xFF);
    raw[3] = (uint8_t)((outage >> 24) & 0xFF);
    writeAttr(dev, ZCL_CLUSTER_BASIC, 0x8001, ZCL_TYPE_UINT32, raw, 4, now);
#if VUESP_SCRIPT
    emitZigbeeAttrValue(dev, ZCL_CLUSTER_BASIC, 0x8001, (int32_t)outage);
#endif
  }
}

static void applyAttrItem(ZigbeeDevice& dev, uint16_t cluster,
                          const ZclAttrItem& item, uint32_t now) {
  if (item.status != 0 || !item.value) return;
  if (cluster == ZCL_CLUSTER_BASIC && item.attrId == 0xFF02 &&
      item.type == ZCL_TYPE_STRUCT) {
    applyXiaomiBasicStruct(dev, item.value, item.valueLen, now);
    return;
  }
  ZclValue value;
  size_t consumed = 0;
  if (!zclDecodeValue(item.value, item.valueLen, item.type, value, consumed)) {
    return;
  }
  writeAttr(dev, cluster, item.attrId, item.type, value.data, value.len, now);
#if VUESP_SCRIPT
  emitZigbeeAttr(dev, cluster, item.attrId, value);
#endif
  if (cluster == ZCL_CLUSTER_BASIC && value.kind == ZclValueKind::String) {
    // ZCL Basic: 0x0004 ManufacturerName, 0x0005 ModelIdentifier.
    bool changed = false;
    if (item.attrId == 0x0004) {
      changed = updateTextIfChanged(dev.manufacturer, sizeof(dev.manufacturer),
                                    value.data, value.len);
    } else if (item.attrId == 0x0005) {
      changed = updateTextIfChanged(dev.model, sizeof(dev.model), value.data,
                                    value.len);
    }
    if (changed) {
      markDevicesDirty();
      applyProfileToDevice(dev);
      maybeScheduleProfileJobs(dev);
    }
  }
}

static const ClusterReadSpec* findReadSpec(uint16_t cluster) {
  for (size_t i = 0; i < sizeof(kReadSpecs) / sizeof(kReadSpecs[0]); i++) {
    if (kReadSpecs[i].cluster == cluster) return &kReadSpecs[i];
  }
  return nullptr;
}

static bool endpointExistsWithCluster(const ZigbeeDevice& dev,
                                      uint8_t endpoint, uint16_t cluster) {
  for (uint8_t i = 0; i < dev.endpointCount && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    const ZigbeeEndpoint& ep = dev.endpoints[i];
    if (ep.endpoint != endpoint) continue;
    for (uint8_t c = 0; c < ep.inCount && c < ZIGBEE_MAX_IN_CLUSTERS; c++) {
      if (ep.inClusters[c] == cluster) return true;
    }
    for (uint8_t c = 0; c < ep.outCount && c < ZIGBEE_MAX_OUT_CLUSTERS; c++) {
      if (ep.outClusters[c] == cluster) return true;
    }
    return false;
  }
  return false;
}

static void enqueueReadsForEndpoint(ZigbeeDevice& dev, const ZigbeeEndpoint& ep,
                                    uint8_t queueLimit) {
  ZigbeeProfile profile;
  const bool hasProfile =
      dev.profileApplied &&
      zigbeeProfileLoadFor(dev.manufacturer, dev.model, profile);

  for (uint8_t i = 0; i < ep.inCount && i < ZIGBEE_MAX_IN_CLUSTERS; i++) {
    const uint16_t cluster = ep.inClusters[i];
    if (cluster == ZCL_CLUSTER_TUYA) continue;
    uint16_t attrs[24];
    uint8_t attrCount = 0;

    auto addAttr = [&](uint16_t attr) {
      for (uint8_t a = 0; a < attrCount; a++) {
        if (attrs[a] == attr) return;
      }
      if (attrCount < (uint8_t)(sizeof(attrs) / sizeof(attrs[0]))) {
        attrs[attrCount++] = attr;
      }
    };

    const ClusterReadSpec* spec = findReadSpec(cluster);
    if (spec) {
      for (uint8_t a = 0; a < spec->count && a < 4; a++) {
        addAttr(spec->attrs[a]);
      }
    }
    if (hasProfile) {
      const uint8_t pCount = profile.attrCount > ZIGBEE_PROFILE_MAX_ATTRS
                                 ? ZIGBEE_PROFILE_MAX_ATTRS
                                 : profile.attrCount;
      for (uint8_t a = 0; a < pCount; a++) {
        const ZigbeeAttrDef& def = profile.attrs[a];
        if (def.cluster != cluster) continue;
        // Tuya DP values arrive as cluster-specific reports, not Read
        // Attributes responses.
        if (def.cluster == ZCL_CLUSTER_TUYA) continue;
        if (def.endpoint != 0 && def.endpoint != ep.endpoint) continue;
        addAttr(def.attr);
      }
    }
    if (attrCount == 0) continue;

    for (uint8_t offset = 0; offset < attrCount; offset += 4) {
      if (jobQueueSize() >= queueLimit) return;
      ZigbeeJob job;
      memset(&job, 0, sizeof(job));
      job.type = (uint8_t)JobType::ReadAttr;
      job.shortAddr = dev.shortAddr;
      job.endpoint = ep.endpoint;
      job.cluster = cluster;
      const uint8_t remaining = (uint8_t)(attrCount - offset);
      job.count = remaining > 4 ? 4 : remaining;
      for (uint8_t a = 0; a < job.count; a++) {
        job.attrs[a] = attrs[offset + a];
      }
      if (!pushJob(job)) return;
    }
  }
}

static void enqueueReadsForDevice(ZigbeeDevice& dev, uint8_t queueLimit) {
  for (uint8_t i = 0; i < dev.endpointCount && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    enqueueReadsForEndpoint(dev, dev.endpoints[i], queueLimit);
  }
}

static bool hasPendingJob(uint8_t type, uint16_t shortAddr) {
  bool duplicate = false;
  portENTER_CRITICAL(&g_jobMux);
  uint8_t cursor = g_jobTail;
  while (cursor != g_jobHead) {
    const ZigbeeJob& queued = g_jobs[cursor];
    if (queued.type == type && queued.shortAddr == shortAddr) {
      duplicate = true;
      break;
    }
    cursor = (uint8_t)((cursor + 1) % ZIGBEE_JOB_QUEUE);
  }
  portEXIT_CRITICAL(&g_jobMux);
  if (duplicate) return true;
  return g_pendingType == ZIGBEE_PENDING_JOB && g_activeJob.type == type &&
         g_activeJob.shortAddr == shortAddr;
}

template <typename TMatcher>
static bool hasPendingJobMatch(TMatcher matcher) {
  bool duplicate = false;
  portENTER_CRITICAL(&g_jobMux);
  uint8_t cursor = g_jobTail;
  while (cursor != g_jobHead) {
    if (matcher(g_jobs[cursor])) {
      duplicate = true;
      break;
    }
    cursor = (uint8_t)((cursor + 1) % ZIGBEE_JOB_QUEUE);
  }
  portEXIT_CRITICAL(&g_jobMux);
  if (duplicate) return true;
  return g_pendingType == ZIGBEE_PENDING_JOB &&
         matcher(g_activeJob);
}

static bool hasPendingBind(uint16_t shortAddr, uint8_t endpoint,
                           uint16_t cluster) {
  return hasPendingJobMatch([&](const ZigbeeJob& job) {
    return job.type == (uint8_t)JobType::Bind && job.shortAddr == shortAddr &&
           job.endpoint == endpoint && job.cluster == cluster;
  });
}

static bool hasPendingConfigReport(uint16_t shortAddr, uint8_t endpoint,
                                   uint16_t cluster, uint16_t attr) {
  return hasPendingJobMatch([&](const ZigbeeJob& job) {
    return job.type == (uint8_t)JobType::ConfigReport &&
           job.shortAddr == shortAddr && job.endpoint == endpoint &&
           job.cluster == cluster && job.attr == attr;
  });
}

static bool pendingReadHas(uint16_t shortAddr, uint8_t endpoint,
                           uint16_t cluster, uint16_t attr) {
  return hasPendingJobMatch([&](const ZigbeeJob& job) {
    if (job.type != (uint8_t)JobType::ReadAttr ||
        job.shortAddr != shortAddr || job.endpoint != endpoint ||
        job.cluster != cluster) {
      return false;
    }
    for (uint8_t i = 0; i < job.count && i < 4; i++) {
      if (job.attrs[i] == attr) return true;
    }
    return false;
  });
}

static void enqueueBasicReads(uint16_t shortAddr) {
  if (shortAddr == 0) return;
  const bool hasManufacturer =
      pendingReadHas(shortAddr, ZIGBEE_ENDPOINT, ZCL_CLUSTER_BASIC, 0x0004);
  const bool hasModel =
      pendingReadHas(shortAddr, ZIGBEE_ENDPOINT, ZCL_CLUSTER_BASIC, 0x0005);
  if (hasManufacturer && hasModel) return;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::ReadAttr;
  job.shortAddr = shortAddr;
  job.endpoint = ZIGBEE_ENDPOINT;
  job.cluster = ZCL_CLUSTER_BASIC;
  if (!hasManufacturer) job.attrs[job.count++] = 0x0004;
  if (!hasModel) job.attrs[job.count++] = 0x0005;
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] job queue full, basic read %04X dropped\n",
              (unsigned)shortAddr);
  }
}

static void applyProfileToDevice(ZigbeeDevice& dev) {
  uint8_t applied = 0;
  if (dev.model[0] != '\0' &&
      zigbeeProfileFind(dev.manufacturer, dev.model) >= 0) {
    applied = 1;
  }
  if (dev.profileApplied != applied) {
    dev.profileApplied = applied;
    dev.profileConfigured = 0;
    if (applied) {
      VUESP_LOG(2, "[zigbee] profile matched %04X %s/%s\n",
                (unsigned)dev.shortAddr, dev.manufacturer, dev.model);
    }
  } else if (!applied) {
    dev.profileConfigured = 0;
  }
}

static bool deviceHasGestures(const ZigbeeDevice& dev) {
  if (!dev.profileApplied) return false;
  ZigbeeProfile profile;
  if (!zigbeeProfileLoadFor(dev.manufacturer, dev.model, profile)) {
    return false;
  }
  return profile.gestureCount > 0;
}

static bool enqueueProfileReads(ZigbeeDevice& dev, const ZigbeeProfile& profile,
                                uint8_t queueLimit) {
  const uint8_t pCount = profile.attrCount > ZIGBEE_PROFILE_MAX_ATTRS
                             ? ZIGBEE_PROFILE_MAX_ATTRS
                             : profile.attrCount;
  if (pCount == 0) return true;

  for (uint8_t e = 0; e < dev.endpointCount && e < ZIGBEE_MAX_ENDPOINTS; e++) {
    const ZigbeeEndpoint& ep = dev.endpoints[e];
    for (uint8_t c = 0; c < ep.inCount && c < ZIGBEE_MAX_IN_CLUSTERS; c++) {
      const uint16_t cluster = ep.inClusters[c];
      if (cluster == ZCL_CLUSTER_TUYA) continue;
      uint16_t attrs[ZIGBEE_PROFILE_MAX_ATTRS];
      uint8_t attrCount = 0;
      for (uint8_t a = 0; a < pCount; a++) {
        const ZigbeeAttrDef& def = profile.attrs[a];
        if (def.cluster != cluster) continue;
        if (def.cluster == ZCL_CLUSTER_TUYA) continue;
        if (def.endpoint != 0 && def.endpoint != ep.endpoint) continue;
        bool duplicate = false;
        for (uint8_t k = 0; k < attrCount; k++) {
          if (attrs[k] == def.attr) {
            duplicate = true;
            break;
          }
        }
        if (duplicate) continue;
        if (pendingReadHas(dev.shortAddr, ep.endpoint, cluster, def.attr)) {
          continue;
        }
        attrs[attrCount++] = def.attr;
      }
      if (attrCount == 0) continue;

      for (uint8_t offset = 0; offset < attrCount; offset += 4) {
        if (jobQueueSize() >= queueLimit) return false;
        ZigbeeJob job;
        memset(&job, 0, sizeof(job));
        job.type = (uint8_t)JobType::ReadAttr;
        job.shortAddr = dev.shortAddr;
        job.endpoint = ep.endpoint;
        job.cluster = cluster;
        const uint8_t remaining = (uint8_t)(attrCount - offset);
        job.count = remaining > 4 ? 4 : remaining;
        for (uint8_t a = 0; a < job.count; a++) {
          job.attrs[a] = attrs[offset + a];
        }
        if (!pushJob(job)) return false;
      }
    }
  }
  return true;
}

static void maybeScheduleProfileJobs(ZigbeeDevice& dev) {
  if (g_state != ZIGBEE_STATE_READY || !dev.profileApplied ||
      dev.profileConfigured || dev.shortAddr == 0 ||
      dev.endpointCount == 0) {
    return;
  }
  if (jobQueueSize() >= ZIGBEE_PROFILE_QUEUE_LIMIT) return;

  ZigbeeProfile profile;
  if (!zigbeeProfileLoadFor(dev.manufacturer, dev.model, profile)) {
    dev.profileApplied = 0;
    return;
  }

  const uint8_t bindCount = profile.bindCount > ZIGBEE_PROFILE_MAX_BINDS
                                ? ZIGBEE_PROFILE_MAX_BINDS
                                : profile.bindCount;
  for (uint8_t i = 0; i < bindCount; i++) {
    const ZigbeeBindDef& bind = profile.binds[i];
    if (!endpointExistsWithCluster(dev, bind.endpoint, bind.cluster)) continue;
    if (ieeeIsZero(dev.ieee)) {
      enqueueIeeeAddr(dev.shortAddr);
      return;
    }
  }

  bool allQueued = true;
  for (uint8_t i = 0; i < bindCount; i++) {
    const ZigbeeBindDef& bind = profile.binds[i];
    if (!endpointExistsWithCluster(dev, bind.endpoint, bind.cluster)) continue;
    if (hasPendingBind(dev.shortAddr, bind.endpoint, bind.cluster)) continue;
    if (jobQueueSize() >= ZIGBEE_PROFILE_QUEUE_LIMIT) {
      allQueued = false;
      break;
    }
    ZigbeeJob job;
    memset(&job, 0, sizeof(job));
    job.type = (uint8_t)JobType::Bind;
    job.shortAddr = dev.shortAddr;
    job.endpoint = bind.endpoint;
    job.cluster = bind.cluster;
    memcpy(job.ieee, dev.ieee, 8);
    if (!pushJob(job)) {
      allQueued = false;
      break;
    }
  }

  const uint8_t reportCount = profile.reportCount > ZIGBEE_PROFILE_MAX_REPORTS
                                  ? ZIGBEE_PROFILE_MAX_REPORTS
                                  : profile.reportCount;
  if (allQueued) {
    for (uint8_t i = 0; i < reportCount; i++) {
      const ZigbeeReportDef& report = profile.reports[i];
      if (!endpointExistsWithCluster(dev, report.endpoint, report.cluster)) {
        continue;
      }
      if (hasPendingConfigReport(dev.shortAddr, report.endpoint,
                                 report.cluster, report.attr)) {
        continue;
      }
      if (jobQueueSize() >= ZIGBEE_PROFILE_QUEUE_LIMIT) {
        allQueued = false;
        break;
      }
      ZigbeeJob job;
      memset(&job, 0, sizeof(job));
      job.type = (uint8_t)JobType::ConfigReport;
      job.shortAddr = dev.shortAddr;
      job.endpoint = report.endpoint;
      job.cluster = report.cluster;
      job.attr = report.attr;
      job.attrType = report.type;
      job.flags = report.flags;
      job.manufacturerCode = report.manufacturerCode;
      job.minInterval = report.minInterval;
      job.maxInterval = report.maxInterval;
      job.reportable = report.reportable;
      if (!pushJob(job)) {
        allQueued = false;
        break;
      }
    }
  }

  if (allQueued && !enqueueProfileReads(dev, profile,
                                        ZIGBEE_PROFILE_QUEUE_LIMIT)) {
    allQueued = false;
  }

  if (allQueued) {
    dev.profileConfigured = 1;
    VUESP_LOG(2, "[zigbee] profile jobs queued %04X\n",
              (unsigned)dev.shortAddr);
  }
}

void zigbeeReapplyProfiles() {
  if (g_state != ZIGBEE_STATE_READY || !g_devices) return;
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    ZigbeeDevice& dev = g_devices[i];
    if (!dev.used || dev.model[0] == '\0') continue;
    const uint8_t wasApplied = dev.profileApplied;
    dev.profileConfigured = 0;
    applyProfileToDevice(dev);
    if (dev.profileApplied) {
      maybeScheduleProfileJobs(dev);
    }
    if (dev.profileApplied != wasApplied) markDevicesDirty();
  }
}

static void enqueueActiveEp(uint16_t shortAddr) {
  if (shortAddr == 0) return;
  if (hasPendingJob((uint8_t)JobType::ActiveEp, shortAddr)) return;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::ActiveEp;
  job.shortAddr = shortAddr;
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] job queue full, active ep %04X dropped\n",
              (unsigned)shortAddr);
  }
}

static void enqueueRouteDisc(uint16_t shortAddr) {
  if (shortAddr == 0) return;
  if (hasPendingJob((uint8_t)JobType::RouteDisc, shortAddr)) return;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::RouteDisc;
  job.shortAddr = shortAddr;
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] job queue full, route disc %04X dropped\n",
              (unsigned)shortAddr);
  }
}

static void enqueueNodeDesc(uint16_t shortAddr) {
  if (shortAddr == 0) return;
  if (hasPendingJob((uint8_t)JobType::NodeDesc, shortAddr)) return;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::NodeDesc;
  job.shortAddr = shortAddr;
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] job queue full, node desc %04X dropped\n",
              (unsigned)shortAddr);
  }
}

static void scheduleProbe(uint16_t shortAddr, uint32_t now,
                          uint32_t delayMs = 300) {
  g_probe.active = 1;
  g_probe.attempts = 0;
  g_probe.shortAddr = shortAddr;
  g_probe.nextAt = now + delayMs;
}

static void enqueueIeeeAddr(uint16_t shortAddr) {
  if (shortAddr == 0) return;
  const int idx = findDeviceByShortInternal(shortAddr);
  if (idx < 0) return;
  ZigbeeDevice& dev = g_devices[idx];
  if (!ieeeIsZero(dev.ieee) || dev.ieeeRequested) return;
  if (hasPendingJob((uint8_t)JobType::IeeeAddr, shortAddr)) {
    dev.ieeeRequested = 1;
    return;
  }
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::IeeeAddr;
  job.shortAddr = shortAddr;
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] job queue full, ieee req %04X dropped\n",
              (unsigned)shortAddr);
    return;
  }
  dev.ieeeRequested = 1;
}

static void enqueueMgmtLqi(uint8_t startIndex) {
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::MgmtLqi;
  job.arg = startIndex;
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] job queue full, mgmt lqi dropped\n");
  }
}

static uint8_t nextTsn() {
  g_tsn++;
  if (g_tsn == 0) g_tsn = 1;
  return g_tsn;
}

static void handleDeviceAnnounce(const uint8_t* ieee, bool hasIeee,
                                 uint16_t shortAddr, uint32_t now,
                                 uint8_t capabilities = 0,
                                 bool hasCapabilities = false) {
  bool joined = false;
  const int idx = addOrUpdateDevice(shortAddr, ieee, hasIeee, now, &joined);
  if (idx < 0) {
    VUESP_LOG(2, "[zigbee] device table full, announce %04X ignored\n",
              (unsigned)shortAddr);
    return;
  }
  ZigbeeDevice& dev = g_devices[idx];
  const bool sleepy = !hasCapabilities || (capabilities & 0x08) == 0;
  VUESP_LOG(2, "[zigbee] announce %04X caps=%02X sleepy=%u\n",
            (unsigned)dev.shortAddr, (unsigned)capabilities, (unsigned)sleepy);
  enqueueRouteDisc(dev.shortAddr);
  if (!sleepy) {
    enqueueNodeDesc(dev.shortAddr);
    enqueueActiveEp(dev.shortAddr);
    if (dev.model[0] == '\0') enqueueBasicReads(dev.shortAddr);
  } else {
    scheduleProbe(dev.shortAddr, now, 500);
  }
#if VUESP_SCRIPT
  if (joined) emitZigbeeJoin(dev);
#endif
}

static void handleActiveEpRsp(const uint8_t* p, uint8_t len, uint32_t now) {
  if (len < 6) return;
  if (p[2] != 0) {
    VUESP_LOG(2, "[zigbee] active ep status=%u\n", (unsigned)p[2]);
    return;
  }
  const uint16_t nwk = znpReadU16(p + 3);
  const uint16_t src = znpReadU16(p);
  const uint16_t shortAddr = nwk ? nwk : src;
  int idx = findDeviceByShortInternal(shortAddr);
  if (idx < 0 && src != shortAddr) idx = findDeviceByShortInternal(src);
  if (idx < 0) return;

  ZigbeeDevice& dev = g_devices[idx];
  dev.online = 1;
  dev.lastSeen = now;
  markDevicesDirty();

  uint8_t count = p[5];
  const uint8_t available = (uint8_t)(len - 6);
  if (count > available) count = available;
  for (uint8_t i = 0; i < count && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    const uint8_t ep = p[6 + i];
    if (ep == 0) continue;
    ZigbeeJob job;
    memset(&job, 0, sizeof(job));
    job.type = (uint8_t)JobType::SimpleDesc;
    job.shortAddr = dev.shortAddr;
    job.endpoint = ep;
    if (!pushJob(job)) {
      VUESP_LOG(2, "[zigbee] job queue full, simple desc dropped\n");
      break;
    }
  }
  VUESP_LOG(2, "[zigbee] active ep %04X count=%u\n", (unsigned)dev.shortAddr,
            (unsigned)count);
}

static void handleSimpleDescRsp(const uint8_t* p, uint8_t len, uint32_t now) {
  if (len < 6) return;
  if (p[2] != 0) return;
  const uint16_t nwk = znpReadU16(p + 3);
  const uint16_t src = znpReadU16(p);
  const uint16_t shortAddr = nwk ? nwk : src;
  int idx = findDeviceByShortInternal(shortAddr);
  if (idx < 0 && src != shortAddr) idx = findDeviceByShortInternal(src);
  if (idx < 0) return;

  const uint8_t size = p[5];
  if (size < 7 || (size_t)len < (size_t)6 + size) return;
  const uint8_t* d = p + 6;

  uint8_t inCount = d[6];
  size_t pos = 7;
  if (pos + (size_t)inCount * 2 > size) return;

  ZigbeeEndpoint epData;
  memset(&epData, 0, sizeof(epData));
  epData.endpoint = d[0];
  epData.profile = znpReadU16(d + 1);
  epData.deviceId = znpReadU16(d + 3);
  epData.inCount =
      inCount > ZIGBEE_MAX_IN_CLUSTERS ? ZIGBEE_MAX_IN_CLUSTERS : inCount;
  for (uint8_t i = 0; i < inCount; i++) {
    const uint16_t cluster = znpReadU16(d + pos);
    pos += 2;
    if (i < ZIGBEE_MAX_IN_CLUSTERS) epData.inClusters[i] = cluster;
  }
  if (pos >= size) return;
  uint8_t outCount = d[pos++];
  if (pos + (size_t)outCount * 2 > size) return;
  epData.outCount =
      outCount > ZIGBEE_MAX_OUT_CLUSTERS ? ZIGBEE_MAX_OUT_CLUSTERS : outCount;
  for (uint8_t i = 0; i < outCount; i++) {
    const uint16_t cluster = znpReadU16(d + pos);
    pos += 2;
    if (i < ZIGBEE_MAX_OUT_CLUSTERS) epData.outClusters[i] = cluster;
  }

  ZigbeeDevice& dev = g_devices[idx];
  dev.online = 1;
  dev.lastSeen = now;

  uint8_t epIndex = 0xFF;
  for (uint8_t i = 0; i < dev.endpointCount && i < ZIGBEE_MAX_ENDPOINTS; i++) {
    if (dev.endpoints[i].endpoint == epData.endpoint) {
      epIndex = i;
      break;
    }
  }
  if (epIndex == 0xFF) {
    if (dev.endpointCount >= ZIGBEE_MAX_ENDPOINTS) return;
    epIndex = dev.endpointCount++;
  }
  dev.endpoints[epIndex] = epData;
  markDevicesDirty();
  applyProfileToDevice(dev);
  enqueueReadsForEndpoint(dev, dev.endpoints[epIndex], ZIGBEE_PROFILE_QUEUE_LIMIT);
  maybeScheduleProfileJobs(dev);
  VUESP_LOG(2, "[zigbee] simple desc %04X ep=%u in=%u out=%u\n",
            (unsigned)dev.shortAddr, (unsigned)epData.endpoint,
            (unsigned)inCount, (unsigned)outCount);
}

static void handleDeviceLeave(const uint8_t* p, uint8_t len, uint32_t now) {
  if (len < 13) return;
  const uint16_t shortAddr = znpReadU16(p);
  int idx = -1;
  if (!ieeeIsZero(p + 2)) idx = findDeviceByIeeeInternal(p + 2);
  if (idx < 0) idx = findDeviceByShortInternal(shortAddr);
  if (idx < 0) return;
  g_devices[idx].online = 0;
  g_devices[idx].lastSeen = now;
  markDevicesDirty();
#if VUESP_SCRIPT
  emitZigbeeLeave((uint16_t)g_devices[idx].shortAddr);
#endif
  VUESP_LOG(2, "[zigbee] leave %04X\n", (unsigned)shortAddr);
}

static int upsertLqiDevice(const uint8_t* ieee, uint16_t nwk, bool& isNew) {
  isNew = false;
  int idx = findDeviceByIeeeInternal(ieee);
  if (idx >= 0) {
    ZigbeeDevice& dev = g_devices[idx];
    if (dev.shortAddr != nwk) {
      dev.shortAddr = nwk;
      markDevicesDirty();
    }
    dev.ieeeRequested = 0;
    return idx;
  }

  idx = findDeviceByShortInternal(nwk);
  if (idx >= 0) {
    ZigbeeDevice& dev = g_devices[idx];
    if (!ieeeIsZero(dev.ieee)) {
      VUESP_LOG(2, "[zigbee] lqi short %04X ieee mismatch\n", (unsigned)nwk);
      return -1;
    }
    memcpy(dev.ieee, ieee, 8);
    dev.ieeeRequested = 0;
    markDevicesDirty();
    return idx;
  }

  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used) continue;
    ZigbeeDevice& dev = g_devices[i];
    resetDevice(dev);
    memcpy(dev.ieee, ieee, 8);
    dev.shortAddr = nwk;
    dev.online = 0;
    dev.lastSeen = 0;
    dev.ieeeRequested = 0;
    markDevicesDirty();
    isNew = true;
    return (int)i;
  }
  return -1;
}

static void handleMgmtLqiRsp(const uint8_t* p, uint8_t len, uint32_t now) {
  (void)now;
  if (len < 6) return;
  const uint8_t status = p[2];
  if (status != 0) {
    VUESP_LOG(2, "[zigbee] lqi rsp status=%u\n", (unsigned)status);
    return;
  }
  const uint8_t entries = p[3];
  const uint8_t startIndex = p[4];
  const uint8_t count = p[5];
  const size_t available = (len > 6) ? (size_t)(len - 6) / 22u : 0;
  uint8_t useCount = count;
  if (useCount > available) {
    useCount = (uint8_t)available;
    VUESP_LOG(2, "[zigbee] lqi rsp truncated count=%u/%u\n",
              (unsigned)count, (unsigned)useCount);
  }

  for (uint8_t i = 0; i < useCount; i++) {
    const uint8_t* rec = p + 6 + (size_t)i * 22u;
    const uint8_t* ieee = rec + 8;
    const uint16_t nwk = znpReadU16(rec + 16);
    if (nwk == 0 || ieeeIsZero(ieee)) continue;

    bool isNew = false;
    const int idx = upsertLqiDevice(ieee, nwk, isNew);
    if (idx < 0) continue;
    ZigbeeDevice& dev = g_devices[idx];
    char hex[17];
    zigbeeFormatIeeeHex(ieee, hex);
    VUESP_LOG(2, "[zigbee] lqi child %04X ieee=%s\n", (unsigned)nwk, hex);
    (void)isNew;
  }

  if (useCount == count && count > 0) {
    const uint16_t next = (uint16_t)startIndex + count;
    if (entries > next && next <= 255u && g_lqiPagesRequested < 4) {
      g_lqiPagesRequested++;
      enqueueMgmtLqi((uint8_t)next);
    }
  }
}

static void handleIeeeAddrRsp(const uint8_t* p, uint8_t len, uint32_t now) {
  if (len < 1) return;
  const uint8_t status = p[0];
  const uint16_t nwk = len >= 11 ? znpReadU16(p + 9) : 0;
  if (status != 0) {
    const int idx = nwk ? findDeviceByShortInternal(nwk) : -1;
    if (idx >= 0) g_devices[idx].ieeeRequested = 0;
    VUESP_LOG(2, "[zigbee] ieee rsp %04X status=%u\n", (unsigned)nwk,
              (unsigned)status);
    return;
  }
  if (len < 11) return;
  const uint8_t* ieee = p + 1;
  if (ieeeIsZero(ieee)) {
    const int idx = nwk ? findDeviceByShortInternal(nwk) : -1;
    if (idx >= 0) g_devices[idx].ieeeRequested = 0;
    return;
  }
  const int idx = findDeviceByShortInternal(nwk);
  if (idx < 0) {
    VUESP_LOG(2, "[zigbee] ieee rsp %04X unknown device\n", (unsigned)nwk);
    return;
  }
  ZigbeeDevice& dev = g_devices[idx];
  if (!ieeeIsZero(dev.ieee) && memcmp(dev.ieee, ieee, 8) != 0) {
    VUESP_LOG(2, "[zigbee] ieee rsp %04X mismatch\n", (unsigned)nwk);
    dev.ieeeRequested = 0;
    return;
  }
  const int other = findDeviceByIeeeInternal(ieee);
  if (other >= 0 && other != idx) {
    ZigbeeDevice& src = g_devices[other];
    if (dev.name[0] == '\0' && src.name[0] != '\0') {
      memcpy(dev.name, src.name, ZIGBEE_NAME_LEN);
    }
    if (dev.manufacturer[0] == '\0' && src.manufacturer[0] != '\0') {
      memcpy(dev.manufacturer, src.manufacturer, ZIGBEE_NAME_LEN);
    }
    if (dev.model[0] == '\0' && src.model[0] != '\0') {
      memcpy(dev.model, src.model, ZIGBEE_NAME_LEN);
    }
  }
  memcpy(dev.ieee, ieee, 8);
  dev.ieeeRequested = 0;
  dev.online = 1;
  dev.lastSeen = now;
  markDevicesDirty();
  applyProfileToDevice(dev);
  maybeScheduleProfileJobs(dev);
  if (dev.model[0] == '\0') enqueueBasicReads(dev.shortAddr);
  char hex[17];
  zigbeeFormatIeeeHex(ieee, hex);
  VUESP_LOG(2, "[zigbee] ieee %04X -> %s\n", (unsigned)nwk, hex);
}

static void handleAfIncoming(const uint8_t* p, uint8_t len, uint32_t now) {
  if (len < 17) return;
  const uint16_t cluster = znpReadU16(p + 2);
  const uint16_t src = znpReadU16(p + 4);
  const uint8_t srcEndpoint = p[6];
  const uint8_t dstEndpoint = p[7];
  const uint8_t dataLen = p[16];
  if ((size_t)17 + dataLen > len) return;
  const uint8_t* zcl = p + 17;

  ZclHeader header;
  size_t offset = 0;
  if (!zclParseHeader(zcl, dataLen, header, offset)) {
    VUESP_LOG(2, "[zigbee] af parse fail %04X cluster=%04X len=%u\n",
              (unsigned)src, (unsigned)cluster, (unsigned)dataLen);
    return;
  }
  const uint8_t* payload = zcl + offset;
  const size_t payloadLen = (size_t)dataLen - offset;
  pushRawFrame(src, srcEndpoint, dstEndpoint, cluster, header, payload,
               payloadLen, now);
  if (cluster != ZCL_CLUSTER_IAS_ZONE) {
    VUESP_LOG(2, "[zigbee] af in %04X ep=%u cluster=%04X cmd=%02X len=%u\n",
              (unsigned)src, (unsigned)srcEndpoint, (unsigned)cluster,
              (unsigned)header.command, (unsigned)dataLen);
  }

  int idx = findDeviceByShortInternal(src);
  if (idx < 0) {
    idx = addOrUpdateDevice(src, nullptr, false, now);
    if (idx < 0) return;
  }
  ZigbeeDevice& dev = g_devices[idx];
  dev.online = 1;
  dev.lastSeen = now;
  if (dev.model[0] == '\0') enqueueBasicReads(dev.shortAddr);
  if (dev.endpointCount == 0 && !deviceHasGestures(dev)) {
    enqueueActiveEp(dev.shortAddr);
  }
  if (ieeeIsZero(dev.ieee)) enqueueIeeeAddr(dev.shortAddr);

  const bool generalFrame =
      zclHeaderFrameType(header) == ZCL_FC_TYPE_GENERAL;
  if (generalFrame && header.command == ZCL_CMD_REPORT_ATTRIBUTES) {
    if (dev.lastTsnValid && dev.lastTsn == header.tsn &&
        dev.lastTsnCluster == cluster &&
        dev.lastTsnCommand == header.command &&
        (uint32_t)(now - dev.lastTsnAt) < 10000u) {
      VUESP_LOG(2, "[zigbee] duplicate report tsn=%02X %04X\n",
                (unsigned)header.tsn, (unsigned)dev.shortAddr);
      return;
    }
    dev.lastTsn = header.tsn;
    dev.lastTsnCluster = cluster;
    dev.lastTsnCommand = header.command;
    dev.lastTsnAt = now;
    dev.lastTsnValid = 1;
  }

  ZigbeeProfile profile;
  bool hasProfile = false;
  if (dev.profileApplied) {
    hasProfile =
        zigbeeProfileLoadFor(dev.manufacturer, dev.model, profile);
  }
  if (hasProfile) {
    const ZigbeeActionDef* action = zigbeeProfileMatchAction(
        profile, srcEndpoint, cluster, header.command,
        zclHeaderManufacturerSpecific(header), header.manufacturer, payload,
        (uint8_t)payloadLen);
    if (action) {
      const uint8_t value = payloadLen > 0 ? payload[0] : 0;
      char actionName[16];
      copyTextCString(actionName, sizeof(actionName), action->name);
      VUESP_LOG(2, "[zigbee] action %04X %s id=%u\n",
                (unsigned)dev.shortAddr, actionName,
                (unsigned)action->actionId);
      ZigbeeActionDef copy = *action;
      memcpy(copy.name, actionName, sizeof(copy.name));
      pushActionEvent(dev.shortAddr, copy, value, now);
#if VUESP_SCRIPT
      bytecodeService.vm().emitEvent("zigbee_action", 3,
                                     (int32_t)dev.shortAddr,
                                     (int32_t)action->actionId,
                                     (int32_t)value);
#endif
    }
  }

  if (generalFrame) {
    if (header.command == ZCL_CMD_READ_ATTRIBUTES_RSP) {
      ZclAttrItem items[8];
      const int count =
          zclParseReadAttributesRsp(payload, payloadLen, items, 8);
      if (count < 0) return;
      for (int i = 0; i < count; i++) {
        applyAttrItem(dev, cluster, items[i], now);
      }
    } else if (header.command == ZCL_CMD_REPORT_ATTRIBUTES) {
      ZclAttrItem items[8];
      const int count = zclParseReportAttributes(payload, payloadLen, items, 8);
      if (count < 0) return;
      const bool manufacturerSpecific = zclHeaderManufacturerSpecific(header);
      for (int i = 0; i < count; i++) {
        if (hasProfile) {
          uint8_t gestureIndex = 0;
          const ZigbeeGestureDef* gesture = zigbeeProfileFindGesture(
              profile, srcEndpoint, cluster, items[i].attrId, items[i].type,
              manufacturerSpecific, header.manufacturer, &gestureIndex);
          if (gesture) {
            handleGestureItem(dev, profile, *gesture, gestureIndex, items[i],
                              now);
            continue;
          }
        }
        applyAttrItem(dev, cluster, items[i], now);
      }
    } else if (header.command == ZCL_CMD_DEFAULT_RESPONSE) {
      uint8_t commandId = 0;
      uint8_t status = 0;
      if (zclParseDefaultResponse(payload, payloadLen, commandId, status) &&
          status != 0) {
        VUESP_LOG(2, "[zigbee] default rsp cluster=%04X cmd=%02X status=%u\n",
                  (unsigned)cluster, (unsigned)commandId, (unsigned)status);
      }
    }
    return;
  }

  if (cluster == ZCL_CLUSTER_IAS_ZONE) {
    if (header.command == ZCL_IAS_CMD_ZONE_STATUS_CHANGE_NOTIFICATION) {
      ZclZoneStatus status;
      if (zclParseZoneStatusNotification(payload, payloadLen, status)) {
        uint8_t raw[2];
        znpWriteU16(raw, status.zoneStatus);
        writeAttr(dev, cluster, 0x0002, ZCL_TYPE_BITMAP16, raw, 2, now);
#if VUESP_SCRIPT
        emitZigbeeAttrValue(dev, cluster, 0x0002, (int32_t)status.zoneStatus);
#endif
        VUESP_LOG(2, "[zigbee] ias status %04X zone=%u status=%04X\n",
                  (unsigned)dev.shortAddr, (unsigned)status.zoneId,
                  (unsigned)status.zoneStatus);
      }
    } else if (header.command == ZCL_IAS_CMD_ZONE_ENROLL_REQUEST) {
      uint16_t zoneType = 0;
      uint16_t manufacturerCode = 0;
      zclParseZoneEnrollRequest(payload, payloadLen, zoneType,
                                manufacturerCode);
      ZigbeeJob job;
      memset(&job, 0, sizeof(job));
      job.type = (uint8_t)JobType::ZoneEnrollResp;
      job.shortAddr = dev.shortAddr;
      job.endpoint = srcEndpoint ? srcEndpoint : ZIGBEE_ENDPOINT;
      job.arg = 0x00;  // Success
      job.zoneId = 1;
      if (!pushJob(job)) {
        VUESP_LOG(2, "[zigbee] job queue full, enroll resp dropped\n");
      }
      VUESP_LOG(2, "[zigbee] ias enroll req %04X type=%04X\n",
                (unsigned)dev.shortAddr, (unsigned)zoneType);
    }
  } else if (cluster == ZCL_CLUSTER_TUYA && hasProfile) {
    const uint8_t command = header.command;
    if (command == ZCL_TUYA_CMD_DATA_RESPONSE ||
        command == ZCL_TUYA_CMD_DATA_REPORT ||
        command == ZCL_TUYA_CMD_DATA_REPORT_05 ||
        command == ZCL_TUYA_CMD_DATA_REPORT_06 ||
        command == ZCL_TUYA_CMD_DATA_REPORT_ALT) {
      ZclTuyaDpValue values[8];
      const int count = zclParseTuyaDpReport(payload, payloadLen, values, 8);
      if (count < 0) {
        VUESP_LOG(2, "[zigbee] tuya dp parse fail %04X cmd=%02X len=%u\n",
                  (unsigned)dev.shortAddr, (unsigned)command,
                  (unsigned)payloadLen);
      } else {
        for (int i = 0; i < count; i++) {
          const ZclTuyaDpValue& dp = values[i];
          const ZigbeeAttrDef* def = zigbeeProfileFindAttr(
              profile, srcEndpoint, ZCL_CLUSTER_TUYA, dp.dp);
          if (!def) continue;
          uint8_t zclType = 0;
          uint8_t raw[8];
          uint8_t rawLen = 0;
          bool numeric = false;
          int64_t signedValue = 0;
          uint64_t unsignedValue = 0;
          if (!zclDecodeTuyaDpValue(dp.datatype, dp.data, dp.len, zclType,
                                    raw, rawLen, numeric, signedValue,
                                    unsignedValue)) {
            VUESP_LOG(2,
                      "[zigbee] tuya dp %04X dp=%u bad datatype=%u len=%u\n",
                      (unsigned)dev.shortAddr, (unsigned)dp.dp,
                      (unsigned)dp.datatype, (unsigned)dp.len);
            continue;
          }
          writeAttr(dev, ZCL_CLUSTER_TUYA, dp.dp, zclType, raw, rawLen, now);
#if VUESP_SCRIPT
          if (numeric) {
            const int32_t eventValue = zclType == ZCL_TYPE_INT32
                                           ? (int32_t)signedValue
                                           : (int32_t)unsignedValue;
            emitZigbeeAttrValue(dev, ZCL_CLUSTER_TUYA, dp.dp, eventValue);
          }
#endif
          const long long logValue =
              zclType == ZCL_TYPE_INT32 ? (long long)signedValue
                                        : (long long)unsignedValue;
          VUESP_LOG(2,
                    "[zigbee] tuya dp %04X dp=%u type=%u zcl=%02X len=%u "
                    "value=%lld\n",
                    (unsigned)dev.shortAddr, (unsigned)dp.dp,
                    (unsigned)dp.datatype, (unsigned)zclType,
                    (unsigned)rawLen, logValue);
        }
      }
    }
  }
}

static void nativeActiveEpCb(esp_zb_zdp_status_t status, uint8_t ep_count,
                             uint8_t* ep_list, void* ctx) {
  NativeEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.type = NE_ACTIVE_EP;
  ev.status = (uint8_t)status;
  ev.shortAddr = (uint16_t)(uintptr_t)ctx;
  ev.cluster = ep_count;
  if (ep_list && ep_count > 0) {
    const uint8_t len = ep_count > NATIVE_EVENT_DATA ? NATIVE_EVENT_DATA : ep_count;
    memcpy(ev.data, ep_list, len);
    ev.arg = len;
  }
  pushNativeEvent(ev);
}

static void nativeSimpleDescCb(esp_zb_zdp_status_t status,
                               esp_zb_af_simple_desc_1_1_t* desc, void* ctx) {
  NativeEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.type = NE_SIMPLE_DESC;
  ev.status = (uint8_t)status;
  ev.shortAddr = (uint16_t)(uintptr_t)ctx;
  if (!desc || status != ESP_ZB_ZDP_STATUS_SUCCESS) {
    pushNativeEvent(ev);
    return;
  }
  uint8_t* d = ev.data;
  size_t pos = 0;
  d[pos++] = desc->endpoint;
  znpWriteU16(d + pos, desc->app_profile_id);
  pos += 2;
  znpWriteU16(d + pos, desc->app_device_id);
  pos += 2;
  d[pos++] = (uint8_t)desc->app_device_version;
  uint8_t inCount = desc->app_input_cluster_count;
  if (inCount > 12) inCount = 12;
  d[pos++] = inCount;
  for (uint8_t i = 0; i < inCount; i++) {
    znpWriteU16(d + pos, desc->app_cluster_list[i]);
    pos += 2;
  }
  uint8_t outCount = desc->app_output_cluster_count;
  if (outCount > 6) outCount = 6;
  d[pos++] = outCount;
  for (uint8_t i = 0; i < outCount; i++) {
    znpWriteU16(d + pos, desc->app_cluster_list[inCount + i]);
    pos += 2;
  }
  ev.arg = (uint8_t)pos;
  pushNativeEvent(ev);
}

static void nativeIeeeCb(esp_zb_zdp_status_t status,
                         esp_zb_zdo_ieee_addr_rsp_t* resp, void* ctx) {
  NativeEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.type = NE_IEEE;
  ev.status = (uint8_t)status;
  ev.shortAddr = (uint16_t)(uintptr_t)ctx;
  if (status == ESP_ZB_ZDP_STATUS_SUCCESS && resp) {
    if (resp->nwk_addr != 0) ev.shortAddr = resp->nwk_addr;
    memcpy(ev.data, resp->ieee_addr, 8);
    ev.arg = 1;
  }
  pushNativeEvent(ev);
}

static void nativeLqiCb(const esp_zb_zdo_mgmt_lqi_rsp_t* rsp, void* ctx) {
  (void)ctx;
  NativeEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.type = NE_LQI;
  if (!rsp) {
    pushNativeEvent(ev);
    return;
  }
  uint8_t* p = ev.data;
  znpWriteU16(p, 0);
  p[2] = rsp->status;
  p[3] = rsp->neighbor_table_entries;
  p[4] = rsp->start_index;
  uint8_t count = rsp->neighbor_table_list_count;
  const uint8_t maxRecords = (uint8_t)((NATIVE_EVENT_DATA - 6) / 22);
  if (count > maxRecords) count = maxRecords;
  p[5] = count;
  const esp_zb_zdo_neighbor_table_list_record_t* list = rsp->neighbor_table_list;
  size_t pos = 6;
  for (uint8_t i = 0; i < count && list; i++) {
    const esp_zb_zdo_neighbor_table_list_record_t& rec = list[i];
    uint8_t* item = p + pos;
    memset(item, 0, 22);
    memcpy(item + 8, rec.extended_addr, 8);
    znpWriteU16(item + 16, rec.network_addr);
    pos += 22;
  }
  ev.len = (uint8_t)pos;
  pushNativeEvent(ev);
}

static void nativeNodeDescCb(esp_zb_zdp_status_t status, uint16_t addr,
                             esp_zb_af_node_desc_t* desc, void* ctx) {
  (void)ctx;
  g_nativeRx++;
  VUESP_LOG(2, "[zigbee] node desc %04X status=%u\n", (unsigned)addr,
            (unsigned)status);
  (void)desc;
}

static void nativeLeaveCb(esp_zb_zdp_status_t status, void* ctx) {
  NativeEvent ev;
  memset(&ev, 0, sizeof(ev));
  ev.type = NE_LEAVE_DONE;
  ev.status = (uint8_t)status;
  ev.shortAddr = (uint16_t)(uintptr_t)ctx;
  pushNativeEvent(ev);
}

static void nativePermitCb(esp_zb_zdp_status_t status, void* ctx) {
  (void)ctx;
  VUESP_LOG(2, "[zigbee] permit cb status=%u\n", (unsigned)status);
}

static bool nativeApsIndicationHandler(esp_zb_apsde_data_ind_t ind) {
  if (ind.profile_id == 0 || ind.dst_endpoint == 0 || ind.src_short_addr == 0) {
    return false;
  }
  if (ind.status == 0 && ind.asdu && ind.asdu_length > 0) {
    NativeEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = NE_AF;
    ev.shortAddr = ind.src_short_addr;
    ev.cluster = ind.cluster_id;
    ev.arg = ind.src_endpoint;
    ev.status = ind.dst_endpoint;
    uint32_t len = ind.asdu_length;
    if (len > NATIVE_EVENT_DATA) len = NATIVE_EVENT_DATA;
    memcpy(ev.data, ind.asdu, len);
    ev.len = (uint8_t)len;
    g_nativeRx++;
    pushNativeEvent(ev);
  }
  return false;
}

static void processNativeEvent(const NativeEvent& ev, uint32_t now) {
  switch ((NativeEventType)ev.type) {
    case NE_ANNOUNCE:
      handleDeviceAnnounce(ev.data, ev.status != 0, ev.shortAddr, now,
                           ev.arg, true);
      break;
    case NE_LEAVE: {
      uint8_t p[13];
      memset(p, 0, sizeof(p));
      znpWriteU16(p, ev.shortAddr);
      memcpy(p + 2, ev.data, 8);
      handleDeviceLeave(p, sizeof(p), now);
      break;
    }
    case NE_LEAVE_DONE: {
      if (ev.status != 0) break;
      const int idx = findDeviceByShortInternal(ev.shortAddr);
      if (idx >= 0) {
#if VUESP_SCRIPT
        emitZigbeeLeave(g_devices[idx].shortAddr);
#endif
        removeDeviceAt(idx);
      }
      break;
    }
    case NE_PERMIT:
      if (ev.arg == 0) {
        g_permitUntilMs = 0;
      } else if (ev.arg == 0xFF) {
        g_permitUntilMs = now + 3600000u;
      } else {
        g_permitUntilMs = now + (uint32_t)ev.arg * 1000u;
      }
      break;
    case NE_READY:
      if (ev.status == 0) {
        markReady();
      } else {
        g_state = ZIGBEE_STATE_ERROR;
        g_moduleErrors++;
        g_lastError = ZIGBEE_ERR_BDB_START;
        VUESP_LOG(1, "[zigbee] network start failed\n");
      }
      break;
    case NE_ACTIVE_EP: {
      if (ev.status != 0) break;
      uint8_t p[6 + NATIVE_EVENT_DATA];
      memset(p, 0, 6);
      znpWriteU16(p, ev.shortAddr);
      p[2] = 0;
      znpWriteU16(p + 3, ev.shortAddr);
      p[5] = ev.arg;
      if (ev.arg > 0) memcpy(p + 6, ev.data, ev.arg);
      handleActiveEpRsp(p, (uint8_t)(6 + ev.arg), now);
      break;
    }
    case NE_SIMPLE_DESC: {
      uint8_t p[6 + NATIVE_EVENT_DATA];
      memset(p, 0, 6);
      znpWriteU16(p, ev.shortAddr);
      p[2] = ev.status;
      znpWriteU16(p + 3, ev.shortAddr);
      p[5] = ev.arg;
      if (ev.arg > 0) memcpy(p + 6, ev.data, ev.arg);
      handleSimpleDescRsp(p, (uint8_t)(6 + ev.arg), now);
      break;
    }
    case NE_IEEE: {
      uint8_t p[11];
      memset(p, 0, sizeof(p));
      p[0] = ev.status;
      if (ev.arg > 0) memcpy(p + 1, ev.data, 8);
      znpWriteU16(p + 9, ev.shortAddr);
      handleIeeeAddrRsp(p, sizeof(p), now);
      break;
    }
    case NE_LQI:
      if (ev.len >= 6) handleMgmtLqiRsp(ev.data, ev.len, now);
      break;
    case NE_AF: {
      uint8_t p[17 + NATIVE_EVENT_DATA];
      memset(p, 0, 17);
      znpWriteU16(p, ev.shortAddr);
      znpWriteU16(p + 2, ev.cluster);
      znpWriteU16(p + 4, ev.shortAddr);
      p[6] = ev.arg;
      p[7] = ev.status;
      p[16] = ev.len;
      if (ev.len > 0) memcpy(p + 17, ev.data, ev.len);
      handleAfIncoming(p, (uint8_t)(17 + ev.len), now);
      break;
    }
    default:
      break;
  }
}

static void loopNativeEvents(uint32_t now) {
  NativeEvent ev;
  while (popNativeEvent(ev)) processNativeEvent(ev, now);
}

extern "C" void esp_zb_app_signal_handler(esp_zb_app_signal_t* signal_struct) {
  uint32_t* p_sg_p = signal_struct->p_app_signal;
  const esp_zb_app_signal_type_t sig_type = (esp_zb_app_signal_type_t)*p_sg_p;
  const esp_err_t err_status = signal_struct->esp_err_status;
  NativeEvent ev;
  memset(&ev, 0, sizeof(ev));
  switch (sig_type) {
    case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP:
      esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION);
      break;
    case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START:
      if (err_status == ESP_OK) {
        if (esp_zb_bdb_is_factory_new()) {
          esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_FORMATION);
        } else {
          ev.type = NE_READY;
          ev.status = 0;
          pushNativeEvent(ev);
        }
      } else {
        ev.type = NE_READY;
        ev.status = 1;
        pushNativeEvent(ev);
      }
      break;
    case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:
      ev.type = NE_READY;
      ev.status = err_status == ESP_OK ? 0 : 1;
      pushNativeEvent(ev);
      break;
    case ESP_ZB_BDB_SIGNAL_FORMATION:
      ev.type = NE_READY;
      ev.status = err_status == ESP_OK ? 0 : 1;
      pushNativeEvent(ev);
      break;
    case ESP_ZB_ZDO_SIGNAL_DEVICE_ANNCE: {
      const esp_zb_zdo_signal_device_annce_params_t* p =
          (esp_zb_zdo_signal_device_annce_params_t*)
              esp_zb_app_signal_get_params(p_sg_p);
      if (!p) break;
      ev.type = NE_ANNOUNCE;
      ev.status = 1;
      ev.shortAddr = p->device_short_addr;
      ev.arg = p->capability;
      memcpy(ev.data, p->ieee_addr, 8);
      pushNativeEvent(ev);
      break;
    }
    case ESP_ZB_ZDO_SIGNAL_LEAVE_INDICATION: {
      const esp_zb_zdo_signal_leave_indication_params_t* p =
          (esp_zb_zdo_signal_leave_indication_params_t*)
              esp_zb_app_signal_get_params(p_sg_p);
      if (!p) break;
      ev.type = NE_LEAVE;
      ev.shortAddr = p->short_addr;
      memcpy(ev.data, p->device_addr, 8);
      pushNativeEvent(ev);
      break;
    }
    case ESP_ZB_NWK_SIGNAL_PERMIT_JOIN_STATUS: {
      const uint8_t* duration =
          (const uint8_t*)esp_zb_app_signal_get_params(p_sg_p);
      if (!duration) break;
      ev.type = NE_PERMIT;
      ev.arg = *duration;
      pushNativeEvent(ev);
      break;
    }
    default:
      VUESP_LOG(2, "[zigbee] signal %s status=%d\n",
                esp_zb_zdo_signal_to_string(sig_type), (int)err_status);
      break;
  }
}

static void markReady() {
  const bool wasReady = g_state == ZIGBEE_STATE_READY;
  g_state = ZIGBEE_STATE_READY;
  g_step = InitStep::Done;
  g_zdoState = ZIGBEE_ZDO_STATE_COORDINATOR;
  g_lastError = ZIGBEE_ERR_NONE;
  g_lastPoll = g_nowMs;
  if (!wasReady) {
    // Enumerate coordinator neighbors first so paired but not persisted
    // devices become known; then re-probe persisted devices.
    g_lqiPagesRequested = 1;
    enqueueMgmtLqi(0);
    for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
      ZigbeeDevice& dev = g_devices[i];
      if (!dev.used || dev.shortAddr == 0) continue;
      dev.online = 0;
      if (dev.endpointCount > 0) enqueueActiveEp(dev.shortAddr);
      if (ieeeIsZero(dev.ieee)) enqueueIeeeAddr(dev.shortAddr);
    }
  }
  VUESP_LOG(1, "[zigbee] coordinator ready, version %s\n", g_version);
}

static void failInit(uint8_t error) {
  g_state = ZIGBEE_STATE_ERROR;
  g_lastError = error;
  g_pendingType = ZIGBEE_PENDING_NONE;
  g_sreqSent = false;
  VUESP_LOG(1, "[zigbee] init error %u\n", (unsigned)error);
}

static void clearIeeeRequested(uint16_t shortAddr) {
  const int idx = findDeviceByShortInternal(shortAddr);
  if (idx >= 0) g_devices[idx].ieeeRequested = 0;
}

static void loopJobs() {
  ZigbeeJob job;
  if (!popJob(job)) return;
  g_activeJob = job;

  bool sent = false;
  uint8_t zcl[48];

  switch ((JobType)job.type) {
    case JobType::RouteDisc:
      sent = true;
      break;

    case JobType::NodeDesc: {
      esp_zb_zdo_node_desc_req_param_t req;
      memset(&req, 0, sizeof(req));
      req.dst_nwk_addr = job.shortAddr;
      if (nativeStackLock()) {
        esp_zb_zdo_node_desc_req(&req, nativeNodeDescCb,
                                 (void*)(uintptr_t)job.shortAddr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::ActiveEp: {
      esp_zb_zdo_active_ep_req_param_t req;
      memset(&req, 0, sizeof(req));
      req.addr_of_interest = job.shortAddr;
      if (nativeStackLock()) {
        esp_zb_zdo_active_ep_req(&req, nativeActiveEpCb,
                                 (void*)(uintptr_t)job.shortAddr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::SimpleDesc: {
      esp_zb_zdo_simple_desc_req_param_t req;
      memset(&req, 0, sizeof(req));
      req.addr_of_interest = job.shortAddr;
      req.endpoint = job.endpoint;
      if (nativeStackLock()) {
        esp_zb_zdo_simple_desc_req(&req, nativeSimpleDescCb,
                                   (void*)(uintptr_t)job.shortAddr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::IeeeAddr: {
      esp_zb_zdo_ieee_addr_req_param_t req;
      memset(&req, 0, sizeof(req));
      req.dst_nwk_addr = job.shortAddr;
      req.addr_of_interest = job.shortAddr;
      req.request_type = 0;
      req.start_index = 0;
      if (nativeStackLock()) {
        esp_zb_zdo_ieee_addr_req(&req, nativeIeeeCb,
                                 (void*)(uintptr_t)job.shortAddr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::MgmtLqi: {
      esp_zb_zdo_mgmt_lqi_req_param_t req;
      memset(&req, 0, sizeof(req));
      req.start_index = job.arg;
      req.dst_addr = 0;
      if (nativeStackLock()) {
        esp_zb_zdo_mgmt_lqi_req(&req, nativeLqiCb, nullptr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::ReadAttr: {
      const uint8_t tsn = nextTsn();
      const size_t zclLen = zclBuildReadAttributes(
          zcl, sizeof(zcl), tsn, job.attrs, job.count);
      if (zclLen == 0) {
        g_moduleErrors++;
        break;
      }
      sent = sendAfDataReq(job.shortAddr, job.endpoint, job.cluster, tsn, zcl,
                           (uint8_t)zclLen);
      break;
    }

    case JobType::OnOff: {
      const uint8_t tsn = nextTsn();
      const size_t zclLen = zclBuildOnOff(zcl, sizeof(zcl), tsn, job.arg);
      if (zclLen == 0) {
        g_moduleErrors++;
        break;
      }
      sent = sendAfDataReq(job.shortAddr, job.endpoint, ZCL_CLUSTER_ON_OFF, tsn,
                           zcl, (uint8_t)zclLen);
      break;
    }

    case JobType::Level: {
      const uint8_t tsn = nextTsn();
      const size_t zclLen = zclBuildLevelMoveToLevelWithOnOff(
          zcl, sizeof(zcl), tsn, job.arg, job.extra);
      if (zclLen == 0) {
        g_moduleErrors++;
        break;
      }
      sent = sendAfDataReq(job.shortAddr, job.endpoint, ZCL_CLUSTER_LEVEL, tsn,
                           zcl, (uint8_t)zclLen);
      break;
    }

    case JobType::ZoneEnrollResp: {
      const uint8_t tsn = nextTsn();
      const size_t zclLen = zclBuildZoneEnrollResponse(
          zcl, sizeof(zcl), tsn, job.arg, job.zoneId);
      if (zclLen == 0) {
        g_moduleErrors++;
        break;
      }
      sent = sendAfDataReq(job.shortAddr, job.endpoint, ZCL_CLUSTER_IAS_ZONE,
                           tsn, zcl, (uint8_t)zclLen);
      break;
    }

    case JobType::PermitJoin: {
      if (nativeStackLock()) {
        esp_err_t err = ESP_OK;
        if (job.extra == 0) {
          err = esp_zb_bdb_close_network();
        } else {
          err = esp_zb_bdb_open_network(job.extra);
        }
        nativeStackUnlock();
        if (err == ESP_OK) {
          sent = true;
          if (job.extra == 0) {
            g_permitUntilMs = 0;
          } else if (job.extra == 0xFF) {
            g_permitUntilMs = g_nowMs + 3600000u;
          } else {
            g_permitUntilMs = g_nowMs + (uint32_t)job.extra * 1000u;
          }
          VUESP_LOG(2, "[zigbee] permit join %u s\n", (unsigned)job.extra);
        }
      }
      break;
    }

    case JobType::MgmtLeave: {
      esp_zb_zdo_mgmt_leave_req_param_t req;
      memset(&req, 0, sizeof(req));
      memcpy(req.device_address, job.ieee, 8);
      req.dst_nwk_addr = job.shortAddr;
      req.remove_children = 1;
      req.rejoin = 0;
      if (nativeStackLock()) {
        esp_zb_zdo_device_leave_req(&req, nativeLeaveCb,
                                    (void*)(uintptr_t)job.shortAddr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::SecDeviceRemove:
      sent = true;
      break;

    case JobType::ExtSecApsRemove:
      sent = true;
      break;

    case JobType::Bind: {
      esp_zb_zdo_bind_req_param_t req;
      memset(&req, 0, sizeof(req));
      memcpy(req.src_address, job.ieee, 8);
      req.src_endp = job.endpoint;
      req.cluster_id = job.cluster;
      req.dst_addr_mode = ESP_ZB_ZDO_BIND_DST_ADDR_MODE_64_BIT_EXTENDED;
      esp_zb_ieee_addr_t coord;
      memset(coord, 0, sizeof(coord));
      esp_zb_get_long_address(coord);
      memcpy(req.dst_address_u.addr_long, coord, 8);
      req.dst_endp = ZIGBEE_ENDPOINT;
      req.req_dst_addr = job.shortAddr;
      if (nativeStackLock()) {
        esp_zb_zdo_device_bind_req(&req, nullptr, nullptr);
        nativeStackUnlock();
        sent = true;
      }
      break;
    }

    case JobType::ConfigReport: {
      const uint8_t tsn = nextTsn();
      const size_t zclLen = zclBuildConfigureReporting(
          zcl, sizeof(zcl), tsn, job.attr, job.attrType, job.minInterval,
          job.maxInterval, job.reportable, job.manufacturerCode,
          (job.flags & 0x01) != 0);
      if (zclLen == 0) {
        g_moduleErrors++;
        break;
      }
      sent = sendAfDataReq(job.shortAddr, job.endpoint, job.cluster, tsn, zcl,
                           (uint8_t)zclLen);
      break;
    }

    case JobType::RawCmd: {
      const uint8_t tsn = nextTsn();
      size_t pos = zclEncodeHeader(zcl, sizeof(zcl), job.frameControl,
                                   job.manufacturerCode, tsn, job.arg);
      if (pos == 0 || job.payloadLen > sizeof(job.payload) ||
          pos + job.payloadLen > sizeof(zcl)) {
        g_moduleErrors++;
        break;
      }
      if (job.payloadLen > 0) {
        memcpy(zcl + pos, job.payload, job.payloadLen);
        pos += job.payloadLen;
      }
      sent = sendAfDataReq(job.shortAddr, job.endpoint, job.cluster, tsn, zcl,
                           (uint8_t)pos);
      break;
    }

    default:
      break;
  }

  if (!sent) {
    VUESP_LOG(3, "[zigbee] job %u not sent\n", (unsigned)job.type);
  }
}

static bool parseDecimalU16(const char* text, uint16_t& out) {
  if (!text || !*text) return false;
  uint32_t value = 0;
  for (const char* p = text; *p; p++) {
    if (*p < '0' || *p > '9') return false;
    value = value * 10u + (uint32_t)(*p - '0');
    if (value > 0xFFFFu) return false;
  }
  out = (uint16_t)value;
  return true;
}

static uint8_t splitStoreFields(char* cursor, char** fields,
                                uint8_t maxFields) {
  uint8_t count = 0;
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

static bool parseCsvU16(const char* text, uint16_t* out, uint8_t maxCount,
                        uint8_t& outCount) {
  outCount = 0;
  if (!text || !*text) return true;
  const char* p = text;
  while (*p) {
    uint32_t value = 0;
    uint8_t digits = 0;
    while (*p && *p != ',') {
      if (*p < '0' || *p > '9') return false;
      value = value * 10u + (uint32_t)(*p - '0');
      if (value > 0xFFFFu) return false;
      digits++;
      p++;
    }
    if (digits == 0) return false;
    if (outCount < maxCount) out[outCount++] = (uint16_t)value;
    if (*p == ',') {
      p++;
      if (*p == '\0') return false;
    }
  }
  return true;
}

static bool parseHexBytes(const char* text, uint8_t* out, uint8_t len) {
  if (!text || !out || len > ZIGBEE_ATTR_RAW_BYTES) return false;
  if (strlen(text) != (size_t)len * 2u) return false;
  for (uint8_t i = 0; i < len; i++) {
    const int hi = hexValue(text[i * 2]);
    const int lo = hexValue(text[i * 2 + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)((hi << 4) | lo);
  }
  return true;
}

static ZigbeeDevice* findRestoredDevice(const uint8_t* ieee,
                                        uint16_t shortAddr) {
  if (!ieeeIsZero(ieee)) {
    const int idx = findDeviceByIeeeInternal(ieee);
    if (idx >= 0) return &g_devices[idx];
  }
  if (shortAddr != 0) {
    const int idx = findDeviceByShortInternal(shortAddr);
    if (idx >= 0) {
      ZigbeeDevice& dev = g_devices[idx];
      if (ieeeIsZero(ieee) || ieeeIsZero(dev.ieee) ||
          memcmp(dev.ieee, ieee, 8) == 0) {
        return &dev;
      }
    }
  }
  return nullptr;
}

static ZigbeeDevice* restoreDevice(const uint8_t* ieee, uint16_t shortAddr) {
  int found = -1;
  if (!ieeeIsZero(ieee)) {
    found = findDeviceByIeeeInternal(ieee);
    if (found < 0 && shortAddr != 0) {
      const int byShort = findDeviceByShortInternal(shortAddr);
      if (byShort >= 0 && ieeeIsZero(g_devices[byShort].ieee)) {
        found = byShort;
      }
    }
  } else if (shortAddr != 0) {
    for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
      if (g_devices[i].used && ieeeIsZero(g_devices[i].ieee) &&
          g_devices[i].shortAddr == shortAddr) {
        found = (int)i;
        break;
      }
    }
  }
  if (found >= 0) {
    ZigbeeDevice& dev = g_devices[found];
    if (!ieeeIsZero(ieee)) memcpy(dev.ieee, ieee, 8);
    dev.shortAddr = shortAddr;
    dev.online = 0;
    dev.lastSeen = 0;
    dev.ieeeRequested = 0;
    memset(dev.gestures, 0, sizeof(dev.gestures));
    dev.lastTsnAt = 0;
    dev.lastTsnCluster = 0;
    dev.lastTsnCommand = 0;
    dev.lastTsn = 0;
    dev.lastTsnValid = 0;
    return &dev;
  }
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used) continue;
    ZigbeeDevice& dev = g_devices[i];
    resetDevice(dev);
    if (!ieeeIsZero(ieee)) memcpy(dev.ieee, ieee, 8);
    dev.shortAddr = shortAddr;
    dev.online = 0;
    dev.lastSeen = 0;
    dev.ieeeRequested = 0;
    return &dev;
  }
  return nullptr;
}

static void processStoreLine(char* line) {
  if (!line || line[0] == '\0') return;

  if (line[0] == 'D' && line[1] == '|') {
    char* fields[5];
    char* cursor = line + 2;
    uint8_t count = 0;
    while (count < 5 && cursor) {
      fields[count++] = cursor;
      char* sep = strchr(cursor, '|');
      if (sep) {
        *sep = '\0';
        cursor = sep + 1;
      } else {
        cursor = nullptr;
      }
    }
    if (count < 5) return;

    uint8_t ieee[8];
    if (!zigbeeParseIeeeHex(fields[0], ieee)) return;
    uint16_t shortAddr = 0;
    if (!parseDecimalU16(fields[1], shortAddr)) return;
    if (ieeeIsZero(ieee) && shortAddr == 0) return;
    ZigbeeDevice* dev = restoreDevice(ieee, shortAddr);
    if (!dev) return;
    copyTextCString(dev->name, sizeof(dev->name), fields[2]);
    copyTextCString(dev->manufacturer, sizeof(dev->manufacturer), fields[3]);
    copyTextCString(dev->model, sizeof(dev->model), fields[4]);
    return;
  }

  if (line[0] == 'E' && line[1] == '|') {
    char* fields[7];
    if (splitStoreFields(line + 2, fields, 7) < 7) return;
    uint8_t ieee[8];
    if (!zigbeeParseIeeeHex(fields[0], ieee)) return;
    uint16_t shortAddr = 0;
    uint16_t endpoint = 0;
    uint16_t profile = 0;
    uint16_t deviceId = 0;
    if (!parseDecimalU16(fields[1], shortAddr) ||
        !parseDecimalU16(fields[2], endpoint) || endpoint == 0 ||
        endpoint > 255u || !parseDecimalU16(fields[3], profile) ||
        !parseDecimalU16(fields[4], deviceId)) {
      return;
    }
    ZigbeeDevice* dev = findRestoredDevice(ieee, shortAddr);
    if (!dev) return;
    ZigbeeEndpoint epData;
    memset(&epData, 0, sizeof(epData));
    epData.endpoint = (uint8_t)endpoint;
    epData.profile = profile;
    epData.deviceId = deviceId;
    uint8_t inCount = 0;
    uint8_t outCount = 0;
    if (!parseCsvU16(fields[5], epData.inClusters, ZIGBEE_MAX_IN_CLUSTERS,
                     inCount) ||
        !parseCsvU16(fields[6], epData.outClusters, ZIGBEE_MAX_OUT_CLUSTERS,
                     outCount)) {
      return;
    }
    epData.inCount = inCount;
    epData.outCount = outCount;
    uint8_t epIndex = 0xFF;
    for (uint8_t i = 0; i < dev->endpointCount && i < ZIGBEE_MAX_ENDPOINTS;
         i++) {
      if (dev->endpoints[i].endpoint == epData.endpoint) {
        epIndex = i;
        break;
      }
    }
    if (epIndex == 0xFF) {
      if (dev->endpointCount >= ZIGBEE_MAX_ENDPOINTS) return;
      epIndex = dev->endpointCount++;
    }
    dev->endpoints[epIndex] = epData;
    return;
  }

  if (line[0] == 'A' && line[1] == '|') {
    char* fields[7];
    if (splitStoreFields(line + 2, fields, 7) < 7) return;
    uint8_t ieee[8];
    if (!zigbeeParseIeeeHex(fields[0], ieee)) return;
    uint16_t shortAddr = 0;
    uint16_t cluster = 0;
    uint16_t attr = 0;
    uint16_t type = 0;
    uint16_t len = 0;
    if (!parseDecimalU16(fields[1], shortAddr) ||
        !parseDecimalU16(fields[2], cluster) ||
        !parseDecimalU16(fields[3], attr) ||
        !parseDecimalU16(fields[4], type) || type > 255u ||
        !parseDecimalU16(fields[5], len) || len > ZIGBEE_ATTR_RAW_BYTES) {
      return;
    }
    uint8_t raw[ZIGBEE_ATTR_RAW_BYTES];
    memset(raw, 0, sizeof(raw));
    if (!parseHexBytes(fields[6], raw, (uint8_t)len)) return;
    ZigbeeDevice* dev = findRestoredDevice(ieee, shortAddr);
    if (!dev) return;
    int idx = findAttrIndex(*dev, cluster, attr);
    if (idx < 0) {
      if (dev->attrCount >= ZIGBEE_MAX_ATTRS) return;
      idx = (int)dev->attrCount++;
    }
    ZigbeeAttr& item = dev->attrs[idx];
    item.cluster = cluster;
    item.attr = attr;
    item.type = (uint8_t)type;
    item.len = (uint8_t)len;
    item.valid = 1;
    item.updated = 0;
    memset(item.raw, 0, sizeof(item.raw));
    if (len > 0) memcpy(item.raw, raw, len);
    return;
  }

  // Legacy name-only line: <ieee_hex>\t<name>\t<short>.
  char* tab1 = strchr(line, '\t');
  if (!tab1) return;
  *tab1 = '\0';
  char* name = tab1 + 1;
  char* tab2 = strchr(name, '\t');
  uint16_t shortAddr = 0;
  if (tab2) {
    *tab2 = '\0';
    if (!parseDecimalU16(tab2 + 1, shortAddr)) return;
  }
  uint8_t ieee[8];
  if (!zigbeeParseIeeeHex(line, ieee) || ieeeIsZero(ieee)) return;
  ZigbeeDevice* dev = restoreDevice(ieee, shortAddr);
  if (!dev) return;
  if (name[0] != '\0') {
    copyTextCString(dev->name, sizeof(dev->name), name);
  }
}

static void loadDevices() {
  if (!g_devices) return;
  File file = LittleFS.open(kStorePath, "r");
  if (!file) return;

  char line[224];
  size_t pos = 0;
  while (file.available() > 0) {
    const int ch = file.read();
    if (ch < 0) break;
    if (ch == '\r') continue;
    if (ch == '\n') {
      line[pos] = '\0';
      pos = 0;
      processStoreLine(line);
      continue;
    }
    if (pos < sizeof(line) - 1) line[pos++] = (char)ch;
  }
  if (pos > 0) {
    line[pos] = '\0';
    processStoreLine(line);
  }
  file.close();
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used) applyProfileToDevice(g_devices[i]);
  }
}

static void sanitizeStoreText(const char* src, char* out, size_t capacity) {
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

static void formatCsvU16(const uint16_t* values, uint8_t count, char* out,
                         size_t capacity) {
  if (!out || capacity == 0) return;
  out[0] = '\0';
  size_t pos = 0;
  for (uint8_t i = 0; i < count; i++) {
    char tmp[8];
    const int n = snprintf(tmp, sizeof(tmp), "%u", (unsigned)values[i]);
    if (n <= 0) continue;
    if (i > 0 && pos + 1 < capacity) out[pos++] = ',';
    if (pos + (size_t)n < capacity) {
      memcpy(out + pos, tmp, (size_t)n);
      pos += (size_t)n;
    }
  }
  out[pos] = '\0';
}

static void bytesToStoreHex(const uint8_t* data, uint8_t len, char* out) {
  static const char kHex[] = "0123456789ABCDEF";
  for (uint8_t i = 0; i < len; i++) {
    out[i * 2] = kHex[(data[i] >> 4) & 0x0F];
    out[i * 2 + 1] = kHex[data[i] & 0x0F];
  }
  out[len * 2] = '\0';
}

static void saveDevices() {
  if (!g_devices) return;
  portENTER_CRITICAL(&g_storeMux);
  g_devicesDirty = false;
  portEXIT_CRITICAL(&g_storeMux);

  File file = LittleFS.open(kStoreTmpPath, "w");
  if (!file) {
    markDevicesDirty();
    return;
  }

  // D lines: device identity and text fields.
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    uint8_t ieee[8];
    uint16_t shortAddr;
    char name[ZIGBEE_NAME_LEN];
    char manufacturer[ZIGBEE_NAME_LEN];
    char model[ZIGBEE_NAME_LEN];
    portENTER_CRITICAL(&g_storeMux);
    const bool used = g_devices[i].used != 0;
    memcpy(ieee, g_devices[i].ieee, 8);
    shortAddr = g_devices[i].shortAddr;
    memcpy(name, g_devices[i].name, ZIGBEE_NAME_LEN);
    memcpy(manufacturer, g_devices[i].manufacturer, ZIGBEE_NAME_LEN);
    memcpy(model, g_devices[i].model, ZIGBEE_NAME_LEN);
    portEXIT_CRITICAL(&g_storeMux);
    if (!used) continue;
    if (shortAddr == 0 && ieeeIsZero(ieee)) continue;

    name[ZIGBEE_NAME_LEN - 1] = '\0';
    manufacturer[ZIGBEE_NAME_LEN - 1] = '\0';
    model[ZIGBEE_NAME_LEN - 1] = '\0';
    char cleanName[ZIGBEE_NAME_LEN];
    char cleanManufacturer[ZIGBEE_NAME_LEN];
    char cleanModel[ZIGBEE_NAME_LEN];
    sanitizeStoreText(name, cleanName, sizeof(cleanName));
    sanitizeStoreText(manufacturer, cleanManufacturer,
                      sizeof(cleanManufacturer));
    sanitizeStoreText(model, cleanModel, sizeof(cleanModel));

    char hex[17];
    zigbeeFormatIeeeHex(ieee, hex);
    file.printf("D|%s|%u|%s|%s|%s\n", hex, (unsigned)shortAddr, cleanName,
                cleanManufacturer, cleanModel);
  }

  // E lines: cached endpoints and cluster lists.
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    ZigbeeDevice& dev = g_devices[i];
    if (!dev.used) continue;
    if (dev.shortAddr == 0 && ieeeIsZero(dev.ieee)) continue;
    char hex[17];
    zigbeeFormatIeeeHex(dev.ieee, hex);
    const uint8_t epCount = dev.endpointCount > ZIGBEE_MAX_ENDPOINTS
                                ? ZIGBEE_MAX_ENDPOINTS
                                : dev.endpointCount;
    for (uint8_t e = 0; e < epCount; e++) {
      const ZigbeeEndpoint& ep = dev.endpoints[e];
      if (ep.endpoint == 0) continue;
      const uint8_t inCount =
          ep.inCount > ZIGBEE_MAX_IN_CLUSTERS ? ZIGBEE_MAX_IN_CLUSTERS
                                              : ep.inCount;
      const uint8_t outCount =
          ep.outCount > ZIGBEE_MAX_OUT_CLUSTERS ? ZIGBEE_MAX_OUT_CLUSTERS
                                                : ep.outCount;
      char inCsv[80];
      char outCsv[48];
      formatCsvU16(ep.inClusters, inCount, inCsv, sizeof(inCsv));
      formatCsvU16(ep.outClusters, outCount, outCsv, sizeof(outCsv));
      file.printf("E|%s|%u|%u|%u|%u|%s|%s\n", hex,
                  (unsigned)dev.shortAddr, (unsigned)ep.endpoint,
                  (unsigned)ep.profile, (unsigned)ep.deviceId, inCsv, outCsv);
    }
  }

  // A lines: cached valid attributes.
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    ZigbeeDevice& dev = g_devices[i];
    if (!dev.used) continue;
    if (dev.shortAddr == 0 && ieeeIsZero(dev.ieee)) continue;
    char hex[17];
    zigbeeFormatIeeeHex(dev.ieee, hex);
    const uint8_t attrCount =
        dev.attrCount > ZIGBEE_MAX_ATTRS ? ZIGBEE_MAX_ATTRS : dev.attrCount;
    for (uint8_t a = 0; a < attrCount; a++) {
      const ZigbeeAttr& item = dev.attrs[a];
      if (!item.valid) continue;
      const uint8_t rawLen = item.len > ZIGBEE_ATTR_RAW_BYTES
                                 ? (uint8_t)ZIGBEE_ATTR_RAW_BYTES
                                 : item.len;
      char rawHex[ZIGBEE_ATTR_RAW_BYTES * 2 + 1];
      bytesToStoreHex(item.raw, rawLen, rawHex);
      file.printf("A|%s|%u|%u|%u|%u|%u|%s\n", hex,
                  (unsigned)dev.shortAddr, (unsigned)item.cluster,
                  (unsigned)item.attr, (unsigned)item.type,
                  (unsigned)rawLen, rawHex);
    }
  }
  file.close();

  LittleFS.remove(kStorePath);
  if (!LittleFS.rename(kStoreTmpPath, kStorePath)) {
    VUESP_LOG(1, "[zigbee] device store rename failed\n");
    LittleFS.remove(kStoreTmpPath);
  }
}

static void loopHousekeeping(uint32_t now) {
  if (g_devices) {
    for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
      ZigbeeDevice& dev = g_devices[i];
      if (!dev.used) continue;
      bool pendingDown = false;
      for (uint8_t g = 0; g < ZIGBEE_PROFILE_MAX_GESTURES; g++) {
        if (dev.gestures[g].down && !dev.gestures[g].hold) {
          pendingDown = true;
          break;
        }
      }
      if (!pendingDown || !dev.profileApplied) continue;
      ZigbeeProfile profile;
      if (!zigbeeProfileLoadFor(dev.manufacturer, dev.model, profile)) {
        continue;
      }
      const uint8_t count = profile.gestureCount > ZIGBEE_PROFILE_MAX_GESTURES
                                ? ZIGBEE_PROFILE_MAX_GESTURES
                                : profile.gestureCount;
      for (uint8_t g = 0; g < count; g++) {
        const ZigbeeGestureDef& def = profile.gestures[g];
        if (def.kind != ZIGBEEGESTURE_PRESS_RELEASE || def.holdMs == 0) {
          continue;
        }
        ZigbeeGestureState& state = dev.gestures[g];
        if (state.down && !state.hold &&
            (uint32_t)(now - state.downAt) >= def.holdMs) {
          state.hold = 1;
          emitGestureAction(dev, profile, def.holdActionId, 0, now);
        }
      }
    }
  }

  if (g_state == ZIGBEE_STATE_READY &&
      (uint32_t)(now - g_lastPoll) >= kPollIntervalMs) {
    g_lastPoll = now;
    if (jobQueueSize() < 24) {
      for (uint8_t attempt = 0; attempt < ZIGBEE_MAX_DEVICES; attempt++) {
        const uint8_t idx =
            (uint8_t)((g_pollCursor + attempt) % ZIGBEE_MAX_DEVICES);
        ZigbeeDevice& dev = g_devices[idx];
        if (!dev.used || !dev.online || dev.endpointCount == 0) continue;
        g_pollCursor = (uint8_t)((idx + 1) % ZIGBEE_MAX_DEVICES);
        enqueueReadsForDevice(dev, 32);
        break;
      }
    }
  }

  if (g_state == ZIGBEE_STATE_READY &&
      (uint32_t)(now - g_lastProfileRetry) >= 500) {
    g_lastProfileRetry = now;
    if (g_devices && jobQueueSize() < ZIGBEE_PROFILE_QUEUE_LIMIT) {
      for (uint8_t attempt = 0; attempt < ZIGBEE_MAX_DEVICES; attempt++) {
        const uint8_t idx =
            (uint8_t)((g_profileRetryCursor + attempt) % ZIGBEE_MAX_DEVICES);
        ZigbeeDevice& dev = g_devices[idx];
        if (!dev.used || !dev.online || !dev.profileApplied ||
            dev.profileConfigured || dev.shortAddr == 0) {
          continue;
        }
        if (ieeeIsZero(dev.ieee) && dev.ieeeRequested) continue;
        g_profileRetryCursor = (uint8_t)((idx + 1) % ZIGBEE_MAX_DEVICES);
        maybeScheduleProfileJobs(dev);
        break;
      }
    }
  }

  if (g_probe.active) {
    const int idx = findDeviceByShortInternal(g_probe.shortAddr);
    if (idx < 0 || !g_devices) {
      g_probe.active = 0;
    } else {
      ZigbeeDevice& dev = g_devices[idx];
      if (dev.model[0] != '\0' &&
          (dev.endpointCount > 0 || deviceHasGestures(dev))) {
        g_probe.active = 0;
      } else if ((int32_t)(now - g_probe.nextAt) >= 0) {
        if (jobQueueSize() >= 40) {
          g_probe.nextAt = now + 200;
        } else {
          if (g_probe.attempts < 2) enqueueNodeDesc(g_probe.shortAddr);
          enqueueActiveEp(g_probe.shortAddr);
          enqueueBasicReads(g_probe.shortAddr);
          g_probe.attempts++;
          g_probe.nextAt = now + 900;
          if (g_probe.attempts >= 15) g_probe.active = 0;
        }
      }
    }
  }

  if (g_devicesDirty && (uint32_t)(now - g_lastDevicesSave) >= kStoreSaveDelayMs) {
    g_lastDevicesSave = now;
    saveDevices();
  }
}

static void nativeZigbeeTask(void* param) {
  (void)param;
  esp_zb_bdb_set_scan_duration(3);
  ESP_ERROR_CHECK(esp_zb_start(false));
  esp_zb_stack_main_loop();
}

static bool startNativeStack() {
  esp_zb_platform_config_t platform;
  memset(&platform, 0, sizeof(platform));
  platform.radio_config.radio_mode = ZB_RADIO_MODE_NATIVE;
  platform.host_config.host_connection_mode = ZB_HOST_CONNECTION_MODE_NONE;
  if (esp_zb_platform_config(&platform) != ESP_OK) {
    VUESP_LOG(1, "[zigbee] platform config failed\n");
    return false;
  }

  esp_zb_cfg_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.esp_zb_role = ESP_ZB_DEVICE_TYPE_COORDINATOR;
  cfg.install_code_policy = false;
  cfg.nwk_cfg.zczr_cfg.max_children = 10;
  esp_zb_init(&cfg);

  esp_zb_ep_list_t* ep_list = esp_zb_ep_list_create();
  esp_zb_cluster_list_t* clusters = esp_zb_zcl_cluster_list_create();
  esp_zb_basic_cluster_cfg_t basicCfg;
  basicCfg.zcl_version = 3;
  basicCfg.power_source = 1;
  esp_zb_cluster_list_add_basic_cluster(
      clusters, esp_zb_basic_cluster_create(&basicCfg),
      ESP_ZB_ZCL_CLUSTER_SERVER_ROLE);
  esp_zb_cluster_list_add_identify_cluster(
      clusters, esp_zb_identify_cluster_create(nullptr),
      ESP_ZB_ZCL_CLUSTER_SERVER_ROLE);
  esp_zb_cluster_list_add_custom_cluster(
      clusters, esp_zb_zcl_attr_list_create(ZCL_CLUSTER_TUYA),
      ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE);
  esp_zb_endpoint_config_t epCfg;
  memset(&epCfg, 0, sizeof(epCfg));
  epCfg.endpoint = ZIGBEE_ENDPOINT;
  epCfg.app_profile_id = ZIGBEE_PROFILE_HA;
  epCfg.app_device_id = ZIGBEE_DEVICE_ID;
  epCfg.app_device_version = 1;
  esp_zb_ep_list_add_ep(ep_list, clusters, epCfg);
  if (esp_zb_device_register(ep_list) != ESP_OK) {
    VUESP_LOG(1, "[zigbee] device register failed\n");
    return false;
  }

  esp_zb_aps_data_indication_handler_register(nativeApsIndicationHandler);
  esp_zb_set_primary_network_channel_set(kChannelMask);
  esp_zb_nvram_erase_at_start(false);

  const char* version = esp_zb_get_version_string();
  if (version) {
    strncpy(g_version, version, sizeof(g_version) - 1);
    g_version[sizeof(g_version) - 1] = '\0';
  }
  if (xTaskCreate(nativeZigbeeTask, "zigbee_native", 8192, nullptr, 5,
                  nullptr) != pdPASS) {
    VUESP_LOG(1, "[zigbee] task create failed\n");
    return false;
  }
  return true;
}

static void enableWifiI154Coex() {
#if CONFIG_ESP_COEX_SW_COEXIST_ENABLE && CONFIG_SOC_IEEE802154_SUPPORTED
  const esp_err_t err = esp_coex_wifi_i154_enable();
  if (err != ESP_OK) {
    VUESP_LOG(2, "[zigbee] coex wifi/i154 enable failed: %d\n", err);
  }
#endif
}

static void preferWifiCoex() {
  const esp_err_t err = esp_coex_preference_set(ESP_COEX_PREFER_WIFI);
  if (err != ESP_OK) VUESP_LOG(2, "[zigbee] coex prefer wifi failed: %d\n", err);
}

void setupZigbee() {
  g_modeConfig.key = 0;
  g_modeConfig.mode = ZIGBEE_MODE_NATIVE;
  g_modeConfig.port = ZIGBEE_BRIDGE_DEFAULT_PORT;
  g_activeMode = ZIGBEE_MODE_NATIVE;
  g_activePort = ZIGBEE_BRIDGE_DEFAULT_PORT;
  g_restartRequired = false;

  g_jobHead = 0;
  g_jobTail = 0;
  g_devicesDirty = false;
  g_state = ZIGBEE_STATE_INIT;
  g_zdoState = 0;
  g_version[0] = '\0';
  g_permitUntilMs = 0;
  g_moduleErrors = 0;
  g_lastError = ZIGBEE_ERR_NONE;
  g_step = InitStep::Done;
  g_pendingType = ZIGBEE_PENDING_NONE;
  g_sreqSent = false;
  g_retryAt = 0;
  g_stepRetryAt = 0;
  g_stepDeadline = 0;
  g_tsn = 0;
  g_pollCursor = 0;
  g_lqiPagesRequested = 0;
  g_lastProfileRetry = 0;
  g_profileRetryCursor = 0;
  g_resetPending = false;
  g_clearStartupOption = false;
  g_commissioningSeen = false;
  g_commissioningStatus = 0xFF;
  memset(g_rawFrames, 0, sizeof(g_rawFrames));
  g_rawHead = 0;
  g_rawCount = 0;
  memset(g_actions, 0, sizeof(g_actions));
  g_actionHead = 0;
  g_actionCount = 0;
  g_nowMs = millis();
  g_lastDevicesSave = g_nowMs;

#if VUESP_SCRIPT
  bytecodeService.vm().registerFunction(9, zigbeePermitHandler);
  bytecodeService.vm().registerFunction(10, zigbeeCmdHandler);
  bytecodeService.vm().registerFunction(11, zigbeeReadHandler);
  bytecodeService.vm().registerFunction(12, zigbeeCountHandler);
  bytecodeService.vm().registerFunction(17, zigbeeValueHandler);
  bytecodeService.vm().registerFunction(18, zigbeeRawHandler);
#endif

  if (!g_devices) {
    g_devices =
        (ZigbeeDevice*)calloc(ZIGBEE_MAX_DEVICES, sizeof(ZigbeeDevice));
    if (!g_devices) {
      VUESP_LOG(1, "[zigbee] device table allocation failed\n");
      return;
    }
  }
  memset(g_devices, 0, ZIGBEE_MAX_DEVICES * sizeof(ZigbeeDevice));

  zigbeeProfilesBegin();
  loadDevices();

  enableWifiI154Coex();
  preferWifiCoex();
  if (!startNativeStack()) {
    g_state = ZIGBEE_STATE_ERROR;
    g_lastError = ZIGBEE_ERR_BDB_START;
    return;
  }
  preferWifiCoex();
}

void loopZigbee(uint32_t now) {
  g_nowMs = now;
  loopNativeEvents(now);

  if (g_resetPending) {
    g_resetPending = false;
    portENTER_CRITICAL(&g_jobMux);
    g_jobHead = 0;
    g_jobTail = 0;
    portEXIT_CRITICAL(&g_jobMux);
    if (g_devices) {
      memset(g_devices, 0, ZIGBEE_MAX_DEVICES * sizeof(ZigbeeDevice));
      saveDevices();
    }
    g_permitUntilMs = 0;
    VUESP_LOG(1, "[zigbee] factory reset coordinator network\n");
    esp_zb_factory_reset();
    g_state = ZIGBEE_STATE_INIT;
    g_zdoState = 0;
    g_lastError = ZIGBEE_ERR_NONE;
  }

  if (g_state == ZIGBEE_STATE_READY) {
    loopJobs();
  }

  loopHousekeeping(now);
}

bool zigbeeBridgeMode() { return false; }

const char* zigbeeModeName() { return "native"; }

uint16_t zigbeeBridgePort() { return 0; }

bool zigbeeBridgeClientConnected() { return false; }

const char* zigbeeBridgeClientIp() { return ""; }

uint8_t zigbeeConfigMode() { return ZIGBEE_MODE_NATIVE; }

uint16_t zigbeeConfigPort() { return 0; }

bool zigbeeRestartRequired() { return false; }

bool zigbeeSetConfig(uint8_t mode, uint16_t port) {
  (void)port;
  return mode == ZIGBEE_MODE_NATIVE;
}

bool zigbeeSetMode(uint8_t mode) { return mode == ZIGBEE_MODE_NATIVE; }

bool zigbeeSetPort(uint16_t port) {
  (void)port;
  return true;
}

uint8_t zigbeeState() { return g_state; }

const char* zigbeeStateName() {
  switch (g_state) {
    case ZIGBEE_STATE_STARTING:
      return "starting";
    case ZIGBEE_STATE_READY:
      return "ready";
    case ZIGBEE_STATE_ERROR:
      return "error";
    default:
      return "init";
  }
}

bool zigbeeReady() { return g_state == ZIGBEE_STATE_READY; }

uint8_t zigbeeZdoState() { return g_zdoState; }

const char* zigbeeVersion() { return g_version; }

uint16_t zigbeePermitRemaining() {
  const uint32_t now = millis();
  const int32_t left = (int32_t)(g_permitUntilMs - now);
  if (left <= 0) return 0;
  uint32_t seconds = ((uint32_t)left + 999u) / 1000u;
  if (seconds > 254u) seconds = 254u;
  return (uint16_t)seconds;
}

uint32_t zigbeeTxCount() { return g_nativeTx; }

uint32_t zigbeeRxCount() { return g_nativeRx; }

uint32_t zigbeeErrorCount() { return g_nativeErrors + g_moduleErrors; }

uint8_t zigbeeLastError() { return g_lastError; }

uint8_t zigbeeDeviceCount() {
  if (!g_devices) return 0;
  uint8_t count = 0;
  for (uint8_t i = 0; i < ZIGBEE_MAX_DEVICES; i++) {
    if (g_devices[i].used) count++;
  }
  return count;
}

const ZigbeeDevice* zigbeeDeviceAt(uint8_t index) {
  if (!g_devices || index >= ZIGBEE_MAX_DEVICES) return nullptr;
  if (!g_devices[index].used) return nullptr;
  return &g_devices[index];
}

int zigbeeFindDeviceByShort(uint16_t shortAddr) {
  return findDeviceByShortInternal(shortAddr);
}

int zigbeeFindDeviceByIeeeHex(const char* ieeeHex) {
  uint8_t ieee[8];
  if (!zigbeeParseIeeeHex(ieeeHex, ieee)) return -1;
  return findDeviceByIeeeInternal(ieee);
}

bool zigbeePermitJoin(uint8_t seconds) {
  if (g_state != ZIGBEE_STATE_READY) return false;
  if (seconds > 254) return false;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::PermitJoin;
  job.extra = seconds;
  return pushJob(job);
}

bool zigbeeResetNetwork() {
  if (zigbeeBridgeMode()) return false;
  if (g_state != ZIGBEE_STATE_READY) return false;
  if (g_resetPending) return false;
  g_resetPending = true;
  return true;
}

bool zigbeeSetName(uint16_t shortAddr, const char* name) {
  const int idx = findDeviceByShortInternal(shortAddr);
  if (idx < 0) return false;
  return setDeviceName(g_devices[idx], name);
}

bool zigbeeOnOff(uint16_t shortAddr, uint8_t endpoint, uint8_t command) {
  if (g_state != ZIGBEE_STATE_READY) return false;
  if (endpoint == 0 || command > ZCL_ONOFF_CMD_TOGGLE) return false;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::OnOff;
  job.shortAddr = shortAddr;
  job.endpoint = endpoint;
  job.arg = command;
  return pushJob(job);
}

bool zigbeeLevel(uint16_t shortAddr, uint8_t endpoint, uint8_t level,
                 uint16_t transition) {
  if (g_state != ZIGBEE_STATE_READY) return false;
  if (endpoint == 0) return false;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::Level;
  job.shortAddr = shortAddr;
  job.endpoint = endpoint;
  job.arg = level;
  job.extra = transition;
  return pushJob(job);
}

bool zigbeeReadAttr(uint16_t shortAddr, uint8_t endpoint, uint16_t cluster,
                    uint16_t attr) {
  if (g_state != ZIGBEE_STATE_READY) return false;
  if (endpoint == 0) return false;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::ReadAttr;
  job.shortAddr = shortAddr;
  job.endpoint = endpoint;
  job.cluster = cluster;
  job.count = 1;
  job.attrs[0] = attr;
  return pushJob(job);
}

bool zigbeeRawCommand(uint16_t shortAddr, uint8_t endpoint, uint16_t cluster,
                      uint8_t command, const uint8_t* payload,
                      uint8_t payloadLen, uint16_t manufacturerCode,
                      bool clusterSpecific) {
  if (g_state != ZIGBEE_STATE_READY) return false;
  if (endpoint == 0) return false;
  if (payloadLen > ZIGBEE_RAWCMD_MAX_PAYLOAD) return false;
  if (payloadLen > 0 && !payload) return false;
  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::RawCmd;
  job.shortAddr = shortAddr;
  job.endpoint = endpoint;
  job.cluster = cluster;
  job.arg = command;
  job.frameControl =
      clusterSpecific ? ZCL_FC_TYPE_CLUSTER : ZCL_FC_TYPE_GENERAL;
  if (manufacturerCode != 0) job.frameControl |= ZCL_FC_MANUFACTURER;
  job.manufacturerCode = manufacturerCode;
  job.payloadLen = payloadLen;
  if (payloadLen > 0) memcpy(job.payload, payload, payloadLen);
  return pushJob(job);
}

uint8_t zigbeeRawCount() { return g_rawCount; }

bool zigbeeRawAt(uint8_t index, ZigbeeRawFrame& out) {
  if (index >= g_rawCount) return false;
  const uint8_t start =
      g_rawCount < ZIGBEE_RAW_FRAMES ? 0 : g_rawHead;
  const uint8_t pos = (uint8_t)((start + index) % ZIGBEE_RAW_FRAMES);
  out = g_rawFrames[pos];
  return true;
}

void zigbeeRawClear() {
  memset(g_rawFrames, 0, sizeof(g_rawFrames));
  g_rawHead = 0;
  g_rawCount = 0;
}

uint8_t zigbeeActionCount() { return g_actionCount; }

bool zigbeeActionAt(uint8_t index, ZigbeeActionEvent& out) {
  if (index >= g_actionCount) return false;
  const uint8_t start =
      g_actionCount < ZIGBEE_LAST_ACTIONS ? 0 : g_actionHead;
  const uint8_t pos = (uint8_t)((start + index) % ZIGBEE_LAST_ACTIONS);
  out = g_actions[pos];
  return true;
}

void zigbeeActionsClear() {
  memset(g_actions, 0, sizeof(g_actions));
  g_actionHead = 0;
  g_actionCount = 0;
}

bool zigbeeAttrNumber(uint16_t cluster, uint16_t attr, const ZigbeeAttr& item,
                      const ZigbeeAttrDef* def, double& out) {
  const bool hasProfileScaling = def && (def->scale != 0 || def->unit != 0);
  return zclDecodeAttrNumber(cluster, attr, item.type, item.raw, item.len,
                             hasProfileScaling, def ? def->scale : 0,
                             def ? def->unit : 0, out);
}

bool zigbeeRemove(uint16_t shortAddr) {
  if (g_state != ZIGBEE_STATE_READY) return false;
  const int idx = findDeviceByShortInternal(shortAddr);
  if (idx < 0) return false;
  // ZDO_EXT_SEC_APS_REMOVE_REQ removes the device from the NWK and security
  // tables using NWK address + IEEE + parent address, even when offline.
  ZigbeeJob extJob;
  memset(&extJob, 0, sizeof(extJob));
  extJob.type = (uint8_t)JobType::ExtSecApsRemove;
  extJob.shortAddr = g_devices[idx].shortAddr;
  memcpy(extJob.ieee, g_devices[idx].ieee, 8);
  if (!pushJob(extJob)) {
    VUESP_LOG(2, "[zigbee] ext sec aps remove %04X queue full\n",
              (unsigned)extJob.shortAddr);
    return false;
  }

  ZigbeeJob job;
  memset(&job, 0, sizeof(job));
  job.type = (uint8_t)JobType::MgmtLeave;
  job.shortAddr = g_devices[idx].shortAddr;
  memcpy(job.ieee, g_devices[idx].ieee, 8);
  if (!pushJob(job)) {
    VUESP_LOG(2, "[zigbee] leave %04X queue full\n",
              (unsigned)job.shortAddr);
    return false;
  }
  return true;
}
