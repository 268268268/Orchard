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

import { SoundCloudError } from './client.js';
import { trackNumericId } from './ids.js';

export function rankTranscodings(transcodings = []) {
  return (Array.isArray(transcodings) ? transcodings : [])
    .filter((t) => t && typeof t.url === 'string' && t.format)
    .map((t) => {
      const protocol = String(t.format.protocol || '');
      const mime = String(t.format.mime_type || '');
      const preset = String(t.preset || '');
      let score = 0;

      if (!t.snipped) score += 1000;
      if (protocol === 'progressive' && mime.includes('mpeg')) score += 95;
      else if (protocol === 'hls' && mime.includes('mp4')) score += 85;
      else if (protocol === 'hls' && (mime.includes('mpeg') || mime.includes('mpegurl'))) score += 75;
      else if (protocol === 'hls' && mime.includes('opus')) score += 65;

      if (preset.includes('aac_160')) score += 20;
      else if (preset.includes('mp3')) score += 10;
      return { t, score };
    })
    .sort((a, b) => b.score - a.score)
    .map((x) => x.t);
}

export function createPlayback(client) {
  async function tryRelay(trackId) {
    if (!client.relayUrl()) return null;
    const resolved = await client.relayResolve(trackId, 'progressive');
    return {
      id: `sc.tracks.${trackId}`,
      soundcloudId: trackId,
      url: resolved.url,
      protocol: resolved.protocol || '',
      mimeType: resolved.mimeType || '',
      preset: resolved.preset || '',
      duration: (Number(resolved.fullDuration || resolved.duration) || 0) / 1000,
      snipped: Boolean(resolved.snipped),
      viaRelay: true
    };
  }

  async function stream(track) {
    const trackId = trackNumericId(track);
    if (!trackId) throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud track.');

    // Fast path: search/library items already carry the transcoding URL and authorization.
    const directUrl = String(track?.scTranscodingUrl || '').trim();
    const directPolicy = String(track?.policy || '').toUpperCase();
    if (directUrl && directPolicy !== 'BLOCK' && !track?.geoblocked) {
      try {
        const query = track?.scTrackAuth ? { track_authorization: String(track.scTrackAuth) } : {};
        const data = await client.get(directUrl, query);
        if (data?.url) {
          return {
            id: `sc.tracks.${trackId}`,
            soundcloudId: trackId,
            url: data.url,
            protocol: String(track.scProtocol || ''),
            mimeType: String(track.scMimeType || ''),
            preset: String(track.scPreset || ''),
            duration: Number(track.durationSeconds) || 0,
            snipped: Boolean(track.snipped),
            viaRelay: false,
            clientId: client.currentClientId()
          };
        }
      } catch {
        // Fall back to full track lookup if the cached transcoding expired.
      }
    }

    // Geoblocked tracks with a relay go straight to the relay without wasting a direct lookup.
    if ((directPolicy === 'BLOCK' || track?.geoblocked) && client.relayUrl()) {
      try {
        return await tryRelay(trackId);
      } catch {
        // Fall through to direct lookup.
      }
    }

    let resource = null;
    try {
      resource = await client.get(`/tracks/${encodeURIComponent(trackId)}`);
    } catch (error) {
      if (client.relayUrl() && error instanceof SoundCloudError && [403, 404, 451].includes(error.status)) {
        return tryRelay(trackId);
      }
      throw error;
    }

    const policy = String(resource?.policy || '').toUpperCase();
    const ranked = rankTranscodings(resource?.media?.transcodings || []);
    const hasFullDirect = ranked.some((t) => !t.snipped);

    if ((policy === 'BLOCK' || ranked.length === 0 || (!hasFullDirect && policy !== 'SNIP')) && client.relayUrl()) {
      try {
        return await tryRelay(trackId);
      } catch {
        if (ranked.length === 0) {
          throw new SoundCloudError(403, 'geoblocked', 'This SoundCloud track is not available in your region.');
        }
      }
    }

    if (ranked.length === 0) {
      throw new SoundCloudError(
        policy === 'BLOCK' ? 403 : 422,
        policy === 'BLOCK' ? 'geoblocked' : 'no_stream',
        policy === 'BLOCK'
          ? 'This SoundCloud track is blocked in your region. Configure a geo-unblock relay in SoundCloud settings.'
          : 'SoundCloud has no playable stream for this track.'
      );
    }

    let lastError = null;
    for (const chosen of ranked) {
      try {
        const query = resource.track_authorization
          ? { track_authorization: resource.track_authorization }
          : {};
        const data = await client.get(chosen.url, query);
        if (!data?.url) continue;
        return {
          id: `sc.tracks.${trackId}`,
          soundcloudId: trackId,
          url: data.url,
          protocol: chosen.format?.protocol || '',
          mimeType: chosen.format?.mime_type || '',
          preset: chosen.preset || '',
          duration: (Number(resource.full_duration || resource.duration) || 0) / 1000,
          snipped: Boolean(chosen.snipped),
          viaRelay: false,
          clientId: client.currentClientId()
        };
      } catch (error) {
        lastError = error;
      }
    }

    if (client.relayUrl()) {
      return tryRelay(trackId);
    }
    throw lastError || new SoundCloudError(502, 'stream_failed', 'Could not resolve SoundCloud stream.');
  }

  return { stream };
}
