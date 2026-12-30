// Read Zigbee device attributes by name and log the last known values.
// Replace 11688 with the device short address (decimal) from the Zigbee page.
zigbeeRead(11688, 'temperature');
zigbeeRead(11688, 'humidity');
zigbeeRead(11688, 'battery');
zigbeeRead(11688, 'voltage');
wait(500);
log('temperature', zigbeeValue(11688, 'temperature'));
log('humidity', zigbeeValue(11688, 'humidity'));
log('battery', zigbeeValue(11688, 'battery'));
log('voltage', zigbeeValue(11688, 'voltage'));
