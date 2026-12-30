// Send Zigbee commands to a device.
// Replace 11688 with the device short address (decimal) from the Zigbee page.
if (zigbeeCmd(11688, ZIGBEE_ON)) {
  log('on queued');
}
wait(500);
if (zigbeeCmd(11688, ZIGBEE_LEVEL, 127)) {
  log('level queued');
}
wait(500);
if (zigbeeCmd(11688, ZIGBEE_TOGGLE)) {
  log('toggle queued');
}
