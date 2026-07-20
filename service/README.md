# Shannon usage service

Always-on companion for the Shannon device. Holds the provider credentials,
keeps the Claude access token refreshed, polls the usage endpoints, and serves a
small pre-digested JSON document to the device over the LAN.

**The device stores no credentials.** It only needs this service's URL and the
shared secret, both provisioned over USB serial.

## Why this exists

The Claude CLI access token lasts **8 hours** and the device cannot renew it, so
a device holding a static token shows `RE-AUTH` within a day — the whole reason
this service exists. `claude setup-token` does **not** help: the usage endpoint
returns **403** for those tokens (verified 2026-07-20). Only the CLI login token
works, and it must be refreshed.

## Endpoints

| Method | Path      | Auth   | Purpose                                  |
|--------|-----------|--------|------------------------------------------|
| GET    | `/health` | none   | liveness + per-provider error state      |
| GET    | `/usage`  | secret | device-facing usage JSON                 |
| POST   | `/seed`   | secret | install/update credentials               |

Auth is `Authorization: Bearer <secret>` or `?k=<secret>`.

## Two verified gotchas

1. **The OAuth token endpoint requires a `claude-cli` User-Agent.** Without it
   Cloudflare answers an empty `429` that looks exactly like rate limiting.
   Override via `CLI_USER_AGENT` if the CLI version string ever matters.
2. **The refresh token rotates on every use.** Each refresh invalidates the
   previous one, so `credentials.json` is written atomically (temp file + fsync +
   rename). If that file is lost or torn, re-seed from the PC.

## Deploy on Synology (Container Manager)

1. Create the data folder, e.g. `/volume1/docker/shannon`.
2. **Container Manager → Image → Add → Add From File**, choose
   `shannon-usage-<version>.tar`.
3. **Container → Create**, pick `shannon-usage:latest`, then set:
   - Port: host `8787` → container `8787`
   - Volume: `/volume1/docker/shannon` → `/data`
   - Environment: `SHARED_SECRET` = a value you also give the device
   - Enable auto-restart
4. Check `http://<nas-ip>:8787/health` — expect `"ok":true` with an error noting
   Claude is not yet seeded.

Alternatively import [docker-compose.yml](docker-compose.yml) as a Project.

## Seeding

The service needs a Claude **refresh** token. Use a dedicated login so rotation
never disturbs your desktop CLI session:

```powershell
$env:CLAUDE_CONFIG_DIR = "$env:USERPROFILE\.claude-shannon"
claude login
```

Then push those credentials to the service (see `installer/Seed-Service.ps1`).

After seeding, the PC is optional — the service sustains itself by refreshing.
Re-seed only if the chain breaks (credentials lost, or the login revoked).

## Configuration

| Env var             | Default                          | Meaning                          |
|---------------------|----------------------------------|----------------------------------|
| `PORT`              | `8787`                           | listen port                      |
| `DATA_DIR`          | `/data`                          | where `credentials.json` lives   |
| `SHARED_SECRET`     | *(empty)*                        | required for `/usage` and `/seed` |
| `POLL_INTERVAL_MS`  | `300000`                         | usage poll cadence               |
| `REFRESH_PAD_MS`    | `600000`                         | refresh this long before expiry  |
| `CLI_USER_AGENT`    | `claude-cli/2.1.215 (external, cli)` | UA for the token endpoint    |

Leaving `SHARED_SECRET` empty makes `/usage` readable by anything on the LAN.
It exposes usage percentages rather than credentials, but set it anyway.
