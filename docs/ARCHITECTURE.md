# Shannon architecture

How the device gets usage data, and why it is built this way.

## The problem

The Claude usage endpoint only accepts the **CLI login token**, which expires
after **~8 hours**. Two things follow from that:

- A device holding a static copy of that token shows `RE-AUTH` within a day.
  Running it on a battery or charger makes this obvious: with no PC to re-run the
  installer, Claude dies overnight while Codex — whose token lasts ~10 days —
  keeps working.
- `claude setup-token` does **not** solve it. Its ~1-year token is scoped for
  inference; the usage endpoint answers **403 Forbidden**. Verified 2026-07-20.

Refreshing the token requires an OAuth exchange plus durable storage of a
**rotating** refresh token. That is the job this architecture moves off the
device.

## System overview

```mermaid
flowchart LR
  subgraph PC["PC — one-time only"]
    LOGIN["Dedicated Claude login<br/>CLAUDE_CONFIG_DIR=~/.claude-shannon"]
    SEED["Seed-Service.ps1"]
    INST["install.ps1"]
    LOGIN --> SEED
  end

  subgraph NAS["Synology NAS — always on"]
    SVC["shannon-usage container"]
    VOL[("/volume1/docker/shannon<br/>credentials.json")]
    SVC <--> VOL
  end

  subgraph CLOUD["Provider APIs"]
    TOK["platform.claude.com<br/>/v1/oauth/token"]
    CU["api.anthropic.com<br/>/api/oauth/usage"]
    XU["chatgpt.com<br/>/backend-api/wham/usage"]
  end

  DEV["Shannon device<br/>ESP32-S3<br/>stores NO credentials"]

  SEED -- "POST /seed<br/>refresh token" --> SVC
  INST -. "USB serial:<br/>WiFi + service URL + secret" .-> DEV
  SVC -- "grant_type=refresh_token" --> TOK
  SVC -- "Bearer access token" --> CU
  SVC -- "Bearer access token" --> XU
  DEV -- "GET /usage every 5 min<br/>LAN HTTP + shared secret" --> SVC
```

The PC appears twice, and in both roles it is optional afterwards: once to seed
credentials, once to provision the device over USB. Neither needs to happen
again in normal operation.

## Who stores what

| Component | Holds | Survives |
|---|---|---|
| NAS volume | Claude refresh + access token, Codex token | reboots — the only durable copy |
| Device NVS | WiFi, service URL, shared secret | reboots — **no provider credentials** |
| PC | dedicated login only | irrelevant once seeded |

The device holding nothing sensitive is the main security win. Previously anyone
with physical access could read a live token out of NVS.

## Token refresh

The service refreshes ahead of expiry, and also recovers from a token revoked
early. The rotated refresh token must be persisted **before** it is relied on —
each refresh invalidates the previous one.

```mermaid
sequenceDiagram
  participant D as Device
  participant S as NAS service
  participant V as Volume
  participant T as Token endpoint
  participant A as Usage API

  D->>S: GET /usage  (Bearer secret)
  S->>S: access token expiring within 10 min?
  alt still valid
    S->>A: GET usage (Bearer access token)
    A-->>S: 200 usage JSON
  else needs refresh
    S->>T: POST grant_type=refresh_token<br/>User-Agent: claude-cli/...
    T-->>S: access_token + NEW refresh_token
    S->>V: atomic write (tmp + fsync + rename)
    S->>A: GET usage (Bearer new token)
    A-->>S: 200 usage JSON
  end
  S-->>D: {"providers":[...]} digested
  Note over D: renders rows; holds no credentials
```

Two details that are easy to get wrong, both verified the hard way:

1. **The token endpoint requires a `claude-cli` User-Agent.** Without it,
   Cloudflare returns an empty `429` that looks exactly like rate limiting.
2. **The refresh token rotates on every use.** A torn write to
   `credentials.json` breaks the chain and forces a re-seed, hence the
   temp-file + fsync + rename.

## Why not refresh on the device

It was viable — the flow was proven end-to-end before this design was chosen —
but it was rejected:

- the ESP32 would hold a long-lived credential in readable flash
- a failed NVS write mid-rotation **bricks the device's auth** until it is
  physically re-provisioned over USB
- the same failure on the NAS costs a 30-second re-seed

Same hazard, vastly smaller blast radius. That asymmetry decided it.

## Failure modes

| What breaks | Symptom | Recovery |
|---|---|---|
| NAS off / unreachable | last values, footer `OFFLINE` | start the container |
| Wrong shared secret | `Service auth` screen | re-provision with the right secret |
| NAS LAN IP changes | `OFFLINE` | DHCP reservation; else re-provision |
| Refresh chain broken | `/usage` errors, device stale | re-run `Seed-Service.ps1` |
| Codex token expired (~10 days) | Codex missing, Claude fine | re-seed |

Claude no longer appears in that table as a routine expiry, which was the point.

## Provisioning

```mermaid
flowchart TD
  A["install.ps1 -ServiceUrl http://nas:8787"] --> B{"reachable +<br/>secret valid?"}
  B -- no --> C["abort with the reason"]
  B -- yes --> D["prompt WiFi + timezone"]
  D --> E["build + flash firmware"]
  E --> F["send one JSON line over USB serial"]
  F --> G["firmware clears any stored tokens<br/>then writes NVS atomically"]
  G --> H["reboot → fetch from service"]
```

Seeing `service_url` makes the firmware **wipe** any previously stored provider
tokens, so switching to service mode actively removes credentials from the
device rather than leaving them behind.
