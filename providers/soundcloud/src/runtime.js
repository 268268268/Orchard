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

// QuickJS entry point. The host owns login, token storage and fetch.
import { createSoundCloud } from './index.js';

let session = null;
const soundcloud = createSoundCloud({
  fetchImpl: (...args) => fetch(...args),
  session: () => session
});

function errorPayload(error) {
  return {
    error: {
      code: error?.code || 'error',
      status: error?.status || 0,
      message: String(error?.message || error)
    }
  };
}

const methods = new Map([
  ['session.set', async (payload = {}) => {
    const oauthToken = String(payload.oauthToken || '').trim();
    const relayUrl = String(payload.relayUrl || '').trim();
    const clientId = String(payload.clientId || '').trim();
    const hideSnippets = Boolean(payload.hideSnippets);
    const prevToken = session?.oauthToken || '';
    session = (oauthToken || relayUrl || clientId || payload.enabled)
      ? { oauthToken, relayUrl, clientId, hideSnippets }
      : null;
    if (prevToken !== oauthToken) soundcloud.clearCache();
    return { connected: Boolean(oauthToken), configured: Boolean(session) };
  }],
  ['account.me', async () => soundcloud.account()],
  ['catalog.home', async () => soundcloud.home()],
  ['catalog.search', async (payload = {}) => soundcloud.search(payload.query, payload.filter)],
  ['catalog.artist', async (payload = {}) => soundcloud.artistPage(payload.browseId)],
  ['catalog.album', async (payload = {}) => soundcloud.albumPage(payload.browseId)],
  ['catalog.playlist', async (payload = {}) => soundcloud.playlistPage(payload.browseId)],
  ['catalog.upNext', async (payload = {}) => ({ items: await soundcloud.upNext(payload.seed) })],
  ['library', async () => soundcloud.library()],
  ['library.playlists', async () => ({ items: await soundcloud.libraryPlaylists() })],
  ['library.recent', async () => ({ items: await soundcloud.recentTracks() })],
  ['library.like.status', async (payload = {}) => soundcloud.likeStatus(payload.track)],
  ['library.like.set', async (payload = {}) => soundcloud.setLike(payload.track, Boolean(payload.liked))],
  ['library.playlist.targets', async (payload = {}) => ({ playlists: await soundcloud.playlistTargets(payload.track) })],
  ['library.playlist.add', async (payload = {}) => soundcloud.addToPlaylist(payload.track, payload.playlistId, payload.title)],
  ['library.playlist.remove', async (payload = {}) => soundcloud.removeFromPlaylist(payload.track, payload.playlistId, payload.title)],
  ['library.playlist.create', async (payload = {}) => soundcloud.createPlaylist(payload.title, payload.track)],
  ['library.collection.save', async (payload = {}) => soundcloud.setCollectionSaved(payload.browseId, Boolean(payload.saved))],
  ['playback.stream', async (payload = {}) => soundcloud.playback.stream(payload.track)],
  ['close', async () => {
    session = null;
    soundcloud.clearCache();
    return null;
  }]
]);

async function invoke(method, payload) {
  const handler = methods.get(String(method || ''));
  if (!handler) throw new Error(`Unknown SoundCloud provider method: ${method}`);
  try {
    return await handler(payload);
  } catch (error) {
    if (error?.name === 'SoundCloudError') return errorPayload(error);
    throw error;
  }
}

globalThis.OrchardSoundCloudProvider = Object.freeze({ invoke });
