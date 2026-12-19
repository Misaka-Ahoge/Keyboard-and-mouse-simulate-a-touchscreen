#include "touch_board.inc"

void drain() {
  ready = true;
  for (int i = 0; i < 250; ++i) { ++tick; assert(serviceContacts()); }
}

void hostScreen(uint8_t state, uint32_t session, uint16_t generation, uint16_t w, uint16_t h, uint8_t rotation) {
  uint8_t packet[16] = {'P','M',2,state};
  memcpy(packet + 4, &session, 4);
  packet[8] = rotation;
  pm::put16(packet + 9, w);
  pm::put16(packet + 11, h);
  pm::put16(packet + 13, generation);
  for (int i = 0; i < 15; ++i) packet[15] ^= packet[i];
  cursorPort.rx.assign(packet, packet + 16);
}

void clean() {
  mounted = ready = true;
  releaseLocal();
  drain();
  reports.clear();
  reportTimes.clear();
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
  assert(reports.size()==2);
  tick += 5;
  assert(contacts.poll() && reports.size()==3);
  assert(reports[1][0] == 0 && reports[1][1] == reports[0][1]);
  assert(reports[2][0] && reports[2][1] != reports[0][1]);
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
  assert(!actionDown[8] && !actionOwners[9] && !actionDown[10]);
  assert(contacts.poll());
  tick += 49;
  updateButtons();
  assert(!actionDown[8]);
  ++tick;
  updateButtons();
  assert(actionDown[8] && !actionOwners[9] && !actionDown[10]);
  moveDragTouches(10,10);
  assert(dragPoint[8].x > 100);
  keys[2] = 0;
  updateButtons();
  assert(!actionDown[10]);
  drain();
  updateButtons();
  assert(actionDown[10]);
  setPaused(true);
  assert(!actionOwners[8] && !contacts.move(joy,10,10));
  closeCursor();
}

void congestion() {
  clean();
  TouchOwner held[10], pendingOwner;
  ready = false;
  // 19 frames followed by 6 MOVE/UP pairs fill the 31-frame queue.
  for (int i=0;i<10;i++) {
    ++tick;
    if (i) assert(contacts.move(held[0], 10+i, 11));
    assert(contacts.press(held[i], OwnerType::Remote, i, i, 10+i, 11));
  }
  for (int i=9;i>=4;i--) {
    ++tick;
    assert(contacts.move(held[0], 30+i, 11));
    assert(contacts.finish(held[i]));
  }
  assert(reports.empty());
  for (int i=3;i>0;--i) assert(contacts.finish(held[i]));
  auto stale = held[0];
  ++tick;
  assert(contacts.move(held[0],31,31));
  assert(contacts.move(held[0],32,32));
  assert(contacts.finish(held[0]));
  assert(!contacts.move(stale,33,33));
  assert(!contacts.press(pendingOwner, OwnerType::Remote, 10, 10, 21, 21));
  drain();
  unsigned frames = 0, released = 0;
  for (size_t i=0;i<reports.size();) {
    const int n = reports[i][47];
    assert(n && n<=10);
    ++frames;
    for (int j=0;j<n;++j) {
      const auto *p = reports.at(i+j/5).data()+(j%5)*9;
      if (p[0]) continue;
      assert(!(released & (1u << p[1])));
      released |= 1u << p[1];
      if (p[1] == reports.front()[1]) assert(p[2]==32 && p[4]==32);
    }
    i += n>5 ? 2 : 1;
  }
  assert(frames == 35 && released == 0x3ff);
  assert(contacts.press(pendingOwner, OwnerType::Remote, 10, 10, 21, 21));
  mounted = false;
  assert(!serviceContacts());
  mounted = true;
  assert(!contacts.move(pendingOwner, 12, 12));
}

void reuseTiming() {
  clean();
  TouchOwner fingers[10], wait;
  for (int i=0;i<10;++i) assert(contacts.press(fingers[i],OwnerType::Remote,i,i,10+i,11));
  drain();
  ready = false;
  contacts.reset();
  auto retry = [&]() { return contacts.press(wait,OwnerType::Remote,11,11,40,40); };
  const auto before = reports.size();
  tick += 100;
  assert(!retry() && reports.size()==before);
  ready = true;
  assert(!retry() && reports.size()==before+1 && reports.back()[47]==10);
  ready = false;
  tick += 100;
  assert(!retry());
  ready = true;
  assert(!retry() && reports.size()==before+2 && !reports.back()[47]);
  for (int i=0;i<10;++i) {
    const auto *p = reports[before+i/5].data()+9*(i%5);
    assert(!p[0] && p[1]==i);
  }
  ready = false;
  tick = 0xfffffff0u;
  assert(!retry());
  ready = true;
  assert(contacts.poll());
  tick += 49;
  assert(!retry());
  ++tick;
  assert(retry());
  assert(contacts.finish(wait));
  puts("PASS all-up, blocked USB, split frame completion, 49/50 ms and timer wrap");
}

void cancelDuringCooldown() {
  clean();
  TouchOwner busy[8], joy, view;
  for (int i=0;i<8;++i) assert(contacts.press(busy[i],OwnerType::Button,i+1,i+5,20,30));
  assert(contacts.finish(busy[0]));
  assert(contacts.poll());
  profile.count = 1;
  profile.actions[0] = {4,500,100,0,false};
  keys[1] = 4;
  updateButtons();
  assert(actionOwners[0] && !actionDown[0]);
  assert(contacts.press(joy,OwnerType::Joystick,0,1,10,10));
  assert(!contacts.press(view,OwnerType::Camera,0,2,20,20));
  tick += 5;
  assert(contacts.poll()); // both packets of the first button UP submitted
  assert(contacts.poll()); // endpoint ready again
  tick += 15;
  assert(contacts.press(view,OwnerType::Camera,0,2,20,20));
  keys[1] = 0;
  updateButtons();
  assert(!actionOwners[0]);
  drain();
  const auto before = reports.size();
  updateButtons();
  assert(!actionDown[0] && reports.size()==before);
  keys[1] = 4;
  updateButtons();
  assert(actionDown[0]);
  puts("PASS cooling shared slot preserves reservations and cancels released key");
}

void actionGap() {
  clean();
  // Keyboard only: swap ordinary bindings in a single input report.
  profile.count = 2;
  profile.actions[0] = {4,500,100,0,false};
  profile.actions[1] = {5,900,200,0,false};
  keys[1] = 4;
  updateButtons();
  assert(reports.size()==1 && reports[0][0]);
  keys[1] = 5;
  updateButtons();
  assert(reports.size()==2 && !reports[1][0] && reports[1][1]==reports[0][1]);
  tick += 4;
  subTickUs = 999;
  assert(contacts.poll() && reports.size()==2);
  ++tick;
  subTickUs = 0;
  assert(contacts.poll() && reports.size()==3 && reports[2][0]);
  assert(reportTimes[2]-reportTimes[1]==5 && reports[2][1]!=reports[1][1]);
  assert(uint16_t(pm::u16(reports[2].data()+45)-pm::u16(reports[1].data()+45))==50);
  keys[1] = 0;
  updateButtons();
  assert(reports.size()==4 && !reports.back()[0]); // own UP is immediate

  clean();
  TouchOwner a,b;
  assert(contacts.press(a,OwnerType::Button,0,4,100,100));
  assert(contacts.press(b,OwnerType::Button,1,5,200,200));
  assert(contacts.poll() && reports.size()==2); // no DOWN to DOWN delay
  ++tick;
  assert(contacts.move(b,250,250) && reports.size()==3);
  assert(contacts.finish(a) && reports.size()==3);
  tick += 3;
  assert(contacts.poll() && reports.size()==3);
  ++tick;
  assert(contacts.poll() && reports.size()==4);
  assert(reportTimes[3]-reportTimes[1]==5);
  assert(contacts.finish(b) && reports.size()==5); // no UP to UP delay
  assert(!reports.back()[0] && reports.back()[2]==250);
  puts("PASS keyboard swap, reverse order, 4999/5000 us, same-action UP, MOVE and chords");
}

void queuedGap() {
  clean();
  TouchOwner held[6], replacement;
  for (int i=0;i<6;++i) assert(contacts.press(held[i],OwnerType::Button,i,4+i,10+i,11));
  drain();
  const auto before = reports.size();
  ready = false;
  assert(contacts.finish(held[0]));
  assert(contacts.press(replacement,OwnerType::Button,6,10,45,46));
  assert(contacts.finish(replacement)); // short tap retains both edges
  tick += 80;
  ready = true;
  assert(contacts.poll() && reports.size()==before+2 && !reports.back()[47]);
  ready = false;
  tick += 80;
  assert(contacts.poll() && reports.size()==before+2);
  ready = true;
  assert(contacts.poll() && reports.size()==before+2);
  tick += 4;
  assert(contacts.poll() && reports.size()==before+2);
  ++tick;
  assert(contacts.poll() && reports.size()==before+4);
  assert(reports[before+2][47]==6 && !reports.back()[47]);
  assert(reportTimes[before+2]==tick && reportTimes[before+3]==tick);
  assert(contacts.poll() && reports.size()==before+6);
  // Clear the connection while a new press is waiting on its gap.
  assert(contacts.press(replacement,OwnerType::Button,7,11,60,60));
  assert(reports.size()==before+6);
  mounted = false;
  assert(!serviceContacts());
  mounted = true;
  drain();
  assert(reports.size()==before+6);
  puts("PASS queued tap, split frame, USB completion starts gap and disconnect cancels waiting reports");
}

void delayedTapAndCamera() {
  clean();
  profile.count = 2;
  for (int i=0;i<2;++i) {
    profile.actions[i] = {9,uint16_t(300+i*800),400,0,true};
    profile.actions[i].tapGap = {40,80};
    enqueueTap(i);
  }
  ready = false;
  updateDuplicateTaps();
  tick += 100;
  updateDuplicateTaps();
  assert(tapDown && tapOwner && reports.empty());
  ready = true;
  assert(contacts.poll() && reports.size()==1);
  tick += 9;
  updateDuplicateTaps();
  assert(tapOwner);
  ++tick;
  ready = false;
  updateDuplicateTaps();
  assert(tapDown && !tapOwner);
  tick += 90;
  profile.cameraStartLow = profile.cameraStartHigh = {17000,9000};
  pending = {25,0};
  lastCameraMotion = millis();
  updateCamera();
  assert(!camera && pending.x==25);
  ready = true;
  assert(contacts.poll() && reports.size()==2 && !reports.back()[0]);
  updateDuplicateTaps();
  assert(!tapDown && tapCount==1);
  tick += 14;
  subTickUs = 999;
  updateCamera();
  assert(!camera && reports.size()==2);
  ++tick;
  subTickUs = 0;
  updateCamera();
  assert(camera && reports.size()==3 && reportTimes[2]-reportTimes[1]==15);
  ++tick;
  updateCamera();
  assert(viewPoint.x==17025 && reports.size()==4);
  tick += 23;
  updateDuplicateTaps();
  assert(!tapDown);
  ++tick;
  updateDuplicateTaps();
  assert(tapDown && tapOwner.index==1 && reportTimes.back()-reportTimes[1]==40);
  assert(contacts.poll());
  tick += 10;
  updateDuplicateTaps();
  assert(contacts.poll());
  updateDuplicateTaps();
  assert(!tapCount);
  const auto before = reports.size();
  ++tick;
  pending = {30,0};
  updateCamera();
  assert(camera && viewPoint.x==17055 && reports.size()==before+1);
  puts("PASS congested DOWN/UP, 10 ms hold, 14999/15000 us new camera, held camera MOVE, 40 ms after UP");
}

void traceCapture() {
  clean();
  auto &trace = touch.trace;
  Serial.lines.clear();
  assert(!trace.recording());
  trace.command('A', Serial);
  assert(trace.recording());
  uint8_t mouse[5] = {1,0,0x80,0xff,0x7f};
  packet(pm::Mouse,mouse,5);
  TouchOwner owners[6];
  ready = false;
  const auto start = tick;
  for (int i=0;i<6;++i) assert(contacts.press(owners[i],OwnerType::Button,i,4+i,30+i,80));
  ++tick;
  assert(contacts.move(owners[0],100,200));
  assert(contacts.finish(owners[0]));
  assert(Serial.lines.size()==1 && reports.empty());
  drain();
  assert(Serial.lines.size()==1);
  trace.command('T',Serial);
  assert(!trace.recording() && !strcmp(Serial.lines.back().data(),"PM2 TRACE BEGIN 9\n"));
  Serial.space = 0;
  trace.exportNext(Serial);
  assert(Serial.lines.size()==2);
  Serial.space = 128;
  for (int i=0;i<10;i++) trace.exportNext(Serial);
  assert(trace.recording() && Serial.lines.size()==12);
  assert(strstr(Serial.lines[2].data(),",M,1,0,0,-32768,32767"));
  assert(strstr(Serial.lines[3].data(),",4,0,30,80"));
  assert(strstr(Serial.lines[8].data(),",4,5,35,80"));
  assert(strstr(Serial.lines[9].data(),",V,") && strstr(Serial.lines[9].data(),",4,0,100,200"));
  assert(strstr(Serial.lines[10].data(),",U,") && strstr(Serial.lines[10].data(),",4,0,100,200"));
  assert(!strcmp(Serial.lines.back().data(),"PM2 TRACE END\n"));
  Serial.lines.clear();
  for (int i=0;i<4100;i++) trace.mouse(i,1,-2,0);
  assert(Serial.lines.empty());
  trace.command('T',Serial);
  for (int i=0;i<4097;i++) trace.exportNext(Serial);
  assert(Serial.lines.size()==4098 && !strcmp(Serial.lines[1].data(),"4,M,0,0,0,1,-2\n"));
  assert(!strcmp(Serial.lines[4096].data(),"4099,M,0,0,0,1,-2\n"));
  assert(tick==start+251);
  trace.command('E',Serial);
  assert(!trace.recording());
  puts("PASS opt-in trace, signed mouse, submitted split snapshots, ring wrap, serial backpressure and stop");
}

void compareTraceReplay() {
  auto run = [](bool capture) {
    mounted = false;
    assert(!serviceContacts());
    tick = 10000;
    clean();
    Serial.lines.clear();
    if (capture) touch.trace.command('A', Serial);
    profile.width = 2800;
    profile.height = 1968;
    profile.center = {5591,25886};
    profile.radius = .12f;
    profile.motion.turnDuration = {90,130};
    profile.motion.joyStartPercent = 30;
    profile.motion.joyEndPercent = 12;
    profile.motion.cameraIdle = {100,150};
    profile.speedX = profile.speedY = .5f;
    profile.cameraStartLow = profile.cameraStartHigh = {24175,9090};
    touch.setRotation(1);
    touch.setMoveIntervalMs(4);
    profile.count = 6;
    profile.actions[0] = {44,31783,25171,0,false};  // Space
    profile.actions[1] = {0xa1,31552,28388,0,false}; // Shift
    const uint16_t x[] = {12227,27072,12919,29542};
    const uint16_t y[] = {12809,30622,10068,30652};
    for (int i=0;i<4;i++)
      profile.actions[i+2] = {9,x[i],y[i],0,true,{40,80}};
    uint8_t chord[7] = {2,44};
    packet(pm::Keyboard,chord,sizeof(chord));
    const uint32_t base = tick;
    for (unsigned n=0;n<4200;n++,tick++) {
      if (n==30 || n==110 || n==280) {
        chord[2] = n==30 ? 9 : 0;
        chord[3] = n==30 ? 26 : 0;
        if (n==280) chord[0]=chord[1]=0;
        packet(pm::Keyboard,chord,sizeof(chord));
      }
      if (n>=98) {
        uint8_t mouse[5] = {0,1,0,0,0};
        packet(pm::Mouse,mouse,5);
      }
      assert(serviceContacts());
      updateButtons();
      updateDuplicateTaps();
      updateJoystick();
      updateCamera();
      if (n==98) assert(!camera);
      if (n==120) assert(camera);
      if (n==280) assert(!tapCount && !joystick && camera);
    }
    assert(tick==base+4200 && reports.size()>1000);
    assert(Serial.lines.size()==(capture ? 1 : 0));
    if (capture) touch.trace.command('E',Serial);
    touch.setRotation(0);
    touch.setMoveIntervalMs(1);
  };
  run(false);
  const auto noTrace = reports;
  const auto noTraceTimes = reportTimes;
  run(true);
  assert(noTraceTimes==reportTimes && noTrace.size()==reports.size());
  for (size_t i=0;i<reports.size();++i) {
    // The simulated monotonic clock crosses epochs between runs.
    assert(!memcmp(noTrace[i].data(),reports[i].data(),TouchFrame::ScanTimeOffset));
    assert(noTrace[i][47]==reports[i][47]);
    if (i) assert(uint16_t(pm::u16(noTrace[i].data()+45)-pm::u16(noTrace[0].data()+45)) ==
                  uint16_t(pm::u16(reports[i].data()+45)-pm::u16(reports[0].data()+45)));
  }
  printf("PASS trace off/on: F x4, W, Space, Shift, 1000 Hz mouse, identical %zu HID reports and timing\n",reports.size());
}

void fastRepress() {
  clean();
  profile.count = 2;
  for (int i=0;i<2;++i) {
    profile.actions[i] = {4, uint16_t(500+i*100), 100, 0, false};
    profile.actions[i].repeatedTouch = true;
    profile.actions[i].tapGap = {10,10};
  }
  keys[1] = 4;
  updateButtons();
  updateDuplicateTaps();
  assert(tapDown);
  assert(contacts.poll());
  tick += 9;
  subTickUs = 999;
  updateDuplicateTaps();
  assert(tapDown && reports.size()==1);
  ++tick;
  subTickUs = 0;
  updateDuplicateTaps();
  assert(contacts.poll());
  updateDuplicateTaps();
  assert(!tapDown && reportTimes[1]-reportTimes[0]==10);
  assert(contacts.poll());
  tick += 10;
  updateDuplicateTaps();
  assert(tapDown && reports.size()==3 && reports[0][1]!=reports[2][1]);
  assert(reportTimes[2]-reportTimes[1]==10);
  clean();
  profile.cameraStartLow = profile.cameraStartHigh = {32000,1000};
  lastCameraMotion = tick;
  pending = {1200,0};
  updateCamera();
  ++tick;
  updateCamera();
  assert(camera && viewPoint.x==32767);
  updateCamera();
  assert(!camera && !reports.back()[0]);
  const auto upId = reports.back()[1];
  updateCamera();
  assert(camera && reports.back()[0] && reports.back()[1]!=upId);
  assert(pm::u16(reports.back().data()+2)==32000);
  puts("PASS 10 ms taps and camera edge restart with distinct contact IDs");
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
  assert(reports.size()==2 && !reports.back()[0]);
  tick += 5;
  assert(contacts.poll() && reports.size()==3 && reports.back()[0]);
  assert(reportTimes[2]-reportTimes[1]==5); // two macros share logical ID 64
  tick += 9;
  updateAutomation();
  assert(!automation[1].running);
  drain();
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
  drain();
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
  assert(!remoteContacts[10].down && !remoteContacts[11].owner);
  drain();
  loop();
  assert(remoteContacts[10].down && !remoteContacts[11].owner);
  drain();
  const auto *point = reports[reports.size()-2+reports[0][1]/5].data()+(reports[0][1]%5)*9;
  assert(point[0] && point[1]==reports[0][1] && pm::u16(point+2)==200 && pm::u16(point+4)==300);
  setMode(pm::Local);
  drain();
  setPaused(true);
  hostScreen(0, 0x12345678, 0, 1920, 1080, 0);
  updateCursor();
  hostScreen(1, 0x12345678, cursorUsb.syncGeneration(), 1920, 1080, 0);
  updateCursor();
  updateCursorInput(0,0,false);
  updateCursorInput(0,0,true);
  assert(cursorDown);
  auto stale = cursorOwner;
  hostScreen(1, 0x12345678, cursorUsb.syncGeneration(), 1920, 1080, 1);
  updateCursor();
  assert(!cursorDown && !contacts.move(stale,10,10));
  setPaused(false);
  TouchOwner held;
  assert(contacts.press(held,OwnerType::Button,0,4,1,2));
  updateCursor();
  assert(contacts.move(held,50,50));
  assert(contacts.finish(held));
  cursorPort.active = false;
  setPaused(true);
  cursorStarted = millis() - 30000;
  updateCursor();
  assert(!paused && !cursorRequested);
  cursorPort.active = true;
}

void cursorSpeedAndClick() {
  clean();
  setPaused(true);
  for (int speed = 5; speed <= 60; ++speed) {
    // The app sends scaled dimensions in its existing screen heartbeat.
    const uint16_t w = uint16_t(lround(19200.0/speed)), h = uint16_t(lround(10800.0/speed));
    hostScreen(0, 0x22345678, 0, w, h, 0);
    updateCursor();
    hostScreen(1, 0x22345678, cursorUsb.syncGeneration(), w, h, 0);
    updateCursor();
    assert(cursorUsb.ready());
    cursorPoint = {axisMax / 2.f, axisMax / 2.f};
    updateCursorInput(0, 0, false);
    updateCursorInput(20, -10, true);
    assert(cursorDown);
    assert(fabs((cursorPoint.x / axisMax - .5f) * 1920 - 2*speed) < .3);
    assert(fabs((cursorPoint.y / axisMax - .5f) * 1080 + speed) < .3);
    const auto &click = reports.back();
    assert(click[0] && click[1] < 10);
    const auto clickId = click[1];
    assert(pm::u16(click.data()+2) == coord(cursorPoint.x));
    assert(pm::u16(click.data()+4) == coord(cursorPoint.y));
    updateCursorInput(0, 0, false);
    assert(!cursorDown);
    assert(!reports.back()[0] && reports.back()[1] == clickId);
    tick += 10;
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
      assert(contacts.move(actions[k],i%32000,100+k));
    } else {
      down[k] = contacts.press(actions[k],OwnerType::Button,k,k+4,12,100+k);
    }
  }
  for (auto &o : actions) assert(contacts.finish(o));
  drain();
  // Validate all USB frames, including continuation packets, in delivery order.
  uint32_t held = 0;
  uint32_t lifted = 0, lastUp[10] = {};
  // Encode the binding in Y to reconstruct action identity independently
  // from each physical ID, even in frames delayed by a busy endpoint.
  uint32_t edgeAt[2][16] = {};
  bool edgeSeen[2][16] = {};
  int binding[10] = {};
  assert(reports.size() == reportTimes.size());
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
      assert(p[1]<10);
      uint32_t bit = 1u << p[1];
      assert(!(seen & bit));
      seen |= bit;
      const int action = pm::u16(p+4)-100;
      assert(action>=0 && action<16 && p[0]<=1);
      if (held & bit) assert(binding[p[1]]==action);
      else binding[p[1]]=action;
      if (!p[0] || !(held & bit)) {
        const int edge = p[0];
        for (int other=0;other<16;++other) {
          if (action!=other && edgeSeen[!edge][other])
            assert(reportTimes[i]-edgeAt[!edge][other]>=5);
        }
        edgeAt[edge][action] = reportTimes[i+(n>5)];
        edgeSeen[edge][action] = true;
      }
      if (p[0]) {
        if (!(held & bit) && (lifted & bit)) assert(reportTimes[i] - lastUp[p[1]] >= 50);
        next |= bit;
      } else {
        assert(held & bit);
        lifted |= bit;
        lastUp[p[1]] = reportTimes[i + (n>5)];
      }
    }
    assert((held & seen)==held);
    held = next;
    i += n>5 ? 2 : 1;
  }
  assert(!held);
  printf("PASS 50000 touch operations, %zu USB reports, 50 ms ID reuse, 5 ms cross-action gap, no lost releases\n", reports.size());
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
    assert(contacts.poll());
    tick += 10;
    updateDuplicateTaps();
    assert(contacts.poll());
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

void usbCursorLink() {
  clean();
  cursorUsb.close();
  cursorPort.sent.clear();
  FILE *file = nullptr;
  assert(fopen_s(&file, ".build/tests/host-cursor.bin", "rb") == 0);
  uint8_t host[32];
  assert(fread(host,1,sizeof(host),file) == sizeof(host));
  fclose(file);
  // Resynchronize after garbage and a split Android frame.
  cursorPort.rx = {0xff,0x00};
  cursorPort.rx.insert(cursorPort.rx.end(),host,host+8);
  updateCursor();
  assert(!cursorUsb.screen().width);
  cursorPort.rx.insert(cursorPort.rx.end(),host+8,host+16);
  updateCursor();
  auto screen = cursorUsb.screen();
  assert(screen.width == 960 && screen.height == 540 && screen.rotation == 0);
  assert(cursorPort.sent.size() == 1 && !cursorPort.sent.back()[3]);
  uint8_t burst[64];
  for (int i = 0; i < 4; ++i) memcpy(burst + 16*i, host, 16);
  assert(cursorPort.hostWrite(burst, sizeof(burst)));
  assert(!cursorPort.hostWrite(host,16));
  updateCursor();
  assert(cursorPort.rx.empty() && cursorPort.sent.size() == 2);
  assert(cursorPort.hostWrite(host,16));
  updateCursor();
  assert(cursorPort.rx.empty() && cursorPort.sent.size() == 3);
  puts("PASS USB OUT FIFO rearmed after full and short transfers");
  setPaused(true);
  tick += 10;
  cursorPort.busy = true;
  updateCursor();
  updateCursorInput(0,0,false);
  updateCursorInput(0,0,true);
  assert(!cursorDown && cursorDirty);
  cursorPort.busy = false;
  tick += 10;
  updateCursor();
  auto visible = cursorPort.sent.back();
  assert(visible[3] == 1 && !cursorDirty);
  assert(fopen_s(&file, ".build/tests/board-cursor.bin", "wb") == 0);
  assert(fwrite(visible.data(),1,visible.size(),file) == 16);
  fclose(file);
  auto generation = pm::u16(visible.data()+13);
  hostScreen(1,0xfe345678,generation-1,960,540,0);
  updateCursor();
  assert(!cursorUsb.ready());
  hostScreen(1,0xfe345678,generation,960,540,0);
  updateCursor();
  assert(cursorUsb.ready());
  updateCursorInput(0,0,false);
  updateCursorInput(0,0,true);
  assert(cursorDown);
  auto owner = cursorOwner;
  tick += 801;
  updateCursor();
  assert(paused && !cursorDown && !contacts.move(owner,0,0));
  tick += 4200;
  updateCursor();
  assert(!paused && !cursorRequested);
  // Eight hours of simulated idle time including timer wrap.
  tick = 0xfffffe00u;
  for (int i = 0; i < 8*3600; ++i) {
    tick += 1000;
    assert(cursorPort.hostWrite(host,16));
    const auto before = cursorPort.sent.size();
    updateCursor();
    assert(cursorPort.rx.empty() && cursorPort.sent.size() == before + 1);
    assert(cursorUsb.screen().width && !paused && cursorPort.sent.back()[3] == 0);
  }
  setPaused(true);
  updateCursor();
  assert(cursorPort.sent.back()[3] == 1);
  cursorPort.rx.assign(host+16,host+32);
  updateCursor();
  assert(!paused && !cursorUsb.screen().width);
  hostScreen(0,1,0,960,540,0);
  setPaused(true);
  updateCursor();
  cursorPort.active = false;
  updateCursor();
  assert(!paused && !cursorRequested);
  cursorPort.active = true;
  puts("PASS USB cursor: handshake, backpressure, lost drag, 8h simulated idle, stop and detach");
}

void usbPresets() {
  FILE *file = nullptr;
  assert(fopen_s(&file, ".build/tests/usb-presets.bin", "rb") == 0);
  setup();
  assert(USB.vid == 0x222a && USB.pid == 1);
  uint8_t command[8];
  for (uint32_t pair : {0x222a0001u,0x0dfc0100u,0x0eef480du,0x303a1001u}) {
    assert(fread(command, 1, sizeof(command), file) == sizeof(command));
    const uint32_t before = activeUsbPair;
    storedProfileBytes = 123;
    assert(saveBluetoothConfig(command, sizeof(command)));
    assert(storedProfileBytes == 123 && before == activeUsbPair);
    setup();
    assert(USB.vid == (pair >> 16) && USB.pid == (pair & 65535));
  }
  assert(fgetc(file) == EOF);
  fclose(file);
  command[4] ^= 1;
  assert(!saveBluetoothConfig(command, 8));
  command[4] ^= 1;
  assert(!saveBluetoothConfig(command, 7));
  Preferences::writable = false;
  assert(!saveBluetoothConfig(command, 8));
  Preferences::writable = true;
  Preferences::stored = 0x12345678;
  assert(usbIdentity::load() == 0x303a1001);
  puts("PASS app -> board USB presets, reboot, layout isolation, invalid pair and write failure");
}

int main() {
  usbPresets();
  usbCursorLink();
  tapIntervals();
  isolation();
  fullMapping();
  congestion();
  reuseTiming();
  actionGap();
  queuedGap();
  cancelDuringCooldown();
  delayedTapAndCamera();
  traceCapture();
  compareTraceReplay();
  fastRepress();
  automationAndTimeout();
  remoteAndCursor();
  cursorSpeedAndClick();
  motionAndWheel();
  stress();
  puts("PASS touch ownership, FIFO, reservations, cancellations, HID pressure and resets");
}
