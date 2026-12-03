#ifndef NARSIL_HEAD_LIGHT_H_
#define NARSIL_HEAD_LIGHT_H_

#include <string>

#include "narsil/light_protocol.h"

// Registers the room-light MCP tools. The head carries each command to the bulbs
// over Bluetooth; the belly only sends it down the head link.
void StartHeadLight();

// Sends `request` to the bulbs through the head, the path self.light.set takes. Returns "" once
// the head link took it, or the error in Spanish. Safe from any task.
std::string HeadLightSet(const head_light::Request& request);

// What the belly last sent to the light.
head_light::Status HeadLightStatus();

#endif  // NARSIL_HEAD_LIGHT_H_
