#pragma once
#include <stdint.h>

struct TouchFrame {
  static constexpr uint8_t MaxContacts = 10;
  static constexpr uint8_t ContactsPerReport = 5;
  static constexpr uint8_t ContactBytes = 9;
  static constexpr uint8_t ScanTimeOffset = ContactsPerReport * ContactBytes;
  static constexpr uint8_t CountOffset = ScanTimeOffset + 2;
  static constexpr uint8_t ReportBytes = CountOffset + 1;
  static constexpr uint8_t MaxReports = (MaxContacts + ContactsPerReport - 1) / ContactsPerReport;

  uint8_t reports[MaxReports][ReportBytes] = {};
  uint8_t contacts = 0;
  // Local bookkeeping, never serialized. A frame changes at most one
  // finger, except for an explicit release-all.
  uint16_t released = 0, pressed = 0;
  uint16_t actionKey = 0; // Zero for movement and explicit reset.

  uint8_t *addContact() {
    const uint8_t index = contacts++;
    return reports[index / ContactsPerReport] + (index % ContactsPerReport) * ContactBytes;
  }

  uint8_t reportCount() const { return contacts > ContactsPerReport ? 2 : 1; }

  void finish(uint16_t scanTime) {
    // Only the first report announces the total. Continuations share its scan time.
    reports[0][CountOffset] = contacts;
    for (uint8_t i = 0; i < reportCount(); ++i) {
      reports[i][ScanTimeOffset] = uint8_t(scanTime);
      reports[i][ScanTimeOffset + 1] = uint8_t(scanTime >> 8);
    }
  }
};

// Queue whole frames so a continuation is never interleaved with another frame.
class TouchFrames {
  struct Entry { TouchFrame frame; bool move = false; } frames[32];
  uint8_t head = 0, tail = 0, report = 0;
public:
  constexpr uint8_t size() const { return (head + 32 - tail) % 32; }
  const TouchFrame &frontFrame() const { return frames[tail].frame; }
  bool starting() const { return report == 0; }
  const uint8_t *front(uint16_t scanTime) {
    // Timestamp both packets together when the frame actually starts.
    if (starting()) frames[tail].frame.finish(scanTime);
    return frames[tail].frame.reports[report];
  }
  bool advance() {
    if (++report < frames[tail].frame.reportCount()) return false;
    report = 0;
    tail = (tail + 1) % 32;
    return true;
  }
  void reset() { head = tail = report = 0; }
  bool push(const TouchFrame &frame, bool move) {
    const uint8_t previous = (head + 31) % 32;
    const bool alreadySending = previous == tail && report != 0;
    const bool replace = move && size() && frames[previous].move && !alreadySending;
    const uint8_t next = (head + 1) % 32;
    if (!replace && next == tail) return false;
    frames[replace ? previous : head] = {frame, move};
    if (!replace) head = next;
    return true;
  }
};
