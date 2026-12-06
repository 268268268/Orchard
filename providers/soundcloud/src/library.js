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
import { SOUNDCLOUD_SOURCE } from './ids.js';
import { artist, playlist, track } from './normalize.js';

const LIKES_PAGES = 10;
const PLAYLIST_PAGES = 6;
const FOLLOWINGS_PAGES = 6;

export function createLibraryCatalog(client) {
  function mapTrack(raw) {
    const mapped = track(raw, undefined, { relayAvailable: Boolean(client.relayUrl()) });
    if (!mapped) return null;
    if (client.hideSnippets() && mapped.snipped) return null;
    return mapped;
  }

  async function likedTracks() {
    const me = await client.me();
    const { items } = await client.all(
      `/users/${encodeURIComponent(me.id)}/track_likes`,
      { limit: 100, linked_partitioning: 1 },
      LIKES_PAGES,
      { personal: true }
    );
    return items.map((entry) => mapTrack(entry?.track || entry)).filter(Boolean);
  }

  async function allCollections() {
    const me = await client.me();
    const { items } = await client.all(
      `/users/${encodeURIComponent(me.id)}/playlists/liked_and_owned`,
      { limit: 50, linked_partitioning: 1 },
      PLAYLIST_PAGES,
      { personal: true }
    );
    const playlists = [];
    const albums = [];
    const seen = new Set();

    for (const entry of items) {
      const raw = entry?.playlist || entry;
      if (!raw?.id) continue;
      const key = String(raw.id);
      if (seen.has(key)) continue;
      seen.add(key);
      const card = playlist(raw);
      if (!card) continue;
      if (raw.user?.id && String(raw.user.id) === String(me.id)) {
        card.editable = true;
      }
      if (raw.is_album) albums.push(card);
      else playlists.push(card);
    }
    return { playlists, albums };
  }

  async function followings() {
    const me = await client.me();
    const { items } = await client.all(
      `/users/${encodeURIComponent(me.id)}/followings`,
      { limit: 100, linked_partitioning: 1 },
      FOLLOWINGS_PAGES,
      { personal: true }
    );
    return items.map((u) => artist(u)).filter(Boolean);
  }

  async function library() {
    const me = await client.me();
    const [songsRes, collectionsRes, artistsRes] = await Promise.allSettled([
      likedTracks(),
      allCollections(),
      followings()
    ]);

    const unwrap = (settled, extract) => {
      if (settled.status === 'fulfilled') return { items: extract(settled.value), error: '' };
      const err = settled.reason;
      if (err instanceof SoundCloudError && ['not_signed_in', 'unauthorized'].includes(err.code)) throw err;
      return { items: [], error: String(err?.message || err) };
    };

    const songs = unwrap(songsRes, (v) => v);
    const playlists = unwrap(collectionsRes, (v) => v.playlists);
    const albums = unwrap(collectionsRes, (v) => v.albums);
    const artists = unwrap(artistsRes, (v) => v);

    return {
      source: SOUNDCLOUD_SOURCE,
      user: {
        id: String(me.id),
        username: String(me.username || ''),
        permalink: String(me.permalink || ''),
        avatar: String(me.avatar_url || '')
      },
      sections: [
        { key: 'songs', title: 'Liked Tracks', items: songs.items, ...(songs.error ? { error: songs.error } : {}) },
        { key: 'playlists', title: 'Playlists', items: playlists.items, ...(playlists.error ? { error: playlists.error } : {}) },
        { key: 'albums', title: 'Albums', items: albums.items, ...(albums.error ? { error: albums.error } : {}) },
        { key: 'artists', title: 'Following', items: artists.items, ...(artists.error ? { error: artists.error } : {}) }
      ]
    };
  }

  async function libraryPlaylists() {
    const { playlists } = await allCollections();
    return playlists;
  }

  async function recentTracks() {
    const { items } = await client.all(
      '/me/play-history/tracks',
      { limit: 50 },
      2,
      { personal: true }
    );
    return items.map((entry) => mapTrack(entry?.track || entry)).filter(Boolean);
  }

  return { library, libraryPlaylists, recentTracks };
}
