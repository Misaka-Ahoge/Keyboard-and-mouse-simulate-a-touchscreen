#include "touch_board.inc"

void drain() {
  ready = true;
  for (int i = 0; i < 100; ++i) { ++tick; assert(serviceContacts()); }
}

void clean() {
  mounted = ready = true;
  releaseLocal();
  drain();
  reports.clear();
  paused = false;
  mode = pm::Local;
  hasProfile = keyArmed = mouseArmed = true;
  memset(keys, 0, sizeof(keys));
  mouseButtons = 0;
  profile = {};
  profile.width = 1920;
  profile.height = 1080;
  profile.high = {32767,32767};
  profile.radius = .1f;
  profile.speedX = profile.speedY = 1.f;
  profile.directions[0] = 26;
  lastLink = millis();
}

void isolation() {
  clean();
  TouchOwner first, next;
  assert(contacts.press(first, OwnerType::Button, 0, 4, 10, 10));
  auto old = first;
  assert(contacts.press(first, OwnerType::Button, 0, 4, 12, 12));
  assert(reports.size() == 1 && reports[0][2] == 10);
  assert(!contacts.press(next, OwnerType::Macro, 3, 4, 20, 20));
  assert(!contacts.move(next, 100, 100));
  auto other = first;
  other.index++;
  assert(!contacts.finish(other));
  assert(contacts.finish(first));
  assert(contacts.press(next, OwnerType::Macro, 3, 4, 20, 20));
  assert(!contacts.finish(old) && !contacts.move(old, 30, 30));
  assert(contacts.finish(next));
  assert(contacts.press(first, OwnerType::Button, 0, 4, 11, 11));
  assert(!contacts.finish(old));
  assert(contacts.move(first, 13, 13));
  assert(contacts.finish(first));
}

void fullMapping() {
  clean();
  profile.count = 11;
  for (int i=0;i<11;i++) {
    uint8_t code = i<6 ? 4+i : 0xb0+i-6;
    profile.actions[i] = {code,100,100,0,false};
    if (i<6) keys[i+1] = code;
  }
  profile.rules[8].type = mapping::MouseDrag;
  mouseButtons = 31;
  updateButtons();
  for (int i=0;i<11;i++) assert(actionDown[i] == (i<8));
  TouchOwner joy, view;
  assert(contacts.press(joy, OwnerType::Joystick, 0, 1, 10, 10));
  assert(contacts.press(view, OwnerType::Camera, 0, 2, 20, 20));
  drain();
  assert(reports[reports.size()-2][47] == 10 && reports.back()[47] == 0);
  mouseButtons &= ~8; // waiting binding 9 cancelled
  keys[1] = 0;
  updateButtons();
  assert(actionDown[8] && !actionOwners[9] && !actionDown[10]);
  moveDragTouches(10,10);
  assert(dragPoint[8].x > 100);
  keys[2] = 0;
  updateButtons();
  assert(actionDown[10]);
  setPaused(true);
  assert(!actionOwners[8] && !contacts.move(joy,10,10));
  closeCursor();
}

void congestion() {
  clean();
  TouchOwner held, second, pulse, pendingOwner;
  assert(contacts.press(held, OwnerType::Button, 0, 4, 11, 11));
  assert(contacts.press(second, OwnerType::Button, 1, 5, 17, 17));
  ready = false;
  for (int i=0;i<15;i++) {
    assert(contacts.press(pulse, OwnerType::Tap, 2, 65, 13, 13));
    assert(contacts.finish(pulse));
  }
  assert(!contacts.press(pendingOwner, OwnerType::Button, 3, 7, 21, 21));
  ++tick;
  assert(contacts.move(held,31,31));
  assert(contacts.move(held,32,32));
  assert(contacts.finish(second)); // last free queue slot
  auto stale = held;
  assert(contacts.finish(held));   // retry after drain
  assert(!contacts.move(stale,33,33));
  drain();
  assert(reports.size() == 34);
  for (size_t i=0;i<33;i++) assert(reports[i][0] && reports[i][1]==4);
  assert(reports[32][2]==32 && reports[32][9]==0 && reports[32][10]==5);
  assert(reports[33][0]==0 && reports[33][1]==4 && reports[33][2]==32);
  assert(contacts.press(pendingOwner, OwnerType::Button, 3, 7, 21, 21));
  mounted = false;
  assert(!serviceContacts());
  mounted = true;
  assert(!contacts.move(pendingOwner, 12, 12));
}

void automationAndTimeout() {
  clean();
  profile.count = 2;
  for (int i=0;i<2;i++) {
    profile.actions[i] = {uint8_t(4+i),10,10,0,false};
    profile.rules[i].type = mapping::Macro;
    profile.rules[i].count = 1;
    keys[i+1] = 4+i;
  }
  updateButtons();
  updateAutomation();
  assert(automation[0].down && !automation[1].down);
  tick += 14;
  updateAutomation();
  assert(!automation[0].running && automation[1].down);
  tick += 14;
  updateAutomation();
  assert(!automation[1].running);
  TouchOwner busy[8];
  for (int i=0;i<8;i++) assert(contacts.press(busy[i],OwnerType::Button,i,4+i,1,1));
  keys[1] = keys[2] = 0;
  updateButtons();
  keys[1] = 4;
  updateButtons();
  updateAutomation();
  enqueueTap(0);
  updateDuplicateTaps();
  assert(tapOwner && !tapDown && automation[0].running);
  tick += 1001;
  updateAutomation();
  updateDuplicateTaps();
  assert(!tapOwner && !tapCount && !automation[0].running);
  assert(contacts.finish(busy[1]));
  profile.rules[1].type = mapping::Repeat;
  keys[2] = 5;
  updateButtons();
  updateAutomation();
  assert(automation[1].down);
  keys[2] = 0;
  updateButtons();
  assert(!actionOwners[1]);
  lastLink = millis()-pm::Timeout;
  loop();
  assert(!mode && !contacts.move(busy[0],10,10));
}

void remoteAndCursor() {
  clean();
  setMode(pm::PC);
  for (uint8_t i=0;i<12;i++) remoteEvent(0,i,100,100);
  assert(remoteContacts[9].down && !remoteContacts[10].down);
  remoteEvent(2,10,200,300);
  remoteEvent(1,11,0,0);
  remoteEvent(1,0,0,0);
  loop();
  assert(remoteContacts[10].down && !remoteContacts[11].owner);
  drain();
  assert(reports[reports.size()-2][1]==10 && reports[reports.size()-2][2]==200);
  setMode(pm::Local);
  setPaused(true);
  configBluetooth.screen = {1920,1080,0};
  updateCursor();
  updateCursorInput(0,0,false);
  updateCursorInput(0,0,true);
  assert(cursorDown);
  auto stale = cursorOwner;
  configBluetooth.screen.rotation = 1;
  updateCursor();
  assert(!cursorDown && !contacts.move(stale,10,10));
  setPaused(false);
  TouchOwner held;
  assert(contacts.press(held,OwnerType::Button,0,4,1,2));
  configBluetooth.screen = {};
  updateCursor();
  assert(contacts.move(held,50,50));
  assert(contacts.finish(held));
}

void cursorSpeedAndClick() {
  clean();
  setPaused(true);
  for (int speed = 5; speed <= 60; ++speed) {
    // The app sends scaled dimensions in its existing screen heartbeat.
    configBluetooth.screen = {uint16_t(lround(19200.0/speed)), uint16_t(lround(10800.0/speed)), 0};
    updateCursor();
    cursorPoint = {axisMax / 2.f, axisMax / 2.f};
    updateCursorInput(0, 0, false);
    updateCursorInput(20, -10, true);
    assert(cursorDown);
    assert(fabs((cursorPoint.x / axisMax - .5f) * 1920 - 2*speed) < .3);
    assert(fabs((cursorPoint.y / axisMax - .5f) * 1080 + speed) < .3);
    const auto &click = reports.back();
    assert(click[0] && click[1] == cursorId);
    assert(pm::u16(click.data()+2) == coord(cursorPoint.x));
    assert(pm::u16(click.data()+4) == coord(cursorPoint.y));
    updateCursorInput(0, 0, false);
    assert(!cursorDown);
  }
  closeCursor();
  puts("PASS board cursor motion and HID click alignment at all 56 speeds");
}

void motionAndWheel() {
  clean();
  profile.count = 1;
  profile.actions[0] = {0xb5,1,1,0,false};
  TouchOwner busy[8];
  for (int i=0;i<8;i++) assert(contacts.press(busy[i],OwnerType::Button,i+1,5+i,1,1));
  uint8_t wheel = 1;
  packet(pm::Wheel, &wheel, 1);
  updateButtons();
  assert(actionOwners[0] && !actionDown[0]);
  keys[1] = 26;
  updateJoystick();
  pending = {20,10};
  lastCameraMotion = millis();
  updateCamera();
  assert(joystick && camera);
  tick += WheelPulseMs;
  contacts.finish(busy[2]);
  updateButtons();
  assert(!actionOwners[0] && !actionDown[0]);
  tick += cameraIdleMs;
  updateCamera();
  assert(!camera && joystick);
  keys[1] = 0;
  updateJoystick();
  assert(!joystick);
}

void stress() {
  clean();
  tick = 0xfffff000u;
  TouchOwner actions[16] = {};
  bool down[16] = {};
  uint32_t seed = 901;
  for (int i=0;i<50000;i++) {
    ++tick;
    ready = i%97 >= 45;
    assert(contacts.poll());
    seed = 1664525u * seed + 1013904223u;
    int k = seed >> 28;
    if (actions[k] && (seed & 32)) {
      assert(contacts.finish(actions[k]));
      down[k] = false;
    } else if (down[k]) {
      assert(contacts.move(actions[k],i%32000,22));
    } else {
      down[k] = contacts.press(actions[k],OwnerType::Button,k,k+4,12,12);
    }
  }
  for (auto &o : actions) assert(contacts.finish(o));
  drain();
  // Validate all USB frames, including continuation packets, in delivery order.
  uint32_t held = 0;
  for (size_t i=0;i<reports.size();) {
    const auto &first = reports[i];
    const int n = first[47];
    assert(n >= 1 && n <= 8);
    if (n>5) {
      assert(i+1<reports.size() && reports[i+1][47]==0);
      assert(pm::u16(first.data()+45)==pm::u16(reports[i+1].data()+45));
    }
    uint32_t seen=0, next=0;
    for (int j=0;j<n;j++) {
      const auto *p = reports[i+j/5].data()+(j%5)*9;
      assert(p[1]>=4 && p[1]<20);
      uint32_t bit = 1u << p[1];
      assert(!(seen & bit));
      seen |= bit;
      if (p[0]) next |= bit;
      else assert(held & bit);
    }
    assert((held & seen)==held);
    held = next;
    i += n>5 ? 2 : 1;
  }
  assert(!held);
  printf("PASS 50000 touch operations, %zu USB reports, no lost releases\n", reports.size());
}

void tapIntervals() {
  clean();
  for (const char *name : {"single", "dual", "rate-single", "rate-dual", "tap-single", "tap-dual"}) {
    char path[80];
    snprintf(path, sizeof(path), ".build/tests/%s.bin", name);
    FILE *file = nullptr;
    assert(fopen_s(&file, path, "rb") == 0 && file);
    uint8_t data[pm::MaxSavedProfile] = {};
    const size_t n = fread(data, 1, sizeof(data), file);
    fclose(file);
    assert(decodeProfile(data, n, profile));
    assert(profile.actions[1].repeatedTouch && profile.actions[2].repeatedTouch);
    if (data[0] < 19) {
      assert(profile.actions[1].tapGap.sample() == 10);
      continue;
    }
    assert(profile.actions[1].tapGap.sample() == 5000 && profile.actions[2].tapGap.sample() == 5000);
    assert(profile.actions[4].tapGap.low == 30 && profile.actions[6].tapGap.high == 80);
    assert(profile.cursorRules[1] == 3 && profile.rules[3].steps[0] == 1);
    Profile bad;
    assert(!decodeProfile(data, n-1, bad));
    auto key = data[n-5];
    data[n-5] = data[n-10];
    assert(!decodeProfile(data, n, bad));
    data[n-5] = key;
    data[n-1] = 255;
    assert(!decodeProfile(data, n, bad));
  }
  tick = 0xffffff00u;
  auto checkDown = [](uint8_t i) {
    updateDuplicateTaps();
    assert(tapDown && tapOwner.index == i);
  };
  auto lift = []() {
    ++tick;
    updateDuplicateTaps();
    assert(!tapDown);
  };
  auto waitUntil = [](uint32_t at) {
    tick = at-1;
    updateDuplicateTaps();
    assert(!tapDown);
    ++tick;
  };
  keys[1] = profile.actions[1].key;
  updateButtons();
  checkDown(1);
  lift();
  const auto finishAt = tick + 5000;
  // A second press waiting behind a 5 s pause must not replay after expiry.
  const uint32_t expiredBefore = tapExpired;
  enqueueTap(1);
  enqueueTap(2);
  keys[2] = profile.actions[4].key;
  updateButtons();
  tick += 10;
  checkDown(4);
  lift();
  waitUntil(tick + 30);
  checkDown(5);
  useUpperBound = true;
  lift();
  useUpperBound = false;
  waitUntil(tick + 80);
  checkDown(6);
  lift();
  waitUntil(finishAt);
  checkDown(2);
  lift();
  tick += 10;
  updateDuplicateTaps();
  assert(!tapDown && tapExpired == expiredBefore + 2);
  assert(!tapCount);
  profile.actions[1].key = profile.actions[2].key = 0xb5;
  tick += 10;
  wheelUpUntil = tick + WheelPulseMs;
  duplicateHeld[1] = duplicateHeld[2] = false;
  updateButtons();
  checkDown(1);
  lift();
  waitUntil(tick + 5000);
  checkDown(2);
  lift();
  assert(!tapCount);
  puts("PASS app -> board: legacy, fixed, randomized, concurrent keys, wheel and timer wrap");
}

int main() {
  tapIntervals();
  isolation();
  fullMapping();
  congestion();
  automationAndTimeout();
  remoteAndCursor();
  cursorSpeedAndClick();
  motionAndWheel();
  stress();
  puts("PASS touch ownership, FIFO, reservations, cancellations, HID pressure and resets");
}
