/*
 * Copyright (C) 2026 SFG545
 *
 * This file is part of Orchard.
 *
 * Orchard is free software: you can redistribute it and/or modify it under the
 * terms of the GNU Affero General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option) any
 * later version.
 */

const WEB_ORIGIN = 'https://soundcloud.com';
const API_ORIGIN = 'https://api-v2.soundcloud.com';
const USER_AGENT =
  'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36';
const CLIENT_ID_TTL_MS = 6 * 60 * 60 * 1000;
const MAX_PAGES = 10;

export class SoundCloudError extends Error {
  constructor(status, code, message) {
    super(message);
    this.name = 'SoundCloudError';
    this.status = status;
    this.code = code;
  }
}

export function encodeQuery(query = {}) {
  return Object.entries(query)
    .filter(([, value]) => value !== undefined && value !== null && value !== '')
    .map(([key, value]) => `${encodeURIComponent(key)}=${encodeURIComponent(String(value))}`)
    .join('&');
}

export function apiUrl(path, query = {}, origin = API_ORIGIN) {
  const base = path.startsWith('http') ? path : `${origin}${path.startsWith('/') ? '' : '/'}${path}`;
  const extra = encodeQuery(query);
  if (!extra) return base;
  return `${base}${base.includes('?') ? '&' : '?'}${extra}`;
}

function statusToError(status, fallback) {
  if (status === 401) return new SoundCloudError(401, 'unauthorized', 'Sign in to SoundCloud again.');
  if (status === 403) return new SoundCloudError(403, 'forbidden', 'SoundCloud rejected this request.');
  if (status === 404) return new SoundCloudError(404, 'not_found', 'SoundCloud could not find that.');
  if (status === 429) return new SoundCloudError(429, 'rate_limited', 'SoundCloud is rate-limiting requests.');
  return new SoundCloudError(status, 'http_error', fallback || `SoundCloud HTTP ${status}`);
}

export function createSoundCloudClient({ fetchImpl, session }) {
  let discoveredClientId = '';
  let discoveredAt = 0;
  let discoveryPromise = null;
  let cachedMe = null;
  let cachedMeToken = '';

  function currentSession() {
    return session() || {};
  }

  function oauthToken() {
    return String(currentSession().oauthToken || '').trim();
  }

  function relayUrl() {
    return String(currentSession().relayUrl || '').trim().replace(/\/+$/, '');
  }

  function hideSnippets() {
    return Boolean(currentSession().hideSnippets);
  }

  async function discoverClientId(force = false) {
    const manual = String(currentSession().clientId || '').trim();
    if (!force && manual) return manual;
    const now = Date.now();
    if (!force && discoveredClientId && now - discoveredAt < CLIENT_ID_TTL_MS) {
      return discoveredClientId;
    }
    if (!force && discoveryPromise) return discoveryPromise;

    discoveryPromise = (async () => {
      const pageRes = await fetchImpl(WEB_ORIGIN, {
        headers: { 'User-Agent': USER_AGENT, Accept: 'text/html,*/*;q=0.8' }
      });
      if (!pageRes.ok) {
        throw new SoundCloudError(pageRes.status, 'client_id', 'Could not reach soundcloud.com.');
      }
      const html = await pageRes.text();
      const scriptPattern = /src="(https:\/\/a-v2\.sndcdn\.com\/assets\/[^"]+\.js)"/g;
      const scripts = [];
      let match;
      while ((match = scriptPattern.exec(html)) !== null) scripts.push(match[1]);

      for (let i = scripts.length - 1; i >= 0; i--) {
        try {
          const jsRes = await fetchImpl(scripts[i], {
            headers: { 'User-Agent': USER_AGENT, Accept: 'application/javascript,*/*;q=0.8' }
          });
          if (!jsRes.ok) continue;
          const js = await jsRes.text();
          let foundId = '';
          const fastIdx = js.indexOf('client_id:"');
          if (fastIdx >= 0) {
            const candidate = js.slice(fastIdx + 11, fastIdx + 43);
            if (/^[a-zA-Z0-9]{32}$/.test(candidate)) foundId = candidate;
          }
          if (!foundId) {
            const found = /client_id\s*:\s*"([a-zA-Z0-9]{32})"/.exec(js);
            if (found?.[1]) foundId = found[1];
          }
          if (foundId) {
            discoveredClientId = foundId;
            discoveredAt = Date.now();
            return discoveredClientId;
          }
        } catch {
          // Try earlier chunk.
        }
      }
      throw new SoundCloudError(0, 'client_id', 'Could not discover SoundCloud client_id.');
    })();

    try {
      return await discoveryPromise;
    } finally {
      discoveryPromise = null;
    }
  }

  function buildHeaders(personal, hasBody) {
    const token = oauthToken();
    if (personal && !token) {
      throw new SoundCloudError(401, 'not_signed_in', 'Sign in to SoundCloud first.');
    }
    const headers = {
      Accept: 'application/json',
      'User-Agent': USER_AGENT,
      Origin: WEB_ORIGIN,
      Referer: `${WEB_ORIGIN}/`
    };
    if (token) headers.Authorization = `OAuth ${token}`;
    if (hasBody) headers['Content-Type'] = 'application/json';
    return headers;
  }

  async function request(method, path, { query = {}, body, personal = false } = {}) {
    for (let attempt = 0; attempt < 2; attempt++) {
      const clientId = await discoverClientId(attempt > 0);
      const hasClientIdInPath = /[?&]client_id=/.test(path);
      const mergedQuery = hasClientIdInPath ? query : { ...query, client_id: clientId };
      const url = apiUrl(path, mergedQuery);
      const hasBody = body !== undefined && body !== null;
      const headers = buildHeaders(personal, hasBody);

      const response = await fetchImpl(url, {
        method,
        headers,
        ...(hasBody ? { body: JSON.stringify(body) } : {})
      });

      if ((response.status === 401 || response.status === 403) && attempt === 0 && !personal) {
        continue;
      }
      if (!response.ok) {
        // An expired client_id also triggers 401 on authenticated endpoints; refresh once.
        if (response.status === 401 && attempt === 0) {
          const prev = discoveredClientId;
          try {
            const next = await discoverClientId(true);
            if (next && next !== prev) continue;
          } catch {
            // Fall through to unauthorized error.
          }
        }
        throw statusToError(response.status);
      }
      if (response.status === 204) return null;
      const text = await response.text();
      if (!text) return null;
      try {
        return JSON.parse(text);
      } catch {
        return null;
      }
    }
    throw new SoundCloudError(401, 'unauthorized', 'SoundCloud rejected the session.');
  }

  async function get(path, query = {}, options = {}) {
    return request('GET', path, { query, personal: Boolean(options.personal) });
  }

  async function send(method, path, body = null, query = {}, options = {}) {
    return request(method, path, { query, body, personal: options.personal !== false });
  }

  async function all(path, query = {}, maxPages = MAX_PAGES, options = {}) {
    const items = [];
    let nextHref = '';
    let page = await get(path, query, options);
    if (Array.isArray(page?.collection)) items.push(...page.collection);
    else if (Array.isArray(page)) items.push(...page);
    nextHref = page?.next_href || '';

    for (let count = 1; nextHref && count < maxPages; count++) {
      page = await get(nextHref, {}, options);
      if (Array.isArray(page?.collection)) items.push(...page.collection);
      nextHref = page?.next_href || '';
    }
    return { items, next: nextHref };
  }

  async function me(force = false) {
    const token = oauthToken();
    if (!token) throw new SoundCloudError(401, 'not_signed_in', 'Sign in to SoundCloud first.');
    if (!force && cachedMe && cachedMeToken === token) return cachedMe;
    const profile = await get('/me', {}, { personal: true });
    if (!profile?.id) {
      throw new SoundCloudError(401, 'unauthorized', 'Sign in to SoundCloud again.');
    }
    cachedMe = profile;
    cachedMeToken = token;
    return profile;
  }

  async function relayResolve(trackId, prefer = 'progressive') {
    const base = relayUrl();
    if (!base) return null;
    const endpoint = base.endsWith('/api/resolve') ? base : `${base}/api/resolve`;
    const url = apiUrl(endpoint, { id: trackId, prefer });
    const response = await fetchImpl(url, {
      headers: { Accept: 'application/json', 'User-Agent': USER_AGENT }
    });
    const text = await response.text();
    let parsed = null;
    try {
      parsed = text ? JSON.parse(text) : null;
    } catch {
      parsed = null;
    }
    if (!response.ok || !parsed?.ok || !parsed?.url) {
      throw new SoundCloudError(response.status || 502, 'relay_failed', parsed?.error || 'Geo-unblock relay failed.');
    }
    return parsed;
  }

  function clearCache() {
    cachedMe = null;
    cachedMeToken = '';
  }

  function currentClientId() {
    return discoveredClientId || String(currentSession().clientId || '').trim();
  }

  return {
    get,
    send,
    all,
    me,
    discoverClientId,
    currentClientId,
    oauthToken,
    relayUrl,
    hideSnippets,
    relayResolve,
    clearCache
  };
}
