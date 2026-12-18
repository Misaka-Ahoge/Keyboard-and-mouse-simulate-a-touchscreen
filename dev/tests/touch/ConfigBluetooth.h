#pragma once
struct ConfigBluetooth {
  struct Screen { uint16_t width, height; uint8_t rotation; };
  Screen screen = {};
  Screen cursorScreen() { return screen; }
  bool openCursor() { return true; }
  bool notifyCursor(int,int,bool,int,bool) { return true; }
  void closeCursor() { screen = {}; }
  template<class T> void tick(T) {}
} configBluetooth;
