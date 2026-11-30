#pragma once

void initSosButton();
// True once after a 3-second hold.
bool readSosTriggered();
// Milliseconds the button is currently held (0 when not pressed). Used to
// cancel an active SOS with a 2-second hold.
unsigned long sosButtonHeldMs();

