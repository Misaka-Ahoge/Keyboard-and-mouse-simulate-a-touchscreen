#pragma once
struct Reg { uint32_t val; };
struct FakeDwc {
  struct { uint32_t frnum; } hfnum_reg;
  Reg gahbcfg_reg, gintsts_reg, gintmsk_reg, hprt_reg, pcgcctl_reg, haint_reg, haintmsk_reg;
  struct { Reg hcchar_reg, hcint_reg, hcintmsk_reg, hctsiz_reg; } host_chans[8];
};
inline FakeDwc USB_DWC = {};
