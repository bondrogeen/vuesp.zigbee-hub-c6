#ifndef VUESP_SCRIPT_MANIFEST_H
#define VUESP_SCRIPT_MANIFEST_H

#include <stdint.h>

#include "../const/features.h"
#include "../runner/bytecode/BytecodeCapabilities.h"

// AUTO-GENERATED from vuesp.config.yaml — do not edit by hand.
// Run: node scripts/generators/config.mjs

struct ScriptLimits {
  uint8_t maxSavedScripts;
  uint8_t cacheSlots;
  uint8_t maxScripts;
  uint8_t maxContexts;
  uint16_t maxCodeBytes;
  uint16_t stackSize;
  uint16_t scratchBytes;
  uint8_t maxStringLen;
  uint8_t maxArrayLen;
  uint8_t vars[8];  // u, i, f, s, a, p, e, c
  uint8_t maxEventParams;
  uint16_t instrPerTick;
  uint16_t usPerTick;
  uint16_t updateBudgetUs;
};

static const ScriptLimits kScriptLimits = {
    VBC_MAX_SAVED_SCRIPTS,
    VBC_CACHE_SLOTS,
    VBC_MAX_SCRIPTS,
    VBC_MAX_CONTEXTS,
    VBC_MAX_CODE_BYTES,
    VBC_STACK_SIZE,
    VBC_SCRATCH_BYTES,
    MAX_STRING_LEN,
    MAX_ARRAY_SIZE,
    {MAX_UINT_VARS, MAX_INT_VARS, MAX_FLOAT_VARS, MAX_STRING_VARS, MAX_ARRAY_VARS,
     40, 4, 4},
    MAX_EVENT_PARAMS,
    32,
    300,
    3000,
};

static const vuesp::bytecode::EventSpec kScriptEvents[] = {
    {1, "btn", 2, "gpio,value", "button edge", false},
    {2, "btn_c", 3, "gpio,value,count", "button click", false},
    {3, "btn_l", 2, "gpio,value", "button long press", false},
    {4, "btn_r", 2, "gpio,value", "button hold repeat", false},
    {6, "time", 2, "hours,minutes", "uptime clock", false},
    {10, "udp", 3, "peer,type,size", "UDP packet", false},
    {30, "remote", 0, "", "remote event from peer", true},
    {8, "zigbee_attr", 4, "short,cluster,attr,value", "Zigbee attribute report", false},
    {9, "zigbee_join", 3, "short,ieee_lo,ieee_hi", "Zigbee device joined", false},
    {11, "zigbee_leave", 1, "short", "Zigbee device left", false},
    {12, "zigbee_action", 3, "short,action,value", "Zigbee button action", false},
};

static const vuesp::bytecode::FunctionSpec kScriptFunctions[] = {
    {1, "fade", 3, 3, vuesp::bytecode::VALUE_INT, "PWM fade"},
    {2, "udp", 2, 2, vuesp::bytecode::VALUE_INT, "send UDP data"},
    {3, "subscribe", 2, 3, vuesp::bytecode::VALUE_INT, "subscribe to peer event"},
    {4, "unsubscribe", 1, 2, vuesp::bytecode::VALUE_INT, "unsubscribe from peer event"},
    {5, "emit", 2, 2, vuesp::bytecode::VALUE_INT, "publish typed event"},
    {8, "getData", 1, 1, vuesp::bytecode::VALUE_ANY, "read event payload"},
    {14, "ds", 1, 1, vuesp::bytecode::VALUE_FLOAT, "Dallas temperature"},
    {15, "dsCount", 0, 0, vuesp::bytecode::VALUE_UINT, "Dallas sensor count"},
    {9, "zigbeePermit", 1, 1, vuesp::bytecode::VALUE_INT, "permit join Zigbee devices for seconds"},
    {10, "zigbeeCmd", 2, 4, vuesp::bytecode::VALUE_INT, "Zigbee command (short, command, value?, endpoint?)"},
    {11, "zigbeeRead", 2, 2, vuesp::bytecode::VALUE_INT, "Zigbee read attribute by name (short, attr)"},
    {12, "zigbeeCount", 0, 0, vuesp::bytecode::VALUE_UINT, "Zigbee device count"},
    {17, "zigbeeValue", 2, 2, vuesp::bytecode::VALUE_FLOAT, "Zigbee attribute value by name (short, attr)"},
    {18, "zigbeeRaw", 4, 5, vuesp::bytecode::VALUE_INT, "raw Zigbee command (short, endpoint, cluster, command, payloadHex?)"},
};

static const uint8_t kScriptEventCount =
    (uint8_t)(sizeof(kScriptEvents) / sizeof(kScriptEvents[0]));
static const uint8_t kScriptFunctionCount =
    (uint8_t)(sizeof(kScriptFunctions) / sizeof(kScriptFunctions[0]));

#endif
