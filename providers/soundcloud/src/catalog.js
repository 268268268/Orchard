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
import { SOUNDCLOUD_SOURCE, browseId, parseBrowseId, trackNumericId } from './ids.js';
import { artist, artworkUrl, playlist, track, yearOf } from './normalize.js';

const HYDRATE_BATCH = 50;

export async function hydrateTracks(client, rawTracks = []) {
  if (!Array.isArray(rawTracks) || rawTracks.length === 0) return [];
  const missingIds = [];
  for (const item of rawTracks) {
    if (item && item.id && !item.title) missingIds.push(String(item.id));
  }
  const byId = new Map();
  for (let i = 0; i < missingIds.length; i += HYDRATE_BATCH) {
    const batch = missingIds.slice(i, i + HYDRATE_BATCH);
    try {
      const resolved = await client.get('/tracks', { ids: batch.join(',') });
      if (Array.isArray(resolved)) {
        for (const full of resolved) {
          if (full?.id) byId.set(String(full.id), full);
        }
      }
    } catch {
      // Keep whatever batches succeeded.
    }
  }
  return rawTracks.map((item) => {
    if (!item?.id) return null;
    if (item.title) return item;
    return byId.get(String(item.id)) || null;
  }).filter(Boolean);
}

export function createCatalog(client, writes) {
  function mapTrack(raw, index) {
    const mapped = track(raw, index, { relayAvailable: Boolean(client.relayUrl()) });
    if (!mapped) return null;
    if (client.hideSnippets() && mapped.snipped) return null;
    return mapped;
  }

  async function search(query, filter = 'all') {
    const q = String(query || '').trim();
    if (!q) return { sections: [] };
    const normalized = String(filter || 'all').toLowerCase();
    const want = {
      songs: normalized === 'all' || normalized === 'songs',
      playlists: normalized === 'all' || normalized === 'playlists',
      albums: normalized === 'all' || normalized === 'albums',
      artists: normalized === 'all' || normalized === 'artists'
    };

    const tasks = [];
    if (want.songs) {
      tasks.push(
        client.get('/search/tracks', { q, limit: 25 })
          .then((res) => ({
            key: 'songs',
            title: 'Songs',
            items: (res?.collection || []).map((t) => mapTrack(t)).filter(Boolean)
          }))
          .catch(() => null)
      );
    }
    if (want.artists) {
      tasks.push(
        client.get('/search/users', { q, limit: 15 })
          .then((res) => ({
            key: 'artists',
            title: 'Artists',
            items: (res?.collection || []).map((u) => artist(u)).filter(Boolean)
          }))
          .catch(() => null)
      );
    }
    if (want.albums) {
      tasks.push(
        client.get('/search/albums', { q, limit: 15 })
          .then((res) => ({
            key: 'albums',
            title: 'Albums',
            items: (res?.collection || []).map((p) => playlist({ ...p, is_album: true })).filter(Boolean)
          }))
          .catch(() => null)
      );
    }
    if (want.playlists) {
      tasks.push(
        client.get('/search/playlists_without_albums', { q, limit: 15 })
          .then((res) => ({
            key: 'playlists',
            title: 'Playlists',
            items: (res?.collection || []).map((p) => playlist({ ...p, is_album: false })).filter(Boolean)
          }))
          .catch(() => null)
      );
    }

    const settled = await Promise.all(tasks);
    const sections = settled.filter((section) => section && section.items.length > 0);
    return { source: SOUNDCLOUD_SOURCE, sections };
  }

  async function collectionPage(id, expectedKind) {
    const parsed = parseBrowseId(id);
    if (!parsed || (parsed.type !== 'playlists' && parsed.type !== 'albums')) {
      throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud playlist or album.');
    }
    const [resource, saved, me] = await Promise.all([
      client.get(`/playlists/${encodeURIComponent(parsed.id)}`, { representation: 'full' }),
      writes.collectionSaved(id),
      client.oauthToken() ? client.me().catch(() => null) : Promise.resolve(null)
    ]);
    if (!resource?.id) throw new SoundCloudError(404, 'not_found', 'SoundCloud could not find that.');

    const hydrated = await hydrateTracks(client, resource.tracks || []);
    const cards = hydrated.map((song, index) => mapTrack(song, index)).filter(Boolean);
    const card = playlist(resource);
    const isAlbum = expectedKind === 'album' || Boolean(resource.is_album);
    const editable = Boolean(me?.id && resource.user?.id && String(me.id) === String(resource.user.id));

    return {
      kind: isAlbum ? 'album' : 'playlist',
      browseId: id,
      source: SOUNDCLOUD_SOURCE,
      title: card?.title || resource.title || 'Untitled',
      author: card?.artist || resource.user?.username || 'SoundCloud',
      artist: card?.artist || resource.user?.username || 'SoundCloud',
      artists: card?.artists || [],
      artistBrowseIds: card?.artistBrowseIds || [],
      artistBrowseId: card?.artistBrowseId || '',
      subtitle: card?.subtitle || '',
      year: yearOf(resource.release_date || resource.display_date || resource.created_at),
      releaseType: isAlbum ? 'Album' : 'Playlist',
      description: String(resource.description || ''),
      thumbnail: artworkUrl(resource.artwork_url || hydrated[0]?.artwork_url || resource.user?.avatar_url, 't500x500'),
      itemCount: String(cards.length),
      saved,
      editable,
      tracks: cards,
      sections: []
    };
  }

  async function playlistPage(id) {
    return collectionPage(id, 'playlist');
  }

  async function albumPage(id) {
    return collectionPage(id, 'album');
  }

  async function artistPage(id) {
    const parsed = parseBrowseId(id);
    if (!parsed || parsed.type !== 'artists') {
      throw new SoundCloudError(0, 'bad_id', 'Not a SoundCloud artist.');
    }
    const uid = encodeURIComponent(parsed.id);
    const [user, topRes, recentRes, albumsRes, playlistsRes] = await Promise.all([
      client.get(`/users/${uid}`),
      client.get(`/users/${uid}/toptracks`, { limit: 15 }).catch(() => ({ collection: [] })),
      client.get(`/users/${uid}/tracks`, { limit: 25 }).catch(() => ({ collection: [] })),
      client.get(`/users/${uid}/albums`, { limit: 20 }).catch(() => ({ collection: [] })),
      client.get(`/users/${uid}/playlists_without_albums`, { limit: 20 }).catch(() => ({ collection: [] }))
    ]);
    if (!user?.id) throw new SoundCloudError(404, 'not_found', 'SoundCloud could not find that artist.');

    const topTracks = (topRes?.collection || []).length ? topRes.collection : (recentRes?.collection || []);
    const tracks = topTracks.slice(0, 15).map((song, index) => mapTrack(song, index)).filter(Boolean);
    const sections = [];

    const recentCards = (recentRes?.collection || []).map((song) => mapTrack(song)).filter(Boolean);
    if (recentCards.length && (topRes?.collection || []).length) {
      sections.push({ key: 'tracks', title: 'Latest Tracks', items: recentCards, browsePayload: null });
    }
    const albumCards = (albumsRes?.collection || []).map((p) => playlist({ ...p, is_album: true })).filter(Boolean);
    if (albumCards.length) {
      sections.push({ key: 'albums', title: 'Albums', items: albumCards, browsePayload: null });
    }
    const playlistCards = (playlistsRes?.collection || []).map((p) => playlist({ ...p, is_album: false })).filter(Boolean);
    if (playlistCards.length) {
      sections.push({ key: 'playlists', title: 'Playlists', items: playlistCards, browsePayload: null });
    }

    const banner = user.visuals?.visuals?.[0]?.visual_url || '';
    return {
      kind: 'artist',
      browseId: id,
      source: SOUNDCLOUD_SOURCE,
      title: user.username || 'Artist',
      subtitle: user.city || user.country_code || 'SoundCloud',
      artist: user.username || '',
      year: '',
      itemCount: String(user.track_count || tracks.length),
      totalDuration: '',
      views: user.followers_count ? `${Number(user.followers_count).toLocaleString('en-US')} followers` : '',
      description: String(user.description || ''),
      thumbnail: artworkUrl(user.avatar_url, 't500x500'),
      heroArtwork: banner || artworkUrl(user.avatar_url, 't500x500'),
      logo: '',
      heroVideo: '',
      heroPoster: '',
      heroTint: '',
      url: user.permalink_url || '',
      tracks,
      latestRelease: albumCards[0] || null,
      sections
    };
  }

  async function upNext(seed) {
    const id = trackNumericId(seed);
    if (!id) return [];
    const res = await client.get(`/tracks/${encodeURIComponent(id)}/related`, { limit: 25 });
    return (res?.collection || []).map((song) => mapTrack(song)).filter(Boolean);
  }

  async function home() {
    if (!client.oauthToken()) return { source: SOUNDCLOUD_SOURCE, sections: [] };
    const [streamRes, selectionsRes] = await Promise.all([
      client.get('/stream', { limit: 25 }, { personal: true }).catch(() => null),
      client.get('/mixed-selections', { limit: 10 }, { personal: true }).catch(() => null)
    ]);

    const sections = [];
    const feedTracks = (streamRes?.collection || [])
      .map((entry) => entry?.track)
      .filter(Boolean)
      .map((song) => mapTrack(song))
      .filter(Boolean);
    if (feedTracks.length) {
      sections.push({ key: 'feed', title: 'SoundCloud Feed', items: feedTracks });
    }
    for (const sel of selectionsRes?.collection || []) {
      const cards = (sel?.items?.collection || [])
        .map((item) => (item?.kind === 'playlist' ? playlist(item) : mapTrack(item)))
        .filter(Boolean);
      if (cards.length) {
        sections.push({
          key: `sc_${sel.urn || sel.id || sections.length}`,
          title: sel.title || 'SoundCloud Picks',
          items: cards
        });
      }
    }
    return { source: SOUNDCLOUD_SOURCE, sections };
  }

  return { search, playlistPage, albumPage, artistPage, upNext, home };
}
