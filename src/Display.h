#pragma once
#include <Arduino.h>

#include "UsageData.h"

class Display {
 public:
  void begin();
  void setDimmed(bool dim);
  void toggleDim() { setDimmed(!_dimmed); }

  // Full-screen status message (provisioning, connecting, errors).
  void showStatus(const String& title, const String& msg, uint16_t accent);

  // Render the three-bucket usage widget.
  // footerRight is the "(next: 3m)" countdown string.
  void renderUsage(const UsageData& u, bool stale, const String& footerRight);

 private:
  bool _dimmed = false;
  void drawRow(int y, const char* label, const UsageBucket& b, bool weekly);
};
