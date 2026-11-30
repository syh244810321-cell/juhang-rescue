#pragma once

/**
 * Local-network PCM16 media bridge.  It is intentionally independent from
 * MQTT and LiveKit: the endpoint/device identity stay the same when a future
 * public media gateway replaces the local Spring Boot address.
 */
bool initEdgeMedia();
void updateEdgeMedia();

// Exclusively reserve mic/speaker/network for a local AI turn. Existing
// bridge I/O drains with a bounded wait; no intercom data is consumed while
// paused. Recursive so a nested status prompt can share the same owner.
class ScopedEdgeMediaPause {
 public:
  ScopedEdgeMediaPause();
  ~ScopedEdgeMediaPause();
  bool acquired() const { return acquired_; }
  ScopedEdgeMediaPause(const ScopedEdgeMediaPause&) = delete;
  ScopedEdgeMediaPause& operator=(const ScopedEdgeMediaPause&) = delete;
 private:
  bool acquired_ = false;
  bool locked_ = false;
};
