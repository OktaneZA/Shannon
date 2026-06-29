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
}
