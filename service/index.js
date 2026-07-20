// Shannon usage service.
//
// Runs on an always-on host (Synology/Docker). Holds the provider credentials,
// keeps the Claude access token refreshed, polls the usage endpoints, and serves
// a small pre-digested JSON document to the device over the LAN.
//
// The device therefore stores no credentials at all - it only needs this URL
// and a shared secret.
//
// No npm dependencies: Node 20+ built-ins only.

import http from 'node:http';
import fs from 'node:fs';
import fsp from 'node:fs/promises';
import path from 'node:path';

const PORT        = Number(process.env.PORT || 8787);
const DATA_DIR    = process.env.DATA_DIR || '/data';
const SECRET      = process.env.SHARED_SECRET || '';
const POLL_MS     = Number(process.env.POLL_INTERVAL_MS || 5 * 60 * 1000);
const REFRESH_PAD = Number(process.env.REFRESH_PAD_MS || 10 * 60 * 1000); // refresh this early

const CLIENT_ID = '9d1c250a-e61b-44d9-88ed-5944d1962f5e';
const CLI_UA = process.env.CLI_USER_AGENT || 'claude-cli/2.1.215 (external, cli)';
const TOKEN_URL = 'https://platform.claude.com/v1/oauth/token';
const CLAUDE_USAGE_URL = 'https://api.anthropic.com/api/oauth/usage';
const CODEX_USAGE_URL  = 'https://chatgpt.com/backend-api/wham/usage';

const CRED_PATH = path.join(DATA_DIR, 'credentials.json');

const log = (...a) => console.log(new Date().toISOString(), ...a);
const warn = (...a) => console.warn(new Date().toISOString(), ...a);

// ---------------------------------------------------------------- credentials
// Shape: { claude: {accessToken, refreshToken, expiresAt}, codex: {accessToken, accountId} }

async function loadCreds() {
  try {
    return JSON.parse(await fsp.readFile(CRED_PATH, 'utf8'));
  } catch (e) {
    if (e.code !== 'ENOENT') warn('could not read credentials:', e.message);
    return {};
  }
}

// Atomic write: a torn credentials file would break the refresh chain and force
// a re-seed, so write to a temp file and rename (rename is atomic on the same fs).
async function saveCreds(creds) {
  await fsp.mkdir(DATA_DIR, { recursive: true });
  const tmp = CRED_PATH + '.tmp';
  const fh = await fsp.open(tmp, 'w');
  try {
    await fh.writeFile(JSON.stringify(creds, null, 2), 'utf8');
    await fh.sync();               // force to disk before the rename
  } finally {
    await fh.close();
  }
  await fsp.rename(tmp, CRED_PATH);
}

// ---------------------------------------------------------------- claude auth

// Refresh tokens ROTATE: the response carries a new refresh_token that replaces
// the one we just spent. Persist before use, or the chain breaks on restart.
async function refreshClaude(creds) {
  const c = creds.claude;
  if (!c?.refreshToken) throw new Error('no claude refresh token - seed the service');

  const res = await fetch(TOKEN_URL, {
    method: 'POST',
    // The endpoint is behind Cloudflare and answers an empty 429 unless the
    // request carries a claude-cli User-Agent. Verified 2026-07-20: without it
    // every refresh fails; with it the same request succeeds.
    headers: { 'content-type': 'application/json', 'user-agent': CLI_UA, accept: '*/*' },
    body: JSON.stringify({
      grant_type: 'refresh_token',
      refresh_token: c.refreshToken,
      client_id: CLIENT_ID,
    }),
  });

  const text = await res.text();
  if (!res.ok) throw new Error(`refresh failed HTTP ${res.status}: ${text.slice(0, 300)}`);

  const j = JSON.parse(text);
  if (!j.access_token) throw new Error('refresh response had no access_token');

  creds.claude = {
    accessToken: j.access_token,
    refreshToken: j.refresh_token || c.refreshToken,
    expiresAt: Date.now() + (Number(j.expires_in) || 28800) * 1000,
  };
  await saveCreds(creds);
  log(`claude token refreshed, expires in ${Math.round((Number(j.expires_in) || 0) / 60)}m`,
      j.refresh_token && j.refresh_token !== c.refreshToken ? '(refresh token rotated)' : '');
  return creds.claude.accessToken;
}

async function claudeAccessToken(creds) {
  const c = creds.claude;
  if (!c) throw new Error('claude not seeded');
  if (c.accessToken && c.expiresAt && Date.now() < c.expiresAt - REFRESH_PAD) return c.accessToken;
  return refreshClaude(creds);
}

// ---------------------------------------------------------------- usage polls

function claudeRow(o, label, weekly) {
  if (!o) return null;
  return {
    label,
    weekly,
    pct: Math.round(Number(o.utilization) || 0),
    resets_at: o.resets_at ? Math.floor(Date.parse(o.resets_at) / 1000) : 0,
  };
}

async function pollClaude(creds) {
  const token = await claudeAccessToken(creds);
  const get = (tok) => fetch(CLAUDE_USAGE_URL, {
    headers: {
      authorization: `Bearer ${tok}`,
      'anthropic-beta': 'oauth-2025-04-20',
      accept: '*/*',
      'user-agent': 'claude-code/1.0.0',
    },
  });

  let res = await get(token);
  // A 401 despite a non-expired token means it was revoked server-side; force one retry.
  if (res.status === 401 || res.status === 403) {
    warn(`claude usage ${res.status}, forcing a refresh and retrying once`);
    res = await get(await refreshClaude(creds));
  }
  if (!res.ok) throw new Error(`claude usage HTTP ${res.status}`);

  const j = await res.json();
  // Two rows only, matching Codex, so both providers read identically:
  // per-model breakdowns are deliberately dropped as non-actionable.
  const rows = [
    claudeRow(j.five_hour, 'CURRENT SESSION', false),
    claudeRow(j.seven_day, 'WEEKLY', true),
  ].filter(Boolean);

  return { name: 'Claude', plan: 'MAX', rows };
}

async function pollCodex(creds) {
  const c = creds.codex;
  if (!c?.accessToken) return null;

  const res = await fetch(CODEX_USAGE_URL, {
    headers: {
      authorization: `Bearer ${c.accessToken}`,
      'chatgpt-account-id': c.accountId || '',
      accept: '*/*',
      'user-agent': 'codex-cli/1.0.0',
    },
  });
  if (!res.ok) throw new Error(`codex usage HTTP ${res.status}`);

  const j = await res.json();
  const rl = j.rate_limit || {};
  const row = (o, label, weekly) => o ? {
    label, weekly,
    pct: Math.round(Number(o.used_percent) || 0),
    resets_at: Number(o.reset_at) || 0,
  } : null;

  return {
    name: 'Codex',
    plan: String(j.plan_type || 'PLUS').toUpperCase(),
    rows: [row(rl.primary_window, 'CURRENT SESSION', false),
           row(rl.secondary_window, 'WEEKLY', true)].filter(Boolean),
  };
}

// ---------------------------------------------------------------- poll loop

// Last good snapshot per provider, so a transient upstream failure keeps serving
// the previous values (the device shows them as stale rather than blanking).
const cache = { providers: {}, errors: {}, ts: 0 };

async function pollOnce() {
  const creds = await loadCreds();

  for (const [name, fn] of [['Claude', pollClaude], ['Codex', pollCodex]]) {
    try {
      const p = await fn(creds);
      if (p) {
        cache.providers[name] = { ...p, fetched_at: Math.floor(Date.now() / 1000) };
        delete cache.errors[name];
      }
    } catch (e) {
      cache.errors[name] = String(e.message || e);
      warn(`${name} poll failed:`, e.message);
    }
  }
  cache.ts = Math.floor(Date.now() / 1000);
}

// ---------------------------------------------------------------- http

function authorized(req) {
  if (!SECRET) return true;                       // no secret configured = open on LAN
  const h = req.headers.authorization || '';
  if (h.startsWith('Bearer ') && h.slice(7) === SECRET) return true;
  const url = new URL(req.url, 'http://x');
  return url.searchParams.get('k') === SECRET;
}

function send(res, code, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(code, { 'content-type': 'application/json', 'content-length': Buffer.byteLength(body) });
  res.end(body);
}

const server = http.createServer(async (req, res) => {
  const url = new URL(req.url, 'http://x');

  if (url.pathname === '/health') {
    return send(res, 200, {
      ok: true,
      providers: Object.keys(cache.providers),
      errors: cache.errors,
      last_poll: cache.ts,
    });
  }

  if (!authorized(req)) return send(res, 401, { error: 'unauthorized' });

  // Device-facing: small, flat, already digested.
  if (url.pathname === '/usage') {
    return send(res, 200, {
      ts: cache.ts,
      providers: Object.values(cache.providers),
      errors: cache.errors,
    });
  }

  // Seed/update credentials from the PC helper.
  if (url.pathname === '/seed' && req.method === 'POST') {
    let raw = '';
    req.on('data', (d) => { raw += d; if (raw.length > 1e6) req.destroy(); });
    req.on('end', async () => {
      try {
        const body = JSON.parse(raw);
        const creds = await loadCreds();
        if (body.claude?.refreshToken) {
          creds.claude = {
            accessToken: body.claude.accessToken || '',
            refreshToken: body.claude.refreshToken,
            expiresAt: Number(body.claude.expiresAt) || 0,
          };
        }
        if (body.codex?.accessToken) {
          creds.codex = { accessToken: body.codex.accessToken, accountId: body.codex.accountId || '' };
        }
        await saveCreds(creds);
        log('credentials seeded:', Object.keys(creds).join(', '));
        await pollOnce();
        send(res, 200, { ok: true, seeded: Object.keys(creds), errors: cache.errors });
      } catch (e) {
        send(res, 400, { error: String(e.message || e) });
      }
    });
    return;
  }

  send(res, 404, { error: 'not found' });
});

server.listen(PORT, '0.0.0.0', () => {
  log(`shannon usage service on :${PORT} (data=${DATA_DIR}, auth=${SECRET ? 'on' : 'OFF'})`);
  if (!SECRET) warn('SHARED_SECRET not set - /usage is readable by anything on the LAN');
  if (!fs.existsSync(CRED_PATH)) warn(`no credentials at ${CRED_PATH} - POST /seed to initialise`);
  pollOnce();
  setInterval(pollOnce, POLL_MS);
});
