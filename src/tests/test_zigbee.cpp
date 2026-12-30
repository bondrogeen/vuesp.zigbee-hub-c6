#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../zigbee/profile_codec.h"
#include "../zigbee/zigbee_bridge_config.h"
#include "../zigbee/zigbee_zcl.h"
#include "../zigbee/zigbee_zdo.h"
#include "../zigbee/znp_frame.h"

static int failures = 0;

static void expect(bool condition, const char* message) {
  if (!condition) {
    printf("FAIL: %s\n", message);
    failures++;
  }
}

static bool bytesEqual(const uint8_t* data, size_t len, const uint8_t* expected,
                       size_t expectedLen) {
  return len == expectedLen && memcmp(data, expected, expectedLen) == 0;
}

static void writeLe16(uint8_t* out, uint16_t value) {
  out[0] = (uint8_t)(value & 0xFF);
  out[1] = (uint8_t)((value >> 8) & 0xFF);
}

static void writeLe32(uint8_t* out, uint32_t value) {
  out[0] = (uint8_t)(value & 0xFF);
  out[1] = (uint8_t)((value >> 8) & 0xFF);
  out[2] = (uint8_t)((value >> 16) & 0xFF);
  out[3] = (uint8_t)((value >> 24) & 0xFF);
}

static size_t buildProfileBuffer(uint8_t* out, const ZigbeeProfile& profile) {
  const size_t total = ZIGBEE_PROFILE_TOTAL_SIZE;
  memset(out, 0, total);
  memcpy(out, ZIGBEE_PROFILE_MAGIC, 4);
  out[4] = ZIGBEE_PROFILE_FORMAT_VERSION;
  out[5] = 0;
  writeLe16(out + 6, (uint16_t)sizeof(ZigbeeProfile));
  memcpy(out + ZIGBEE_PROFILE_HEADER_SIZE, &profile, sizeof(profile));
  writeLe32(out + 8,
            zigbeeCrc32(out + ZIGBEE_PROFILE_HEADER_SIZE, sizeof(profile)));
  return total;
}

static void testProfileCodec() {
  expect(zigbeeCrc32((const uint8_t*)"123456789", 9) == 0xCBF43926UL,
         "crc32 known vector");

  ZigbeeProfile profile;
  memset(&profile, 0, sizeof(profile));
  profile.version = ZIGBEE_PROFILE_FORMAT_VERSION;
  strcpy(profile.manufacturer, "TestVendor");
  strcpy(profile.model, "TS0207");
  profile.bindCount = 1;
  profile.binds[0].endpoint = 1;
  profile.binds[0].cluster = 0x0006;
  profile.reportCount = 1;
  profile.reports[0].endpoint = 1;
  profile.reports[0].cluster = 0x0402;
  profile.reports[0].attr = 0x0000;
  profile.reports[0].type = ZCL_TYPE_INT16;
  profile.reports[0].minInterval = 10;
  profile.reports[0].maxInterval = 60;
  profile.reports[0].reportable = 5;
  profile.attrCount = 1;
  profile.attrs[0].endpoint = 1;
  profile.attrs[0].cluster = 0x0402;
  profile.attrs[0].attr = 0x0000;
  profile.attrs[0].type = ZCL_TYPE_INT16;
  strcpy(profile.attrs[0].name, "temperature");
  profile.attrs[0].scale = -2;
  profile.attrs[0].unit = ZIGBEEUNIT_C;
  profile.actionCount = 3;
  profile.actions[0].endpoint = 0;
  profile.actions[0].cluster = 0x0006;
  profile.actions[0].command = 0x01;
  profile.actions[0].flags = ZIGBEEACTIONFLAGS_MATCH_PAYLOAD;
  profile.actions[0].payloadLen = 1;
  profile.actions[0].payload[0] = 0xAA;
  profile.actions[0].actionId = 5;
  strcpy(profile.actions[0].name, "single");
  profile.actions[1].endpoint = 1;
  profile.actions[1].cluster = 0x0000;
  profile.actions[1].command = 0x02;
  profile.actions[1].flags = ZIGBEEACTIONFLAGS_MANUFACTURER;
  profile.actions[1].manufacturerCode = 0x1234;
  profile.actions[1].actionId = 6;
  strcpy(profile.actions[1].name, "manuf");
  profile.actions[2].endpoint = 0;
  profile.actions[2].cluster = 0x0006;
  profile.actions[2].command = 0x03;
  profile.actions[2].flags = ZIGBEEACTIONFLAGS_NAMED_ONLY;
  profile.actions[2].actionId = 7;
  strcpy(profile.actions[2].name, "many");

  profile.gestureCount = 2;
  profile.gestures[0].endpoint = 0;
  profile.gestures[0].cluster = 0x0006;
  profile.gestures[0].attr = 0x0000;
  profile.gestures[0].type = ZCL_TYPE_BOOL;
  profile.gestures[0].flags = 0;
  profile.gestures[0].kind = ZIGBEEGESTURE_PRESS_RELEASE;
  profile.gestures[0].pressValue = 0;
  profile.gestures[0].releaseValue = 1;
  profile.gestures[0].holdMs = 1000;
  profile.gestures[0].singleActionId = 5;
  profile.gestures[0].manyActionId = 7;
  profile.gestures[0].holdActionId = 6;
  profile.gestures[0].releaseActionId = 8;
  profile.gestures[1].endpoint = 1;
  profile.gestures[1].cluster = 0x0006;
  profile.gestures[1].attr = 0x8000;
  profile.gestures[1].type = 0;
  profile.gestures[1].flags = 1;
  profile.gestures[1].manufacturerCode = 0x115F;
  profile.gestures[1].kind = ZIGBEEGESTURE_CLICK_COUNT;
  profile.gestures[1].singleActionId = 5;
  profile.gestures[1].doubleActionId = 9;
  profile.gestures[1].tripleActionId = 10;
  profile.gestures[1].quadrupleActionId = 11;
  profile.gestures[1].manyActionId = 7;

  uint8_t buffer[ZIGBEE_PROFILE_TOTAL_SIZE];
  const size_t len = buildProfileBuffer(buffer, profile);
  expect(len == sizeof(buffer), "profile buffer size");
  expect(zigbeeProfileValidate(buffer, len), "valid profile accepted");

  ZigbeeProfile parsed;
  expect(zigbeeProfileParse(buffer, len, parsed), "valid profile parsed");
  expect(parsed.attrCount == 1 && parsed.attrs[0].scale == -2 &&
             parsed.attrs[0].unit == ZIGBEEUNIT_C &&
             strcmp(parsed.attrs[0].name, "temperature") == 0,
         "profile fields preserved");
  expect(parsed.actionCount == 3 &&
             parsed.actions[2].flags == ZIGBEEACTIONFLAGS_NAMED_ONLY &&
             parsed.actions[2].actionId == 7,
         "named-only action preserved");
  expect(parsed.gestureCount == 2 &&
             parsed.gestures[0].kind == ZIGBEEGESTURE_PRESS_RELEASE &&
             parsed.gestures[0].holdMs == 1000 &&
             parsed.gestures[0].singleActionId == 5 &&
             parsed.gestures[0].releaseActionId == 8 &&
             parsed.gestures[1].kind == ZIGBEEGESTURE_CLICK_COUNT &&
             parsed.gestures[1].manufacturerCode == 0x115F &&
             parsed.gestures[1].doubleActionId == 9,
         "gesture fields preserved");

  uint8_t bad[ZIGBEE_PROFILE_TOTAL_SIZE];
  memcpy(bad, buffer, sizeof(bad));
  bad[0] = 'X';
  expect(!zigbeeProfileValidate(bad, sizeof(bad)), "bad magic rejected");

  memcpy(bad, buffer, sizeof(bad));
  bad[4] = 1;
  expect(!zigbeeProfileValidate(bad, sizeof(bad)), "version 1 rejected");

  memcpy(bad, buffer, sizeof(bad));
  bad[ZIGBEE_PROFILE_HEADER_SIZE + 10] ^= 0x01;
  expect(!zigbeeProfileValidate(bad, sizeof(bad)), "bad crc rejected");

  memcpy(bad, buffer, sizeof(bad));
  writeLe16(bad + 6, (uint16_t)(sizeof(ZigbeeProfile) - 1));
  expect(!zigbeeProfileValidate(bad, sizeof(bad)),
         "bad struct size field rejected");
  expect(!zigbeeProfileValidate(buffer, sizeof(buffer) - 1),
         "short profile rejected");

  ZigbeeProfile invalid = profile;
  invalid.attrCount = ZIGBEE_PROFILE_MAX_ATTRS + 1;
  buildProfileBuffer(bad, invalid);
  expect(!zigbeeProfileValidate(bad, sizeof(bad)),
         "attr count over max rejected");
  invalid = profile;
  invalid.actionCount = ZIGBEE_PROFILE_MAX_ACTIONS + 1;
  buildProfileBuffer(bad, invalid);
  expect(!zigbeeProfileValidate(bad, sizeof(bad)),
         "action count over max rejected");
  invalid = profile;
  invalid.gestureCount = ZIGBEE_PROFILE_MAX_GESTURES + 1;
  buildProfileBuffer(bad, invalid);
  expect(!zigbeeProfileValidate(bad, sizeof(bad)),
         "gesture count over max rejected");
  invalid = profile;
  invalid.gestures[0].kind = 2;
  buildProfileBuffer(bad, invalid);
  expect(!zigbeeProfileValidate(bad, sizeof(bad)),
         "unknown gesture kind rejected");

  const uint8_t payload[] = {0xAA, 0x55};
  const ZigbeeActionDef* action = zigbeeProfileMatchAction(
      profile, 1, 0x0006, 0x01, false, 0, payload, 2);
  expect(action != nullptr && action->actionId == 5,
         "action payload match");
  action = zigbeeProfileMatchAction(profile, 1, 0x0006, 0x01, false, 0,
                                    payload, 0);
  expect(action == nullptr, "action payload mismatch rejected");
  action = zigbeeProfileMatchAction(profile, 2, 0x0006, 0x01, false, 0,
                                    payload, 2);
  expect(action != nullptr && action->actionId == 5,
         "action any endpoint match");
  expect(zigbeeProfileMatchAction(profile, 1, 0x0000, 0x02, true, 0x1234,
                                  nullptr, 0) != nullptr,
         "manufacturer action match");
  expect(zigbeeProfileMatchAction(profile, 1, 0x0000, 0x02, false, 0x1234,
                                  nullptr, 0) == nullptr,
         "manufacturer action needs flag");
  expect(zigbeeProfileMatchAction(profile, 1, 0x0000, 0x02, true, 0x9999,
                                  nullptr, 0) == nullptr,
         "manufacturer action code mismatch");
  expect(zigbeeProfileMatchAction(profile, 0, 0x0006, 0x03, false, 0, nullptr,
                                  0) == nullptr,
         "named-only action not matched");

  const ZigbeeActionDef* byId = zigbeeProfileActionById(profile, 7);
  expect(byId != nullptr && byId->actionId == 7 &&
             strcmp(byId->name, "many") == 0,
         "profile action by id (named-only)");
  expect(zigbeeProfileActionById(profile, 0) == nullptr,
         "profile action by id zero rejected");
  expect(zigbeeProfileActionById(profile, 99) == nullptr,
         "profile action by id missing");

  uint8_t gestureIndex = 0xFF;
  const ZigbeeGestureDef* gesture = zigbeeProfileFindGesture(
      profile, 2, 0x0006, 0x0000, ZCL_TYPE_BOOL, false, 0, &gestureIndex);
  expect(gesture != nullptr && gestureIndex == 0 &&
             gesture->kind == ZIGBEEGESTURE_PRESS_RELEASE,
         "gesture any endpoint match");
  gesture = zigbeeProfileFindGesture(profile, 1, 0x0006, 0x0000,
                                     ZCL_TYPE_UINT8, false, 0);
  expect(gesture == nullptr, "gesture type mismatch rejected");
  gesture = zigbeeProfileFindGesture(profile, 1, 0x0006, 0x0000, 0, false, 0);
  expect(gesture != nullptr && gestureIndex == 0,
         "gesture any query type match");
  gesture = zigbeeProfileFindGesture(profile, 1, 0x0006, 0x8000, 0, true,
                                     0x115F, &gestureIndex);
  expect(gesture != nullptr && gestureIndex == 1 &&
             gesture->kind == ZIGBEEGESTURE_CLICK_COUNT,
         "gesture manufacturer match");
  expect(zigbeeProfileFindGesture(profile, 1, 0x0006, 0x8000, 0, false, 0) ==
             nullptr,
         "gesture manufacturer header required");
  expect(zigbeeProfileFindGesture(profile, 1, 0x0006, 0x8000, 0, true,
                                  0x9999) == nullptr,
         "gesture manufacturer code mismatch");
  expect(zigbeeProfileFindGesture(profile, 2, 0x0006, 0x8000, 0, true,
                                  0x115F) == nullptr,
         "gesture endpoint mismatch rejected");
  expect(zigbeeProfileFindGesture(profile, 1, 0x0006, 0x0001, 0, true,
                                  0x115F) == nullptr,
         "gesture attr mismatch rejected");
  expect(zigbeeProfileFindGesture(profile, 1, 0x0007, 0x8000, 0, true,
                                  0x115F) == nullptr,
         "gesture cluster mismatch rejected");

  const ZigbeeAttrDef* def =
      zigbeeProfileFindAttr(profile, 1, 0x0402, 0x0000);
  expect(def != nullptr && strcmp(def->name, "temperature") == 0,
         "profile find attr");
  expect(zigbeeProfileFindAttr(profile, 2, 0x0402, 0x0000) == nullptr,
         "profile find attr endpoint filter");
  expect(zigbeeProfileNamesMatch("TestVendor", "TS0207", "TestVendor",
                                 "TS0207"),
         "profile names match");
  expect(!zigbeeProfileNamesMatch("TestVendor", "TS0207", "Other", "TS0207"),
         "profile manufacturer mismatch");
}

static void testZdoBindPayload() {
  uint8_t out[32];
  const uint8_t ieee[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  const size_t len = zdoBuildBindReq(out, sizeof(out), 0x1234, ieee, 2,
                                     0x0006, ZDO_ADDR_MODE_NWK, 0x0000, 1);
  const uint8_t expected[ZDO_BIND_REQ_LEN] = {
      0x34, 0x12, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
      0x07, 0x08, 0x02, 0x06, 0x00, 0x02, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
  };
  expect(bytesEqual(out, len, expected, sizeof(expected)),
         "zdo bind request payload");
  expect(zdoBuildBindReq(out, 10, 0x1234, ieee, 2, 0x0006,
                         ZDO_ADDR_MODE_NWK, 0, 1) == 0,
         "zdo bind payload small buffer rejected");
}

static void testConfigureReporting() {
  uint8_t out[32];
  size_t len = zclBuildConfigureReporting(out, sizeof(out), 0x11, 0x0402,
                                          ZCL_TYPE_INT16, 10, 60, 5);
  const uint8_t analogExpected[] = {
      0x00, 0x11, 0x06, 0x02, 0x04, 0x29, 0x0A, 0x00, 0x3C, 0x00, 0x05, 0x00,
  };
  expect(bytesEqual(out, len, analogExpected, sizeof(analogExpected)),
         "configure reporting analog build");

  len = zclBuildConfigureReporting(out, sizeof(out), 0x22, 0x0000,
                                   ZCL_TYPE_BOOL, 1, 60, 5);
  const uint8_t discreteExpected[] = {
      0x00, 0x22, 0x06, 0x00, 0x00, 0x10, 0x01, 0x00, 0x3C, 0x00,
  };
  expect(bytesEqual(out, len, discreteExpected, sizeof(discreteExpected)),
         "configure reporting discrete build");

  len = zclBuildConfigureReporting(out, sizeof(out), 0x33, 0x0000,
                                   ZCL_TYPE_UINT8, 0, 10, 1, 0x1234, true);
  const uint8_t manufExpected[] = {
      0x04, 0x34, 0x12, 0x33, 0x06, 0x00, 0x00, 0x20,
      0x00, 0x00, 0x0A, 0x00, 0x01,
  };
  expect(bytesEqual(out, len, manufExpected, sizeof(manufExpected)),
         "configure reporting manufacturer build");
  expect(zclReportableChangeSize(ZCL_TYPE_BOOL) == 0,
         "discrete reportable size");
  expect(zclReportableChangeSize(ZCL_TYPE_INT16) == 2,
         "int16 reportable size");
  expect(zclReportableChangeSize(ZCL_TYPE_SINGLE) == 4,
         "float reportable size");
  expect(zclBuildConfigureReporting(out, 8, 0x11, 0x0402, ZCL_TYPE_INT16, 10,
                                    60, 5) == 0,
         "configure reporting small buffer rejected");
}

static void testZnpFrames() {
  uint8_t frame[ZNP_MAX_PAYLOAD + 5];

  size_t len = znpEncodeFrame(frame, sizeof(frame),
                              znpMakeCmd0(ZNP_TYPE_SREQ, ZNP_SUBSYS_SYS), 0x01,
                              nullptr, 0);
  const uint8_t ping[] = {0xFE, 0x00, 0x21, 0x01, 0x20};
  expect(bytesEqual(frame, len, ping, sizeof(ping)), "ping frame encoding");

  len = znpEncodeFrame(frame, sizeof(frame),
                       znpMakeCmd0(ZNP_TYPE_SREQ, ZNP_SUBSYS_SYS), 0x02,
                       nullptr, 0);
  const uint8_t versionReq[] = {0xFE, 0x00, 0x21, 0x02, 0x23};
  expect(bytesEqual(frame, len, versionReq, sizeof(versionReq)),
         "version frame encoding");

  const uint8_t resetType = 0x01;
  len = znpEncodeFrame(frame, sizeof(frame),
                       znpMakeCmd0(ZNP_TYPE_AREQ, ZNP_SUBSYS_SYS), 0x00,
                       &resetType, 1);
  const uint8_t resetReq[] = {0xFE, 0x01, 0x41, 0x00, 0x01, 0x41};
  expect(bytesEqual(frame, len, resetReq, sizeof(resetReq)),
         "soft reset frame encoding");

  const uint8_t pingRsp[] = {0xFE, 0x02, 0x61, 0x01, 0x59, 0x06, 0x3D};
  ZnpFrame parsed;
  size_t consumed = 0;
  expect(znpDecodeFrame(pingRsp, sizeof(pingRsp), parsed, consumed) ==
             ZnpParseStatus::Ok,
         "ping response decode");
  expect(consumed == sizeof(pingRsp), "ping response consumed");
  expect(parsed.cmd0 == 0x61 && parsed.cmd1 == 0x01 && parsed.len == 2,
         "ping response header");
  expect(parsed.payload[0] == 0x59 && parsed.payload[1] == 0x06,
         "ping response payload");
  expect(znpCmdType(parsed.cmd0) == ZNP_TYPE_SRSP, "ping response type");
  expect(znpSubsystem(parsed.cmd0) == ZNP_SUBSYS_SYS, "ping response subsystem");

  const uint8_t versionRsp[] = {0xFE, 0x0A, 0x61, 0x02, 0x02, 0x01, 0x02,
                                0x07, 0x01, 0x2A, 0x8D, 0x34, 0x01, 0x00,
                                0xFC};
  expect(znpDecodeFrame(versionRsp, sizeof(versionRsp), parsed, consumed) ==
             ZnpParseStatus::Ok,
         "version response decode");
  expect(consumed == sizeof(versionRsp), "version response consumed");
  expect(parsed.len == 10 && parsed.payload[2] == 0x02 &&
             parsed.payload[3] == 0x07 && parsed.payload[4] == 0x01,
         "version response fields");

  const uint8_t garbage[] = {0xAA, 0xBB, 0xFE, 0x00, 0x21, 0x01, 0x20};
  expect(znpFindSof(garbage, sizeof(garbage)) == 2, "find sofa after garbage");
  const uint8_t noSof[] = {0xAA, 0xBB, 0xCC};
  expect(znpFindSof(noSof, sizeof(noSof)) == sizeof(noSof),
         "find sofa returns len when absent");
  expect(znpDecodeFrame(garbage, sizeof(garbage), parsed, consumed) ==
             ZnpParseStatus::Bad,
         "frame must start with SOF");

  expect(znpDecodeFrame(pingRsp, 4, parsed, consumed) ==
             ZnpParseStatus::NeedMore,
         "truncated frame needs more");
  uint8_t truncated[8];
  memcpy(truncated, versionRsp, sizeof(truncated));
  expect(znpDecodeFrame(truncated, sizeof(truncated), parsed, consumed) ==
             ZnpParseStatus::NeedMore,
         "truncated version frame needs more");

  uint8_t badFcs[sizeof(pingRsp)];
  memcpy(badFcs, pingRsp, sizeof(badFcs));
  badFcs[sizeof(badFcs) - 1] ^= 0xFF;
  expect(znpDecodeFrame(badFcs, sizeof(badFcs), parsed, consumed) ==
             ZnpParseStatus::Bad,
         "bad FCS rejected");

  const uint8_t oversize[] = {0xFE, 251, 0x21, 0x01};
  expect(znpDecodeFrame(oversize, sizeof(oversize), parsed, consumed) ==
             ZnpParseStatus::Bad,
         "oversized payload rejected");

  uint8_t payload[ZNP_MAX_PAYLOAD];
  for (size_t i = 0; i < sizeof(payload); i++) payload[i] = (uint8_t)i;
  uint8_t maxFrame[ZNP_MAX_PAYLOAD + 5];
  len = znpEncodeFrame(maxFrame, sizeof(maxFrame), 0x24, 0x01, payload,
                       ZNP_MAX_PAYLOAD);
  expect(len == ZNP_MAX_PAYLOAD + 5, "max payload frame encoded");
  expect(znpEncodeFrame(frame, 10, 0x24, 0x01, payload, 10) == 0,
         "small output buffer rejected");
  expect(znpEncodeFrame(frame, sizeof(frame), 0x24, 0x01, nullptr, 3) == 0,
         "null payload rejected");

  uint8_t bytes[4];
  znpWriteU16(bytes, 0x1234);
  expect(bytes[0] == 0x34 && bytes[1] == 0x12, "u16 write/read");
  expect(znpReadU16(bytes) == 0x1234, "u16 read");
  znpWriteU32(bytes, 0xA1B2C3D4UL);
  expect(bytes[0] == 0xD4 && bytes[1] == 0xC3 && bytes[2] == 0xB2 &&
             bytes[3] == 0xA1,
         "u32 write");
  expect(znpReadU32(bytes) == 0xA1B2C3D4UL, "u32 read");
}

static void testZclHeaderAndBuilders() {
  uint8_t out[32];

  const uint16_t attrs[] = {0x0000, 0x0005};
  size_t len = zclBuildReadAttributes(out, sizeof(out), 0x2A, attrs, 2);
  const uint8_t readExpected[] = {0x00, 0x2A, 0x00, 0x00, 0x00, 0x05, 0x00};
  expect(bytesEqual(out, len, readExpected, sizeof(readExpected)),
         "read attributes build");

  ZclHeader header;
  size_t offset = 0;
  expect(zclParseHeader(out, len, header, offset), "header parse");
  expect(header.frameControl == 0x00 && header.tsn == 0x2A &&
             header.command == ZCL_CMD_READ_ATTRIBUTES && offset == 3,
         "header fields");
  expect(!zclHeaderManufacturerSpecific(header), "general header no manuf");
  expect(zclHeaderFrameType(header) == ZCL_FC_TYPE_GENERAL, "general type");
  expect(!zclHeaderServerToClient(header), "client to server direction");

  len = zclBuildOnOff(out, sizeof(out), 0x11, ZCL_ONOFF_CMD_ON);
  const uint8_t onExpected[] = {0x11, 0x11, 0x01};
  expect(bytesEqual(out, len, onExpected, sizeof(onExpected)), "on build");
  len = zclBuildOnOff(out, sizeof(out), 0x12, ZCL_ONOFF_CMD_OFF);
  expect(out[0] == 0x11 && out[1] == 0x12 && out[2] == 0x00, "off build");
  len = zclBuildOnOff(out, sizeof(out), 0x13, ZCL_ONOFF_CMD_TOGGLE);
  expect(out[2] == 0x02 && len == 3, "toggle build");
  expect(zclBuildOnOff(out, sizeof(out), 1, 0x03) == 0, "invalid onoff cmd");

  len = zclBuildLevelMoveToLevelWithOnOff(out, sizeof(out), 0x07, 128, 10);
  const uint8_t levelExpected[] = {0x11, 0x07, 0x04, 0x80, 0x0A, 0x00};
  expect(bytesEqual(out, len, levelExpected, sizeof(levelExpected)),
         "level build");

  len = zclBuildZoneEnrollResponse(out, sizeof(out), 0x02, 0x00, 0x01);
  const uint8_t enrollExpected[] = {0x11, 0x02, 0x00, 0x00, 0x01};
  expect(bytesEqual(out, len, enrollExpected, sizeof(enrollExpected)),
         "zone enroll response build");

  len = zclEncodeHeader(out, sizeof(out), 0x04, 0x1234, 0x01, 0x0A);
  const uint8_t manufExpected[] = {0x04, 0x34, 0x12, 0x01, 0x0A};
  expect(bytesEqual(out, len, manufExpected, sizeof(manufExpected)),
         "manufacturer header build");
  expect(zclParseHeader(out, len, header, offset), "manufacturer header parse");
  expect(zclHeaderManufacturerSpecific(header) && header.manufacturer == 0x1234 &&
             header.tsn == 0x01 && header.command == 0x0A && offset == 5,
         "manufacturer header fields");

  const uint8_t shortManuf[] = {0x04, 0x34, 0x12};
  expect(!zclParseHeader(shortManuf, sizeof(shortManuf), header, offset),
         "short manufacturer header rejected");
  const uint8_t shortHeader[] = {0x00, 0x01};
  expect(!zclParseHeader(shortHeader, sizeof(shortHeader), header, offset),
         "short header rejected");
}

static void testZclParsers() {
  const uint8_t readRsp[] = {
      0x18, 0x22, 0x01,
      0x00, 0x00, 0x00, 0x20, 0x2A,
      0x01, 0x00, 0x86,
      0x05, 0x00, 0x00, 0x42, 0x03, 'A', 'B', 'C',
  };
  ZclHeader header;
  size_t offset = 0;
  expect(zclParseHeader(readRsp, sizeof(readRsp), header, offset),
         "read rsp header");
  expect(header.command == ZCL_CMD_READ_ATTRIBUTES_RSP &&
             zclHeaderServerToClient(header),
         "read rsp header fields");

  ZclAttrItem items[4];
  int count = zclParseReadAttributesRsp(readRsp + offset, sizeof(readRsp) - offset,
                                        items, 4);
  expect(count == 3, "read rsp record count");
  if (count == 3) {
    expect(items[0].attrId == 0x0000 && items[0].status == 0 &&
               items[0].type == ZCL_TYPE_UINT8 && items[0].valueLen == 1,
           "read rsp first record");
    ZclValue value;
    size_t consumed = 0;
    expect(zclDecodeValue(items[0].value, items[0].valueLen, items[0].type,
                          value, consumed) &&
               value.kind == ZclValueKind::Unsigned && value.uintValue == 42,
           "read rsp first value");
    expect(items[1].attrId == 0x0001 && items[1].status == 0x86 &&
               items[1].value == nullptr,
           "read rsp error record");
    expect(items[2].attrId == 0x0005 && items[2].type == ZCL_TYPE_CHAR_STRING &&
               items[2].valueLen == 4,
           "read rsp string record");
    expect(zclDecodeValue(items[2].value, items[2].valueLen, items[2].type,
                          value, consumed) &&
               value.kind == ZclValueKind::String && value.len == 3 &&
               memcmp(value.data, "ABC", 3) == 0,
           "read rsp string value");
  }

  const uint8_t badRsp1[] = {0x00, 0x00, 0x00, 0x20};
  expect(zclParseReadAttributesRsp(badRsp1, sizeof(badRsp1), items, 4) == -1,
         "read rsp missing value rejected");
  const uint8_t badRsp2[] = {0x00, 0x00, 0x00, 0x7F, 0x01};
  expect(zclParseReadAttributesRsp(badRsp2, sizeof(badRsp2), items, 4) == -1,
         "read rsp unknown type rejected");
  const uint8_t badRsp3[] = {0x00, 0x00};
  expect(zclParseReadAttributesRsp(badRsp3, sizeof(badRsp3), items, 4) == -1,
         "read rsp short record rejected");
  expect(zclParseReadAttributesRsp(readRsp + offset,
                                   sizeof(readRsp) - offset, items, 2) == -1,
         "read rsp item overflow rejected");

  const uint8_t report[] = {
      0x18, 0x33, 0x0A,
      0x00, 0x00, 0x29, 0x2E, 0xFB,
      0x01, 0x00, 0x19, 0x05, 0x00,
  };
  count = zclParseReportAttributes(report, sizeof(report), items, 4);
  // Report parser expects payload without header; call with header payload.
  expect(count == -1, "report parser rejects header bytes");
  count = zclParseReportAttributes(report + 3, sizeof(report) - 3, items, 4);
  expect(count == 2, "report record count");
  if (count == 2) {
    ZclValue value;
    size_t consumed = 0;
    expect(items[0].attrId == 0x0000 && items[0].type == ZCL_TYPE_INT16 &&
               zclDecodeValue(items[0].value, items[0].valueLen, items[0].type,
                              value, consumed) &&
               value.kind == ZclValueKind::Signed && value.intValue == -1234,
           "report signed value");
    expect(items[1].attrId == 0x0001 && items[1].type == ZCL_TYPE_BITMAP16 &&
               zclDecodeValue(items[1].value, items[1].valueLen, items[1].type,
                              value, consumed) &&
               value.uintValue == 5,
           "report bitmap value");
  }
  const uint8_t badReport[] = {0x00, 0x00, 0x29, 0x2E};
  expect(zclParseReportAttributes(badReport, sizeof(badReport), items, 4) ==
             -1,
         "report truncated value rejected");

  uint8_t commandId = 0;
  uint8_t status = 0;
  const uint8_t defaultRsp[] = {0x0A, 0x81};
  expect(zclParseDefaultResponse(defaultRsp, sizeof(defaultRsp), commandId,
                                 status) &&
             commandId == 0x0A && status == 0x81,
         "default response parse");
  expect(!zclParseDefaultResponse(defaultRsp, 1, commandId, status),
         "short default response rejected");

  const uint8_t zoneStatus[] = {0x01, 0x00, 0x02, 0x03, 0x0A, 0x00};
  ZclZoneStatus zone;
  expect(zclParseZoneStatusNotification(zoneStatus, sizeof(zoneStatus), zone) &&
             zone.zoneStatus == 0x0001 && zone.extendedStatus == 2 &&
             zone.zoneId == 3 && zone.delay == 10,
         "zone status parse");
  expect(zclParseZoneStatusNotification(zoneStatus, 4, zone) &&
             zone.delay == 0,
         "zone status optional delay");
  expect(!zclParseZoneStatusNotification(zoneStatus, 3, zone),
         "short zone status rejected");

  uint16_t zoneType = 0;
  uint16_t manufacturer = 0;
  const uint8_t enrollReq[] = {0x0D, 0x00, 0x34, 0x12};
  expect(zclParseZoneEnrollRequest(enrollReq, sizeof(enrollReq), zoneType,
                                   manufacturer) &&
             zoneType == 0x000D && manufacturer == 0x1234,
         "zone enroll request parse");
}

static void testZclTypes() {
  ZclValue value;
  size_t consumed = 0;

  const uint8_t boolTrue[] = {0x01};
  expect(zclDecodeValue(boolTrue, sizeof(boolTrue), ZCL_TYPE_BOOL, value,
                        consumed) &&
             value.kind == ZclValueKind::Bool && value.uintValue == 1 &&
             consumed == 1,
         "bool true");
  const uint8_t boolFalse[] = {0x00};
  expect(zclDecodeValue(boolFalse, sizeof(boolFalse), ZCL_TYPE_BOOL, value,
                        consumed) &&
             value.uintValue == 0,
         "bool false");

  const uint8_t bitmap8[] = {0xFF};
  expect(zclDecodeValue(bitmap8, sizeof(bitmap8), ZCL_TYPE_BITMAP8, value,
                        consumed) &&
             value.kind == ZclValueKind::Unsigned && value.uintValue == 255,
         "bitmap8");
  const uint8_t bitmap16[] = {0x34, 0x12};
  expect(zclDecodeValue(bitmap16, sizeof(bitmap16), ZCL_TYPE_BITMAP16, value,
                        consumed) &&
             value.uintValue == 0x1234,
         "bitmap16");

  const uint8_t u8[] = {0xAB};
  expect(zclDecodeValue(u8, sizeof(u8), ZCL_TYPE_UINT8, value, consumed) &&
             value.uintValue == 0xAB,
         "u8");
  const uint8_t u16[] = {0x34, 0x12};
  expect(zclDecodeValue(u16, sizeof(u16), ZCL_TYPE_UINT16, value, consumed) &&
             value.uintValue == 0x1234,
         "u16");
  const uint8_t u24[] = {0x01, 0x02, 0x03};
  expect(zclDecodeValue(u24, sizeof(u24), ZCL_TYPE_UINT24, value, consumed) &&
             value.uintValue == 0x030201,
         "u24");
  const uint8_t u32[] = {0x78, 0x56, 0x34, 0x12};
  expect(zclDecodeValue(u32, sizeof(u32), ZCL_TYPE_UINT32, value, consumed) &&
             value.uintValue == 0x12345678,
         "u32");
  const uint8_t u48[] = {0xBC, 0x9A, 0x78, 0x56, 0x34, 0x12};
  expect(zclDecodeValue(u48, sizeof(u48), ZCL_TYPE_UINT48, value, consumed) &&
             value.uintValue == 0x123456789ABCULL,
         "u48");

  const uint8_t s8[] = {0xFF};
  expect(zclDecodeValue(s8, sizeof(s8), ZCL_TYPE_INT8, value, consumed) &&
             value.kind == ZclValueKind::Signed && value.intValue == -1,
         "s8");
  const uint8_t s16[] = {0x2E, 0xFB};
  expect(zclDecodeValue(s16, sizeof(s16), ZCL_TYPE_INT16, value, consumed) &&
             value.intValue == -1234,
         "s16");
  const uint8_t s24[] = {0xFF, 0xFF, 0xFF};
  expect(zclDecodeValue(s24, sizeof(s24), ZCL_TYPE_INT24, value, consumed) &&
             value.intValue == -1,
         "s24");
  const uint8_t s32[] = {0x00, 0x00, 0x00, 0x80};
  expect(zclDecodeValue(s32, sizeof(s32), ZCL_TYPE_INT32, value, consumed) &&
             value.intValue == (int64_t)(-2147483647 - 1),
         "s32");

  const uint8_t enum8[] = {0x02};
  expect(zclDecodeValue(enum8, sizeof(enum8), ZCL_TYPE_ENUM8, value,
                        consumed) &&
             value.uintValue == 2,
         "enum8");
  const uint8_t enum16[] = {0x34, 0x12};
  expect(zclDecodeValue(enum16, sizeof(enum16), ZCL_TYPE_ENUM16, value,
                        consumed) &&
             value.uintValue == 0x1234,
         "enum16");

  const float sample = 21.5f;
  uint8_t single[4];
  uint32_t bits = 0;
  memcpy(&bits, &sample, sizeof(bits));
  single[0] = (uint8_t)(bits & 0xFF);
  single[1] = (uint8_t)((bits >> 8) & 0xFF);
  single[2] = (uint8_t)((bits >> 16) & 0xFF);
  single[3] = (uint8_t)((bits >> 24) & 0xFF);
  expect(zclDecodeValue(single, sizeof(single), ZCL_TYPE_SINGLE, value,
                        consumed) &&
             value.kind == ZclValueKind::Float &&
             fabs(value.floatValue - 21.5) < 1e-5,
         "single float");

  const uint8_t charString[] = {0x05, 'H', 'e', 'l', 'l', 'o'};
  expect(zclDecodeValue(charString, sizeof(charString), ZCL_TYPE_CHAR_STRING,
                        value, consumed) &&
             value.kind == ZclValueKind::String && value.len == 5 &&
             memcmp(value.data, "Hello", 5) == 0 && consumed == 6,
         "char string");
  const uint8_t octetString[] = {0x03, 0x01, 0x02, 0x03};
  expect(zclDecodeValue(octetString, sizeof(octetString),
                        ZCL_TYPE_OCTET_STRING, value, consumed) &&
             value.kind == ZclValueKind::Bytes && value.len == 3 &&
             consumed == 4,
         "octet string");
  const uint8_t longOctet[] = {0x02, 0x00, 0xAA, 0xBB};
  expect(zclDecodeValue(longOctet, sizeof(longOctet),
                        ZCL_TYPE_LONG_OCTET_STRING, value, consumed) &&
             value.kind == ZclValueKind::Bytes && value.len == 2 &&
             value.data[0] == 0xAA && consumed == 4,
         "long octet string");
  const uint8_t ieee[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
  expect(zclDecodeValue(ieee, sizeof(ieee), ZCL_TYPE_IEEE, value, consumed) &&
             value.kind == ZclValueKind::Bytes && value.len == 8 &&
             value.data[7] == 0x08 && consumed == 8,
         "ieee value");

  const uint8_t truncatedString[] = {0x05, 'A', 'B'};
  expect(zclTypeEncodedSize(ZCL_TYPE_CHAR_STRING, truncatedString,
                            sizeof(truncatedString)) == -1,
         "truncated string size rejected");
  expect(!zclDecodeValue(truncatedString, sizeof(truncatedString),
                         ZCL_TYPE_CHAR_STRING, value, consumed),
         "truncated string decode rejected");
  const uint8_t unknown[] = {0x01};
  expect(zclTypeEncodedSize(0x7F, unknown, sizeof(unknown)) == -1,
         "unknown type size rejected");
  const uint8_t shortU16[] = {0x01};
  expect(zclTypeEncodedSize(ZCL_TYPE_UINT16, shortU16, sizeof(shortU16)) == -1,
         "short fixed value rejected");

  const uint8_t lumiStruct[] = {
      0x02, 0xFF, 0x4C, 0x06, 0x00, 0x10, 0x01, 0x21, 0xD8, 0x0B, 0x21, 0xA8,
      0x01, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0x18, 0x00, 0x20, 0x57,
  };
  ZclAttrItem structItems[1];
  const int structCount = zclParseReportAttributes(
      lumiStruct, sizeof(lumiStruct), structItems, 1);
  expect(structCount == 1, "lumi struct report parsed");
  if (structCount == 1) {
    expect(structItems[0].attrId == 0xFF02 &&
               structItems[0].type == ZCL_TYPE_STRUCT &&
               structItems[0].valueLen == 21,
           "lumi struct report fields");
    expect(zclDecodeValue(structItems[0].value, structItems[0].valueLen,
                          structItems[0].type, value, consumed) &&
               value.kind == ZclValueKind::Bytes && value.len == 21 &&
               consumed == 21,
           "lumi struct value decoded");
    const uint8_t* data = structItems[0].value;
    const uint16_t count = (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
    uint64_t numbers[8];
    memset(numbers, 0, sizeof(numbers));
    size_t pos = 2;
    uint8_t parsedCount = 0;
    for (uint16_t i = 0; i < count && i < 8; i++) {
      if (pos >= structItems[0].valueLen) break;
      const uint8_t etype = data[pos++];
      expect(zclDecodeValue(data + pos, structItems[0].valueLen - pos, etype,
                            value, consumed),
             "lumi struct element decoded");
      if (pos + consumed > structItems[0].valueLen) break;
      if (value.kind == ZclValueKind::Bool ||
          value.kind == ZclValueKind::Unsigned) {
        numbers[i] = value.uintValue;
      }
      pos += consumed;
      parsedCount++;
    }
    expect(count == 6 && parsedCount == 6, "lumi struct element count");
    expect(numbers[1] == 3032, "lumi struct voltage");
    expect(numbers[4] == 24, "lumi struct power outage raw");
  }
  expect(zclParseReportAttributes(lumiStruct, sizeof(lumiStruct) - 1,
                                  structItems, 1) == -1,
         "truncated lumi struct report rejected");

  // Nested struct depth limit and malformed element type.
  const uint8_t nestedStruct[] = {0x01, 0x00, 0x4C, 0x00, 0x00};
  expect(zclTypeEncodedSize(ZCL_TYPE_STRUCT, nestedStruct,
                            sizeof(nestedStruct)) == 5,
         "nested struct size");
  const uint8_t badElement[] = {0x01, 0x00, 0x7F};
  expect(zclTypeEncodedSize(ZCL_TYPE_STRUCT, badElement, sizeof(badElement)) ==
             -1,
         "struct unknown element type rejected");
  const uint8_t deepStruct[] = {
      0x01, 0x00, 0x4C, 0x01, 0x00, 0x4C, 0x01, 0x00, 0x4C, 0x01,
      0x00, 0x4C, 0x01, 0x00, 0x4C, 0x01, 0x00, 0x4C, 0x00, 0x00,
  };
  expect(zclTypeEncodedSize(ZCL_TYPE_STRUCT, deepStruct, sizeof(deepStruct)) ==
             -1,
         "struct recursion depth rejected");
}

static void testZclTuya() {
  const uint8_t payload[] = {
      0x12, 0x34,
      0x01, 0x02, 0x00, 0x04, 0x00, 0x00, 0x01, 0xF4,
      0x04, 0x01, 0x00, 0x01, 0x01,
  };
  ZclTuyaDpValue values[4];
  int count = zclParseTuyaDpReport(payload, sizeof(payload), values, 4);
  expect(count == 2, "tuya report dp count");
  if (count == 2) {
    expect(values[0].dp == 1 &&
               values[0].datatype == ZCL_TUYA_DATATYPE_NUMBER &&
               values[0].len == 4 && values[0].data &&
               values[0].data[3] == 0xF4,
           "tuya report dp1 number");
    expect(values[1].dp == 4 &&
               values[1].datatype == ZCL_TUYA_DATATYPE_BOOL &&
               values[1].len == 1 && values[1].data &&
               values[1].data[0] == 1,
           "tuya report dp4 bool");
  }

  const uint8_t seqOnly[] = {0x00, 0x01};
  expect(zclParseTuyaDpReport(seqOnly, sizeof(seqOnly), values, 4) == 0,
         "tuya report sequence only");
  const uint8_t shortSeq[] = {0x00};
  expect(zclParseTuyaDpReport(shortSeq, sizeof(shortSeq), values, 4) == -1,
         "tuya report short sequence rejected");
  const uint8_t truncatedHeader[] = {0x00, 0x00, 0x01, 0x02, 0x00};
  expect(zclParseTuyaDpReport(truncatedHeader, sizeof(truncatedHeader),
                              values, 4) == -1,
         "tuya report truncated header rejected");
  const uint8_t truncatedValue[] = {0x00, 0x00, 0x01, 0x02,
                                    0x00, 0x04, 0x00, 0x00};
  expect(zclParseTuyaDpReport(truncatedValue, sizeof(truncatedValue), values,
                              4) == -1,
         "tuya report truncated value rejected");
  const uint8_t badLength[] = {0x00, 0x00, 0x01, 0x00, 0x01, 0x00};
  expect(zclParseTuyaDpReport(badLength, sizeof(badLength), values, 4) == -1,
         "tuya report oversized length rejected");
  expect(zclParseTuyaDpReport(payload, sizeof(payload), values, 1) == -1,
         "tuya report item overflow rejected");

  uint8_t zclType = 0;
  uint8_t raw[8];
  uint8_t rawLen = 0;
  bool numeric = false;
  int64_t signedValue = 0;
  uint64_t unsignedValue = 0;

  const uint8_t number500[] = {0x00, 0x00, 0x01, 0xF4};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_NUMBER, number500, 4,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_INT32 && rawLen == 4 && numeric &&
             signedValue == 500 && raw[0] == 0xF4 && raw[1] == 0x01 &&
             raw[2] == 0x00 && raw[3] == 0x00,
         "tuya number positive");

  const uint8_t numberNeg[] = {0xFF, 0xFF, 0xFF, 0x9C};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_NUMBER, numberNeg, 4,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_INT32 && rawLen == 4 && numeric &&
             signedValue == -100 && raw[0] == 0x9C && raw[1] == 0xFF &&
             raw[2] == 0xFF && raw[3] == 0xFF,
         "tuya number negative");

  const uint8_t number16[] = {0xFF, 0x9C};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_NUMBER, number16, 2,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_INT32 && rawLen == 4 && numeric &&
             signedValue == -100 && raw[0] == 0x9C && raw[1] == 0xFF &&
             raw[2] == 0xFF && raw[3] == 0xFF,
         "tuya number sign extension");

  const uint8_t boolTrue[] = {0x01};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_BOOL, boolTrue, 1, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_BOOL && rawLen == 1 && numeric &&
             unsignedValue == 1 && raw[0] == 1,
         "tuya bool");

  const uint8_t enumValue[] = {0x02};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_ENUM, enumValue, 1, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_ENUM8 && rawLen == 1 && numeric &&
             unsignedValue == 2 && raw[0] == 2,
         "tuya enum");

  const uint8_t bitmapValue[] = {0x01, 0x02, 0x03, 0x04};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_BITMAP, bitmapValue, 4,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_BITMAP32 && rawLen == 4 && numeric &&
             unsignedValue == 0x01020304u && raw[0] == 0x04 &&
             raw[1] == 0x03 && raw[2] == 0x02 && raw[3] == 0x01,
         "tuya bitmap big-endian to little-endian");

  const uint8_t stringValue[] = {'a', 'b', 'c'};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_STRING, stringValue, 3,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_CHAR_STRING && rawLen == 3 && !numeric &&
             memcmp(raw, "abc", 3) == 0,
         "tuya string");

  const uint8_t rawValue[] = {0xDE, 0xAD, 0xBE, 0xEF};
  expect(zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_RAW, rawValue, 4, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue) &&
             zclType == ZCL_TYPE_OCTET_STRING && rawLen == 4 && !numeric &&
             memcmp(raw, rawValue, 4) == 0,
         "tuya raw octets");

  const uint8_t unknown[] = {0x01};
  expect(!zclDecodeTuyaDpValue(0x06, unknown, 1, zclType, raw, rawLen,
                              numeric, signedValue, unsignedValue),
         "tuya unknown datatype rejected");
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_BOOL, unknown, 0, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya empty bool rejected");
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_RAW, rawValue, 0, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya empty raw rejected");
  const uint8_t tooMany[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_RAW, tooMany, 9, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya raw over 8 bytes rejected");
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_STRING, tooMany, 9, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya string over 8 bytes rejected");
  const uint8_t tooLongNumber[] = {0, 0, 0, 0, 1};
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_NUMBER, tooLongNumber, 5,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya number over 4 bytes rejected");
  const uint8_t tooLongBitmap[] = {1, 2, 3, 4, 5};
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_BITMAP, tooLongBitmap, 5,
                              zclType, raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya bitmap over 4 bytes rejected");
  expect(!zclDecodeTuyaDpValue(ZCL_TUYA_DATATYPE_BOOL, nullptr, 1, zclType,
                              raw, rawLen, numeric, signedValue,
                              unsignedValue),
         "tuya null data rejected");
}


static void testAttrNumbersAndNames() {
  double out = 0.0;
  const uint8_t tempRaw[2] = {0xE0, 0x09};  // 2528 -> 25.28 °C
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_TEMPERATURE, 0x0000,
                             ZCL_TYPE_INT16, tempRaw, 2, false, 0, 0, out) &&
             fabs(out - 25.28) < 0.001,
         "temperature normalized to hundredths");
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_TEMPERATURE, 0x0000,
                             ZCL_TYPE_INT16, tempRaw, 2, true, -1,
                             ZIGBEEUNIT_C, out) &&
             fabs(out - 252.8) < 0.01,
         "profile scaling overrides built-in rule");

  const uint8_t boolRaw[1] = {1};
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_ON_OFF, 0x0000, ZCL_TYPE_BOOL,
                             boolRaw, 1, true, 0, ZIGBEEUNIT_BOOL, out) &&
             out == 1.0,
         "bool unit normalizes to 0/1");

  const uint8_t illumZero[2] = {0x00, 0x00};
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_ILLUMINANCE, 0x0000,
                             ZCL_TYPE_UINT16, illumZero, 2, false, 0, 0,
                             out) &&
             out == 0.0,
         "zero illuminance is zero");
  const uint8_t illumRaw[2] = {0x10, 0x27};  // 10000
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_ILLUMINANCE, 0x0000,
                             ZCL_TYPE_UINT16, illumRaw, 2, false, 0, 0,
                             out) &&
             fabs(out - pow(10.0, 0.9999)) < 0.01,
         "illuminance logarithmic scale");

  const uint8_t humRaw[2] = {0x88, 0x13};  // 5000 -> 50 %
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_HUMIDITY, 0x0000, ZCL_TYPE_UINT16,
                             humRaw, 2, false, 0, 0, out) &&
             fabs(out - 50.0) < 0.001,
         "humidity normalized to percent");
  const uint8_t voltRaw[1] = {33};
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_POWER, 0x0020, ZCL_TYPE_UINT8,
                             voltRaw, 1, false, 0, 0, out) &&
             fabs(out - 3.3) < 0.001,
         "power voltage normalized to volts");
  const uint8_t batteryRaw[1] = {101};
  expect(zclDecodeAttrNumber(ZCL_CLUSTER_POWER, 0x0021, ZCL_TYPE_UINT8,
                             batteryRaw, 1, false, 0, 0, out) &&
             fabs(out - 50.5) < 0.001,
         "power percentage normalized");

  const float single = 12.5f;
  uint8_t singleRaw[4];
  memcpy(singleRaw, &single, sizeof(single));
  expect(zclDecodeAttrNumber(0x0402, 0x1234, ZCL_TYPE_SINGLE, singleRaw, 4,
                             false, 0, 0, out) &&
             fabs(out - 12.5) < 0.001,
         "single float decoded");
  const uint8_t strRaw[3] = {'a', 'b', 'c'};
  expect(!zclDecodeAttrNumber(0x0000, 0x0004, ZCL_TYPE_CHAR_STRING, strRaw,
                              3, false, 0, 0, out),
         "string attribute is not numeric");
  const uint8_t bytesRaw[2] = {0xAA, 0xBB};
  expect(!zclDecodeAttrNumber(0x0000, 0x0004, ZCL_TYPE_OCTET_STRING, bytesRaw,
                              2, false, 0, 0, out),
         "octet attribute is not numeric");

  uint16_t cluster = 0;
  uint16_t attr = 0;
  expect(zclResolveAttrName("Temperature", cluster, attr) &&
             cluster == 0x0402 && attr == 0x0000,
         "temperature name lookup is case-insensitive");
  expect(zclResolveAttrName("battery", cluster, attr) &&
             cluster == 0x0001 && attr == 0x0021,
         "battery name lookup");
  expect(zclResolveAttrName("power", cluster, attr) && cluster == 0x0B04 &&
             attr == 0x050B,
         "power name lookup");
  expect(zclResolveAttrName("zone", cluster, attr) && cluster == 0x0500 &&
             attr == 0x0002,
         "zone name lookup");
  expect(!zclResolveAttrName("missing", cluster, attr),
         "unknown attribute name rejected");

  ZigbeeProfile profile;
  memset(&profile, 0, sizeof(profile));
  profile.attrCount = 1;
  profile.attrs[0].endpoint = 2;
  profile.attrs[0].cluster = 0x0402;
  profile.attrs[0].attr = 0x0000;
  strcpy(profile.attrs[0].name, "RoomTemp");
  const ZigbeeAttrDef* def = zigbeeProfileFindAttrByName(profile, "roomtemp");
  expect(def && def->endpoint == 2 && def->cluster == 0x0402 &&
             def->attr == 0x0000,
         "profile attribute name lookup");
  expect(!zigbeeProfileFindAttrByName(profile, "other"),
         "unknown profile attribute name rejected");
}

static void testBridgeConfig() {
  ZigbeeModeConfig config;
  zigbeeModeConfigDefault(config);
  expect(sizeof(config) == 4, "zigbee mode config packed size");
  expect(config.mode == ZIGBEE_MODE_NATIVE && config.port == 6638,
         "zigbee mode config defaults");
  expect(zigbeeModeIsValid(ZIGBEE_MODE_NATIVE) &&
             zigbeeModeIsValid(ZIGBEE_MODE_BRIDGE) &&
             !zigbeeModeIsValid(2),
         "zigbee mode validation");
  expect(zigbeePortIsValid(1) && zigbeePortIsValid(65535) &&
             !zigbeePortIsValid(0),
         "zigbee port validation");
  config.mode = 7;
  config.port = 0;
  zigbeeModeConfigSanitize(config);
  expect(config.mode == ZIGBEE_MODE_NATIVE && config.port == 6638,
         "zigbee mode config sanitize");
}

int main() {
  testBridgeConfig();
  testZnpFrames();
  testZclHeaderAndBuilders();
  testZclParsers();
  testZclTypes();
  testZclTuya();
  testProfileCodec();
  testZdoBindPayload();
  testConfigureReporting();
  testAttrNumbersAndNames();

  if (failures == 0) {
    printf("test_zigbee: ok\n");
    return 0;
  }
  printf("test_zigbee: %d failure(s)\n", failures);
  return 1;
}
