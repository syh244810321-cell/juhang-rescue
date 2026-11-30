#pragma once

enum class HeadlampMode {
  Auto,
  ForceOn,
  ForceOff,
};

void initHeadlamp();
void updateHeadlamp(bool environmentIsDark);
void setHeadlampMode(HeadlampMode mode);
HeadlampMode getHeadlampMode();
bool isHeadlampOn();

// Sets the headlamp MOS directly without touching the Auto/Force mode state.
// Used by the voice module's helmet_actions wrapper for spoken on/off commands.
void setHeadlampRaw(bool on);
