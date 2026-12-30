// Log Zigbee events and report the coordinator device count at startup.
log('zigbee', zigbeeCount());

on('zigbee_join', (short, ieee_lo, ieee_hi) => {
  log('zigbee_join', short, ieee_lo, ieee_hi);
});

on('zigbee_attr', (short, cluster, attr, value) => {
  log('zigbee_attr', short, cluster, attr);
  log('zigbee value', value);
});

on('zigbee_leave', (short) => {
  log('zigbee_leave', short);
});

on('zigbee_action', (short, action, value) => {
  log('zigbee_action', short, action, value);
});
