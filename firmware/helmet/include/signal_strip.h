#pragma once

// WS2812B rescue signal strip. It is intentionally an outward-facing signal,
// not a wearer status display: off normally, amber for a manual warning, and
// red for an SOS / impact emergency.
void initSignalStrip();
void updateSignalStrip();
void setSignalStripWarning(bool enabled);
void setSignalStripEmergency(bool enabled);
bool isSignalStripEmergency();
bool isSignalStripActive();
bool signalStripDriverReady();
void runSignalStripSelfTest();
