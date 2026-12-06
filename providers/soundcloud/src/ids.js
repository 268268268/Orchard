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

export const SOUNDCLOUD_SOURCE = 'soundcloud';
const PREFIX = 'sc.';

export function browseId(type, id) {
  const clean = String(id ?? '').trim();
  return clean ? `${PREFIX}${type}.${clean}` : '';
}

export function parseBrowseId(value) {
  const text = String(value || '');
  if (!text.startsWith(PREFIX)) return null;
  const rest = text.slice(PREFIX.length);
  const separator = rest.indexOf('.');
  if (separator <= 0 || separator === rest.length - 1) return null;
  return { type: rest.slice(0, separator), id: rest.slice(separator + 1) };
}

export function isSoundCloudId(value) {
  return parseBrowseId(value) !== null;
}

export function trackNumericId(trackOrId) {
  if (trackOrId && typeof trackOrId === 'object') {
    const direct = String(trackOrId.soundcloudId || '').trim();
    if (/^\d+$/.test(direct)) return direct;
    return trackNumericId(trackOrId.id || trackOrId.browseId || '');
  }
  const text = String(trackOrId || '').trim();
  if (/^\d+$/.test(text)) return text;
  const parsed = parseBrowseId(text);
  if (parsed && (parsed.type === 'tracks' || parsed.type === 'songs') && /^\d+$/.test(parsed.id)) {
    return parsed.id;
  }
  return '';
}
