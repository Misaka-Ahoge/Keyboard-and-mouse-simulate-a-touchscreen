#pragma once
#include <stdint.h>

namespace pmusb {
constexpr uint32_t StallMs = 600;
constexpr uint32_t RxRetryMs = 100;
constexpr uint32_t MaxSampleGapMs = 100;
constexpr unsigned ChannelCount = 8;
constexpr uint32_t RxLevel = 1u << 4;

struct Channel {
  uint32_t characteristics = 0, interrupts = 0, mask = 0, size = 0;
};

struct HostRegisters {
  uint32_t ahb = 0, status = 0, mask = 0, port = 0, clock = 0;
  uint32_t channelStatus = 0, channelMask = 0;
  Channel channels[ChannelCount];

  bool stablePort() const {
    constexpr uint32_t connectedEnabled = (1u << 0) | (1u << 2);
    constexpr uint32_t transition = (1u << 1) | (1u << 3) | (1u << 4) |
                                    (1u << 5) | (1u << 7) | (1u << 8);
    return (port & connectedEnabled) == connectedEnabled && !(port & transition) &&
           !channelStatus && channelMask && !(channelMask >> ChannelCount);
  }
  bool rxPending() const {
    // Host, global interrupt enabled, slave FIFO mode (DMA disabled).
    return stablePort() && (ahb & 0x21u) == 1 && (status & (1u | RxLevel)) == (1u | RxLevel);
  }
  uint32_t halting() const {
    uint32_t bits = 0;
    for (unsigned i = 0; i < ChannelCount; ++i) {
      const auto &c = channels[i];
      if ((channelMask & (1u << i)) && (c.characteristics >> 30) == 3 &&
          !c.interrupts && (c.mask & 2)) bits |= 1u << i;
    }
    return bits;
  }
};

struct StallSample {
  uint32_t at = 0, frame = 0, transfers = 0, topology = 0;
  uint32_t channelMask = 0;
  uint32_t haltMask = 0;
  bool maskedRx = false, pendingRx = false, legacyStall = false;
  uint32_t characteristics[ChannelCount] = {}, sizes[ChannelCount] = {};

  void capture(const HostRegisters &regs) {
    if (!regs.stablePort()) return;
    channelMask = regs.channelMask;
    haltMask = regs.halting();
    pendingRx = regs.rxPending();
    maskedRx = pendingRx && !(regs.mask & RxLevel);
    for (unsigned i = 0; i < ChannelCount; ++i) {
      if (!(channelMask & (1u << i))) continue;
      characteristics[i] = regs.channels[i].characteristics;
      sizes[i] = regs.channels[i].size;
    }
  }

  bool sameTransfers(const StallSample &other) const {
    if (transfers != other.transfers || topology != other.topology ||
        channelMask != other.channelMask || haltMask != other.haltMask)
      return false;
    for (unsigned i = 0; i < ChannelCount; ++i) {
      if (characteristics[i] != other.characteristics[i] || sizes[i] != other.sizes[i]) return false;
    }
    return true;
  }
};

class StallDetector {
  StallSample previous;
  uint32_t since = 0;
  bool tracking = false, retried = false, rxFault = false;

public:
  uint32_t observe(const StallSample &sample) {
    const bool continuous = tracking && sample.frame != previous.frame &&
                            sample.at - previous.at <= MaxSampleGapMs && sample.sameTransfers(previous);
    // Hold the original deadline if unmasking alone did not clear the FIFO
    // or the same halt requests. A normal NAK or an idle keyboard is harmless.
    const bool stillBlocked = continuous && retried && (sample.pendingRx || sample.haltMask);
    const bool rx = sample.maskedRx || stillBlocked;
    tracking = sample.channelMask && (rx || sample.legacyStall);
    if (!continuous || !tracking || rx != rxFault) {
      since = sample.at;
      retried = false;
    }
    rxFault = rx;
    previous = sample;
    return sample.at - since;
  }
  bool shouldRetry() const {
    return tracking && previous.maskedRx && !retried && previous.at - since >= RxRetryMs;
  }
  void markRetried() { retried = true; }
  bool isRxFault() const { return rxFault; }
};

inline bool restartDue(uint32_t duration, uint32_t age, bool unchanged) {
  return duration >= StallMs && age <= MaxSampleGapMs && unchanged;
}
}
