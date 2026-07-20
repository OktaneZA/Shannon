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

  // Render one provider page: header (name + plan) + its usage rows + footer.
  void renderProvider(const Provider& p, bool stale, const String& footerRight,
                      FetchStatus status);

 private:
  bool _dimmed = false;
  void drawRow(int y, const UsageRow& r, bool tall);
};
