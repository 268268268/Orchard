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

import { SOUNDCLOUD_SOURCE, browseId } from './ids.js';

export function pickBestTranscoding(transcodings = []) {
  const list = (Array.isArray(transcodings) ? transcodings : [])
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
    .sort((a, b) => b.score - a.score);
  return list[0]?.t || null;
}

export function artworkUrl(rawUrl, size = 't500x500') {
  const value = String(rawUrl || '').trim();
  if (!value) return '';
  return value.replace(/-(large|t\d+x\d+|badge|tiny|mini|small|crop)\.(jpg|jpeg|png|webp)(\?.*)?$/i, `-${size}.$2$3`);
}

export function clock(seconds) {
  const total = Math.round(Number(seconds) || 0);
  if (total <= 0) return '';
  const hours = Math.floor(total / 3600);
  const mins = Math.floor((total % 3600) / 60);
  const secs = total % 60;
  if (hours > 0) return `${hours}:${String(mins).padStart(2, '0')}:${String(secs).padStart(2, '0')}`;
  return `${mins}:${String(secs).padStart(2, '0')}`;
}

export function yearOf(date) {
  const match = /^(\d{4})/.exec(String(date || ''));
  return match ? match[1] : '';
}

export function track(resource, index, { relayAvailable = false } = {}) {
  if (!resource || !resource.id || !resource.title) return null;
  const id = String(resource.id);
  const user = resource.user || {};
  const artistName = String(resource.publisher_metadata?.artist || user.username || '').trim();
  const artistId = user.id ? browseId('artists', user.id) : '';
  const policy = String(resource.policy || '').toUpperCase();
  const snipped = policy === 'SNIP' || resource.monetization_model === 'SUB_HIGH_TIER' && policy !== 'ALLOW';
  const geoblocked = policy === 'BLOCK';
  const durationMs = Number(resource.full_duration || resource.duration || 0);
  const seconds = durationMs / 1000;
  const thumb = artworkUrl(resource.artwork_url || user.avatar_url, 't500x500');
  const transcodings = resource.media?.transcodings || [];
  const best = pickBestTranscoding(transcodings);
  const hasStream = transcodings.length > 0 || resource.streamable !== false;
  const unplayable = !hasStream && !(geoblocked && relayAvailable);

  return {
    id: browseId('tracks', id),
    type: 'song',
    soundcloudId: id,
    source: SOUNDCLOUD_SOURCE,
    title: String(resource.title || 'Untitled'),
    artist: artistName,
    artists: artistName ? [artistName] : [],
    artistBrowseIds: artistId ? [artistId] : [],
    album: String(resource.publisher_metadata?.album_title || ''),
    albumId: '',
    thumbnail: thumb,
    durationSeconds: seconds,
    duration: clock(seconds),
    year: yearOf(resource.release_date || resource.display_date || resource.created_at),
    explicit: Boolean(resource.publisher_metadata?.explicit),
    isrc: String(resource.publisher_metadata?.isrc || ''),
    permalinkUrl: String(resource.permalink_url || ''),
    policy,
    snipped,
    geoblocked,
    unplayable,
    ...(best ? {
      scTranscodingUrl: best.url,
      scProtocol: String(best.format?.protocol || ''),
      scMimeType: String(best.format?.mime_type || ''),
      scPreset: String(best.preset || ''),
      scTrackAuth: String(resource.track_authorization || '')
    } : {}),
    ...(index === undefined ? {} : { index: String(index + 1) })
  };
}

export function playlist(resource) {
  if (!resource || !resource.id) return null;
  const id = String(resource.id);
  const isAlbum = Boolean(resource.is_album);
  const user = resource.user || {};
  const artistName = String(user.username || 'SoundCloud');
  const artistId = user.id ? browseId('artists', user.id) : '';
  const fallbackArt = resource.tracks?.find((t) => t?.artwork_url)?.artwork_url || user.avatar_url;
  const year = yearOf(resource.release_date || resource.display_date || resource.created_at);
  const count = Number(resource.track_count || resource.tracks?.length || 0);
  const subtitleParts = isAlbum
    ? ['Album', artistName, year].filter(Boolean)
    : [artistName, count > 0 ? `${count} tracks` : ''].filter(Boolean);

  return {
    type: isAlbum ? 'album' : 'playlist',
    browseId: browseId(isAlbum ? 'albums' : 'playlists', id),
    soundcloudId: id,
    source: SOUNDCLOUD_SOURCE,
    title: String(resource.title || 'Untitled'),
    artist: artistName,
    artists: artistName ? [artistName] : [],
    artistBrowseIds: artistId ? [artistId] : [],
    artistBrowseId: artistId,
    subtitle: subtitleParts.join(' • '),
    thumbnail: artworkUrl(resource.artwork_url || fallbackArt, 't500x500'),
    description: String(resource.description || ''),
    year,
    releaseYear: year,
    releaseType: isAlbum ? 'Album' : 'Playlist'
  };
}

export function artist(resource) {
  if (!resource || !resource.id) return null;
  const id = String(resource.id);
  const followers = Number(resource.followers_count || 0);
  const subtitle = followers > 0 ? `${followers.toLocaleString('en-US')} followers` : 'SoundCloud';
  return {
    type: 'artist',
    browseId: browseId('artists', id),
    soundcloudId: id,
    source: SOUNDCLOUD_SOURCE,
    title: String(resource.username || resource.full_name || 'Artist'),
    subtitle,
    thumbnail: artworkUrl(resource.avatar_url, 't500x500')
  };
}
