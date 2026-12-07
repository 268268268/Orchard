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

import { createCatalog } from './catalog.js';
import { createSoundCloudClient } from './client.js';
import { createLibraryCatalog } from './library.js';
import { createLibraryWrites } from './libraryWrite.js';
import { createPlayback } from './playback.js';

export function createSoundCloud({ fetchImpl, session }) {
  const client = createSoundCloudClient({ fetchImpl, session });
  const writes = createLibraryWrites(client);
  const catalog = createCatalog(client, writes);
  const library = createLibraryCatalog(client);
  const playback = createPlayback(client);

  async function account() {
    const me = await client.me(true);
    return {
      id: String(me.id),
      username: String(me.username || ''),
      permalink: String(me.permalink || ''),
      avatar: String(me.avatar_url || ''),
      clientId: client.currentClientId()
    };
  }

  function clearCache() {
    client.clearCache();
    writes.clearCache();
  }

  return {
    account,
    clearCache,
    search: catalog.search,
    home: catalog.home,
    artistPage: catalog.artistPage,
    albumPage: catalog.albumPage,
    playlistPage: catalog.playlistPage,
    upNext: catalog.upNext,
    library: library.library,
    libraryPlaylists: library.libraryPlaylists,
    recentTracks: library.recentTracks,
    likeStatus: writes.likeStatus,
    setLike: writes.setLike,
    playlistTargets: writes.playlistTargets,
    addToPlaylist: writes.addToPlaylist,
    removeFromPlaylist: writes.removeFromPlaylist,
    createPlaylist: writes.createPlaylist,
    setCollectionSaved: writes.setCollectionSaved,
    playback
  };
}
