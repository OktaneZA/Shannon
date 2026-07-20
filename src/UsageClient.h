#pragma once
#include <Arduino.h>

#include "UsageData.h"

// Fetches usage for a Provider, dispatching by p.kind. Fills p.rows / p.plan /
// p.status / p.fetchedAt and returns the status.
namespace UsageClient {
// Parse provider response bodies independently of transport (also used by tests).
FetchStatus parseClaudePayload(const String& body, Provider& p);
FetchStatus parseCodexPayload(const String& body, Provider& p);

FetchStatus fetch(Provider& p);

// ---- service mode ----
// One call to the companion service returns every provider already digested, so
// the device holds no credentials and never has to refresh anything.

// Fills up to maxProviders entries and sets outCount to how many were populated.
FetchStatus parseServicePayload(const String& body, Provider* providers,
                                int maxProviders, int& outCount);

FetchStatus fetchService(const String& url, const String& secret,
                         Provider* providers, int maxProviders, int& outCount);
}
