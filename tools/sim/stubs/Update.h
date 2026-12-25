#pragma once
#include <Arduino.h>
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
#define U_FLASH 0
class UpdateClass {
 public:
  int begins = 0;  // how often an update was started
  bool begin(size_t, int) { begins++; return false; }
  size_t write(uint8_t*, size_t) { return 0; }
  bool end(bool) { return false; }
  void abort() {}
  bool isRunning() { return false; }
  bool isFinished() { return false; }
  bool hasError() { return true; }
  const char* errorString() { return "not on the sim"; }
};
extern UpdateClass Update;
