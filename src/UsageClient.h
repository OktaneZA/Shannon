#pragma once
#include <Arduino.h>

#include "UsageData.h"

// Fetches usage for a Provider, dispatching by p.kind. Fills p.rows / p.plan /
// p.status / p.fetchedAt and returns the status.
namespace UsageClient {
FetchStatus fetch(Provider& p);
}
