#pragma once
#include <Arduino.h>

#include "UsageData.h"

class UsageClient {
 public:
  // token = OAuth access token (sk-ant-oat01-...). No "Bearer " prefix.
  void setToken(const String& token) { _token = token; }

  // Performs the HTTPS GET and fills `out`. Returns the fetch status.
  FetchStatus fetch(UsageData& out);

 private:
  String _token;
};
