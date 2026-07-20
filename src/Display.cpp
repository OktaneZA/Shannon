#include "Display.h"

#include "Config.h"
#include "LGFX_TDisplayS3.h"
#include "TimeUtil.h"

static LGFX_TDisplayS3 lcd;

// Palette
static constexpr uint16_t COL_BG = 0x0000;       // black
static constexpr uint16_t COL_TEXT = 0xFFFF;      // white
static constexpr uint16_t COL_DIM = 0x8410;       // grey
static constexpr uint16_t COL_TRACK = 0x2104;     // dark grey bar track
static constexpr uint16_t COL_GREEN = 0x2DEB;
static constexpr uint16_t COL_AMBER = 0xFD20;
static constexpr uint16_t COL_RED = 0xF9A6;
static constexpr uint16_t COL_ACCENT = 0xCD9A;    // warm tan accent

static uint16_t colorFor(float pct) {
  if (pct >= CRIT_PCT) return COL_RED;
  if (pct >= WARN_PCT) return COL_AMBER;
  return COL_GREEN;
}

void Display::begin() {
  pinMode(PIN_LCD_POWER, OUTPUT);
  digitalWrite(PIN_LCD_POWER, HIGH);  // enable panel power rail
  delay(120);

  // Backlight via LEDC (Arduino-ESP32 v2 channel API): setup channel, attach, set duty.
  ledcSetup(/*channel=*/0, /*freq=*/12000, /*resolution_bits=*/8);
  ledcAttachPin(PIN_LCD_BL, 0);
  ledcWrite(0, 255);  // full brightness

  bool ok = lcd.init();
  lcd.setRotation(1);  // landscape 320x170 (use 3 to flip 180°)
  Serial.printf("[disp] init=%d size=%dx%d\n", ok ? 1 : 0, (int)lcd.width(), (int)lcd.height());

  // Diagnostic: solid colour flashes so we can tell backlight vs panel issues.
  lcd.fillScreen(0xF800); delay(300);  // red
  lcd.fillScreen(0x07E0); delay(300);  // green
  lcd.fillScreen(0x001F); delay(300);  // blue
  lcd.fillScreen(COL_BG);
}

void Display::setDimmed(bool dim) {
  _dimmed = dim;
  ledcWrite(0, dim ? 20 : 255);
}

void Display::showStatus(const String& title, const String& msg, uint16_t accent) {
  lcd.fillScreen(COL_BG);
  lcd.setTextDatum(lgfx::textdatum::top_left);
  lcd.setTextColor(accent, COL_BG);
  lcd.setFont(&fonts::FreeSansBold12pt7b);
  lcd.setCursor(8, 18);
  lcd.print(title);
  lcd.setFont(&fonts::FreeSans9pt7b);
  lcd.setTextColor(COL_TEXT, COL_BG);
  lcd.setCursor(8, 60);
  // simple word wrap
  int x = 8, y = 60;
  const int wrapX = lcd.width() - 8;
  String word;
  for (size_t i = 0; i <= msg.length(); i++) {
    char c = (i < msg.length()) ? msg[i] : ' ';
    if (c == ' ') {
      int w = lcd.textWidth(word.c_str());
      if (x + w > wrapX) { x = 8; y += 22; }
      lcd.setCursor(x, y);
      lcd.print(word);
      x += w + lcd.textWidth(" ");
      word = "";
    } else {
      word += c;
    }
  }
}

// tall = the two-row layout, which is the normal case: bigger percentage, a
// chunkier bar, and the reset line given room. Falls back to the compact
// treatment if a provider ever reports three rows.
void Display::drawRow(int y, const UsageRow& r, bool tall) {
  const int x = 8;
  const int W = lcd.width();
  const int wbar = W - 16;
  const int barH = tall ? 12 : 8;

  lcd.setFont(&fonts::FreeSans9pt7b);
  lcd.setTextDatum(lgfx::textdatum::top_left);
  lcd.setTextColor(COL_ACCENT, COL_BG);
  lcd.drawString(r.label.c_str(), x, y);

  float pct = r.present ? r.utilization : 0.0f;
  uint16_t c = colorFor(pct);
  char pbuf[8];
  snprintf(pbuf, sizeof(pbuf), "%d%%", (int)lroundf(pct));
  lcd.setFont(tall ? &fonts::FreeSansBold18pt7b : &fonts::FreeSansBold12pt7b);
  lcd.setTextColor(r.present ? c : COL_DIM, COL_BG);
  lcd.setTextDatum(lgfx::textdatum::top_right);
  lcd.drawString(r.present ? pbuf : "—", W - 8, y - (tall ? 7 : 3));

  int by = y + (tall ? 26 : 16);
  lcd.fillRoundRect(x, by, wbar, barH, barH / 2, COL_TRACK);
  if (r.present) {
    int fill = (int)(wbar * (pct / 100.0f));
    if (fill < 0) fill = 0;
    if (fill > wbar) fill = wbar;
    if (fill > 0) lcd.fillRoundRect(x, by, fill, barH, barH / 2, c);
  }

  String reset;
  if (!r.present || r.resetsAt == 0) {
    reset = "Reset —";
  } else if (r.weekly) {
    reset = "Resets " + TimeUtil::formatLocalDayTime(r.resetsAt) +
            " (" + TimeUtil::formatCountdown(r.resetsAt) + ")";
  } else {
    reset = "Resets in " + TimeUtil::formatCountdown(r.resetsAt);
  }
  lcd.setFont(&fonts::Font2);
  lcd.setTextColor(COL_DIM, COL_BG);
  lcd.setTextDatum(lgfx::textdatum::top_left);
  lcd.drawString(reset, x, by + barH + 3);
}

void Display::renderProvider(const Provider& p, bool stale, const String& footerRight,
                             FetchStatus status) {
  const int W = lcd.width();
  lcd.fillScreen(COL_BG);

  // Header: provider name (left) + plan (right)
  const bool tall = p.rowCount <= 2;
  lcd.setFont(tall ? &fonts::FreeSansBold12pt7b : &fonts::FreeSans9pt7b);
  lcd.setTextDatum(lgfx::textdatum::top_left);
  lcd.setTextColor(COL_TEXT, COL_BG);
  lcd.drawString(p.name.c_str(), 8, 1);
  lcd.setFont(&fonts::FreeSans9pt7b);
  lcd.setTextDatum(lgfx::textdatum::top_right);
  lcd.setTextColor(COL_ACCENT, COL_BG);
  lcd.drawString(p.plan.length() ? p.plan.c_str() : "", W - 8, tall ? 5 : 2);
  const int hdrY = tall ? 24 : 18;
  lcd.drawFastHLine(8, hdrY, W - 16, COL_TRACK);

  // Spread the rows across everything between the header and the footer.
  const int footY = lcd.height() - 15;
  const int top = hdrY + 6;
  const int avail = (footY - 4) - top;
  const int n = p.rowCount > 0 ? p.rowCount : 1;
  const int step = avail / n;
  int y = top + (tall ? 4 : 0);
  for (int i = 0; i < p.rowCount; i++) {
    drawRow(y, p.rows[i], tall);
    y += step;
  }

  // Footer
  int fy = footY;
  lcd.drawFastHLine(8, fy - 3, W - 16, COL_TRACK);
  lcd.setFont(&fonts::Font2);
  lcd.setTextDatum(lgfx::textdatum::top_left);
  lcd.setTextColor(stale ? COL_AMBER : COL_DIM, COL_BG);
  String upd = "Updated " + TimeUtil::formatLocalClock(p.fetchedAt);
  if (stale) upd += " (stale)";
  lcd.drawString(upd, 8, fy);
  lcd.setTextDatum(lgfx::textdatum::top_right);
  if (status == FetchStatus::Unauthorized) {
    lcd.setTextColor(COL_RED, COL_BG);
  } else if (status == FetchStatus::RateLimited ||
             status == FetchStatus::NetworkError ||
             status == FetchStatus::ParseError) {
    lcd.setTextColor(COL_AMBER, COL_BG);
  } else {
    lcd.setTextColor(COL_DIM, COL_BG);
  }
  lcd.drawString(footerRight, W - 8, fy);
}
