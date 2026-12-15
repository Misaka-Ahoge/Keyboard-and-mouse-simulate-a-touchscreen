#pragma once
#include <stdint.h>

namespace pmusb {
constexpr uint32_t StallMs = 600;
constexpr uint32_t MaxSampleGapMs = 100;
constexpr unsigned ChannelCount = 8;

struct StallSample {
  uint32_t at = 0, frame = 0, transfers = 0, topology = 0;
  uint32_t channelMask = 0;
  uint32_t characteristics[ChannelCount] = {}, sizes[ChannelCount] = {};

  bool sameTransfers(const StallSample &other) const {
    if (transfers != other.transfers || topology != other.topology || channelMask != other.channelMask)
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
  bool tracking = false;

public:
  uint32_t observe(const StallSample &sample) {
    if (!sample.channelMask) {
      tracking = false;
      return 0;
    }
    if (!tracking || sample.frame == previous.frame || sample.at - previous.at > MaxSampleGapMs ||
        !sample.sameTransfers(previous)) {
      since = sample.at;
      tracking = true;
    }
    previous = sample;
    return sample.at - since;
  }
};
}
