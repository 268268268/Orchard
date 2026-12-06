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
import { browseId, parseBrowseId, trackNumericId } from './ids.js';
import { artworkUrl } from './normalize.js';

const LIKE_IDS_TTL_MS = 5 * 60 * 1000;

export function createLibraryWrites(client) {
  let likedTrackIds = null;
  let likedTrackIdsToken = '';
  let likedTrackIdsAt = 0;

  let likedPlaylistIds = null;
  let likedPlaylistIdsToken = '';
  let likedPlaylistIdsAt = 0;

  async function ensureLikedTrackIds(force = false) {
    const token = client.oauthToken();
    if (!token) throw new SoundCloudError(401, 'not_signed_in', 'Sign in to SoundCloud first.');
    const now = Date.now();
    if (!force && likedTrackIds && likedTrackIdsToken === token && now - likedTrackIdsAt < LIKE_IDS_TTL_MS) {
      return likedTrackIds;
    }
    const me = await client.me();
    const { items } = await client.all(
      `/users/${encodeURIComponent(me.id)}/track_likes/ids`,
      { limit: 5000, linked_partitioning: 1 },
      5,
      { personal: true }
    );
    likedTrackIds = new Set(items.map((id) => String(id)));
    likedTrackIdsToken = token;
    likedTrackIdsAt = now;
    return likedTrackIds;
  }

  async function ensureLikedPlaylistIds(force = false) {
    const token = client.oauthToken();
    if (!token) return null;
    const now = Date.now();
    if (!force && likedPlaylistIds && likedPlaylistIdsToken === token && now - likedPlaylistIdsAt < LIKE_IDS_TTL_MS) {
      return likedPlaylistIds;
    }
    const me = await client.me();
    const { items } = await client.all(
      `/users/${encodeURIComponent(me.id)}/playlist_likes/ids`,
      { limit: 1000, linked_partitioning: 1 },
      3,
      { personal: true }
    );
    likedPlaylistIds = new Set(items.map((id) => String(id)));
    likedPlaylistIdsToken = token;
    likedPlaylistIdsAt = now;
    return likedPlaylistIds;
  }

  async function likeStatus(track) {
    const id = trackNumericId(track);
    if (!id) throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud track.');
    const ids = await ensureLikedTrackIds();
    return { liked: ids.has(id), songId: id };
  }

  async function setLike(track, liked) {
    const id = trackNumericId(track);
    if (!id) throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud track.');
    const me = await client.me();
    const path = `/users/${encodeURIComponent(me.id)}/track_likes/${encodeURIComponent(id)}`;
    await client.send(liked ? 'PUT' : 'DELETE', path);
    if (likedTrackIds && likedTrackIdsToken === client.oauthToken()) {
      if (liked) likedTrackIds.add(id);
      else likedTrackIds.delete(id);
    }
    return { liked: Boolean(liked), songId: id };
  }

  async function playlistTargets(track) {
    const me = await client.me();
    const wantedTrackId = trackNumericId(track);
    const { items } = await client.all(
      `/users/${encodeURIComponent(me.id)}/playlists_without_albums`,
      { limit: 100, linked_partitioning: 1 },
      5,
      { personal: true }
    );
    return items
      .filter((p) => p?.id && String(p.user?.id || me.id) === String(me.id))
      .map((p) => {
        const trackIds = (p.tracks || []).map((t) => String(t?.id || ''));
        return {
          id: browseId('playlists', p.id),
          soundcloudId: String(p.id),
          title: p.title || 'Untitled',
          thumbnail: artworkUrl(p.artwork_url || p.tracks?.[0]?.artwork_url || p.user?.avatar_url),
          containsTrack: Boolean(wantedTrackId && trackIds.includes(wantedTrackId))
        };
      });
  }

  function resolvePlaylistNumericId(playlistId) {
    const raw = String(playlistId || '').trim();
    if (/^\d+$/.test(raw)) return raw;
    const parsed = parseBrowseId(raw);
    if (parsed && (parsed.type === 'playlists' || parsed.type === 'albums') && /^\d+$/.test(parsed.id)) {
      return parsed.id;
    }
    throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud playlist.');
  }

  async function addToPlaylist(track, playlistId, title = '') {
    const trackId = trackNumericId(track);
    if (!trackId) throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud track.');
    const pid = resolvePlaylistNumericId(playlistId);
    const current = await client.get(`/playlists/${encodeURIComponent(pid)}`, { representation: 'id' }, { personal: true });
    const existingIds = (current?.tracks || []).map((t) => Number(t?.id)).filter((n) => Number.isFinite(n));
    const numTrackId = Number(trackId);
    if (!existingIds.includes(numTrackId)) existingIds.push(numTrackId);
    await client.send('PUT', `/playlists/${encodeURIComponent(pid)}`, { playlist: { tracks: existingIds } });
    return { playlistId: browseId('playlists', pid), title: title || current?.title || '' };
  }

  async function removeFromPlaylist(track, playlistId, title = '') {
    const trackId = trackNumericId(track);
    if (!trackId) throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud track.');
    const pid = resolvePlaylistNumericId(playlistId);
    const current = await client.get(`/playlists/${encodeURIComponent(pid)}`, { representation: 'id' }, { personal: true });
    const numTrackId = Number(trackId);
    const remainingIds = (current?.tracks || [])
      .map((t) => Number(t?.id))
      .filter((n) => Number.isFinite(n) && n !== numTrackId);
    await client.send('PUT', `/playlists/${encodeURIComponent(pid)}`, { playlist: { tracks: remainingIds } });
    return { playlistId: browseId('playlists', pid), title: title || current?.title || '' };
  }

  async function createPlaylist(title, track) {
    const name = String(title || '').trim();
    if (!name) throw new SoundCloudError(0, 'bad_title', 'Name the playlist first.');
    const trackId = track ? trackNumericId(track) : '';
    const body = {
      playlist: {
        title: name,
        sharing: 'private',
        tracks: trackId ? [Number(trackId)] : []
      }
    };
    const created = await client.send('POST', '/playlists', body);
    return {
      playlistId: created?.id ? browseId('playlists', created.id) : '',
      title: created?.title || name
    };
  }

  async function collectionSaved(id) {
    if (!client.oauthToken()) return null;
    const parsed = parseBrowseId(id);
    if (!parsed || (parsed.type !== 'playlists' && parsed.type !== 'albums')) return null;
    try {
      const ids = await ensureLikedPlaylistIds();
      return ids ? ids.has(parsed.id) : null;
    } catch {
      return null;
    }
  }

  async function setCollectionSaved(id, saved) {
    const pid = resolvePlaylistNumericId(id);
    const me = await client.me();
    const path = `/users/${encodeURIComponent(me.id)}/playlist_likes/${encodeURIComponent(pid)}`;
    await client.send(saved ? 'PUT' : 'DELETE', path);
    if (likedPlaylistIds && likedPlaylistIdsToken === client.oauthToken()) {
      if (saved) likedPlaylistIds.add(pid);
      else likedPlaylistIds.delete(pid);
    }
    return { browseId: id, saved: Boolean(saved) };
  }

  function clearCache() {
    likedTrackIds = null;
    likedTrackIdsToken = '';
    likedTrackIdsAt = 0;
    likedPlaylistIds = null;
    likedPlaylistIdsToken = '';
    likedPlaylistIdsAt = 0;
  }

  return {
    likeStatus,
    setLike,
    playlistTargets,
    addToPlaylist,
    removeFromPlaylist,
    createPlaylist,
    collectionSaved,
    setCollectionSaved,
    clearCache
  };
}
