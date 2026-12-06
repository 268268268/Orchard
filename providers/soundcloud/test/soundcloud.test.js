import test from 'node:test';
import assert from 'node:assert/strict';
import { createSoundCloud } from '../src/index.js';
import { browseId, parseBrowseId, trackNumericId } from '../src/ids.js';

function jsonResponse(body, status = 200) {
  return {
    ok: status >= 200 && status < 300,
    status,
    async text() {
      return body === null ? '' : JSON.stringify(body);
    }
  };
}

function textResponse(body, status = 200) {
  return {
    ok: status >= 200 && status < 300,
    status,
    async text() {
      return body;
    }
  };
}

test('ids parse and extract numeric track IDs', () => {
  assert.equal(browseId('tracks', 123), 'sc.tracks.123');
  assert.deepEqual(parseBrowseId('sc.playlists.999'), { type: 'playlists', id: '999' });
  assert.equal(parseBrowseId('am.songs.123'), null);
  assert.equal(trackNumericId({ id: 'sc.tracks.555' }), '555');
  assert.equal(trackNumericId({ soundcloudId: '777', id: 'ignored' }), '777');
});

test('discovers client_id, searches, and respects hideSnippets', async () => {
  const calls = [];
  let session = { oauthToken: 'tok-1', hideSnippets: false };

  const fetchImpl = async (url, init = {}) => {
    calls.push({ url, method: init.method || 'GET', headers: init.headers || {} });
    if (url === 'https://soundcloud.com') {
      return textResponse('<script src="https://a-v2.sndcdn.com/assets/0-abc.js"></script>');
    }
    if (url === 'https://a-v2.sndcdn.com/assets/0-abc.js') {
      return textResponse('var x={client_id:"1234567890abcdef1234567890abcdef"};');
    }
    if (url.includes('/search/tracks')) {
      return jsonResponse({
        collection: [
          {
            id: 101,
            title: 'Full Song',
            duration: 180000,
            policy: 'ALLOW',
            artwork_url: 'https://i1.sndcdn.com/artworks-a-large.jpg',
            user: { id: 10, username: 'Artist One' },
            media: { transcodings: [{ url: 'https://api-v2.soundcloud.com/m/1', format: { protocol: 'progressive', mime_type: 'audio/mpeg' } }] }
          },
          {
            id: 102,
            title: 'Go Plus Preview',
            duration: 30000,
            full_duration: 200000,
            policy: 'SNIP',
            user: { id: 10, username: 'Artist One' },
            media: { transcodings: [{ url: 'https://api-v2.soundcloud.com/m/2', snipped: true, format: { protocol: 'hls', mime_type: 'audio/mpegurl' } }] }
          }
        ]
      });
    }
    return jsonResponse({ collection: [] });
  };

  const sc = createSoundCloud({ fetchImpl, session: () => session });
  const res = await sc.search('artist', 'songs');
  assert.equal(res.sections.length, 1);
  assert.equal(res.sections[0].items.length, 2);
  assert.equal(res.sections[0].items[0].id, 'sc.tracks.101');
  assert.equal(res.sections[0].items[0].thumbnail, 'https://i1.sndcdn.com/artworks-a-t500x500.jpg');
  assert.equal(res.sections[0].items[1].snipped, true);

  session = { oauthToken: 'tok-1', hideSnippets: true };
  const filtered = await sc.search('artist', 'songs');
  assert.equal(filtered.sections[0].items.length, 1);
  assert.equal(filtered.sections[0].items[0].soundcloudId, '101');
});

test('hydrates stub tracks on playlistPage and supports full library read/write sync', async () => {
  const sent = [];
  const fetchImpl = async (url, init = {}) => {
    const method = init.method || 'GET';
    if (method !== 'GET') sent.push({ method, url, body: init.body ? JSON.parse(init.body) : null });

    if (url.includes('/me?')) return jsonResponse({ id: 42, username: 'Pavel', permalink: 'pavel', avatar_url: '' });
    if (url.includes('/users/42/track_likes/ids')) return jsonResponse({ collection: [101] });
    if (url.includes('/users/42/track_likes/202')) return jsonResponse(null, 204);
    if (url.includes('/users/42/track_likes?')) {
      return jsonResponse({ collection: [{ track: { id: 101, title: 'Liked One', duration: 120000, policy: 'ALLOW', user: { id: 1, username: 'A' } } }] });
    }
    if (url.includes('/users/42/playlists/liked_and_owned')) {
      return jsonResponse({
        collection: [
          { playlist: { id: 500, title: 'My Mix', is_album: false, user: { id: 42, username: 'Pavel' }, track_count: 2 } },
          { playlist: { id: 501, title: 'Saved Album', is_album: true, user: { id: 9, username: 'Band' }, track_count: 8 } }
        ]
      });
    }
    if (url.includes('/users/42/followings')) {
      return jsonResponse({ collection: [{ id: 9, username: 'Band', followers_count: 1000, avatar_url: '' }] });
    }
    if (url.includes('/users/42/playlist_likes/ids')) return jsonResponse({ collection: [501] });
    if (url.includes('/playlists/500') && method === 'GET') {
      return jsonResponse({
        id: 500,
        title: 'My Mix',
        is_album: false,
        user: { id: 42, username: 'Pavel' },
        tracks: [{ id: 101, title: 'Liked One', duration: 120000, user: { id: 1, username: 'A' } }, { id: 202 }]
      });
    }
    if (url.includes('/tracks?ids=202')) {
      return jsonResponse([{ id: 202, title: 'Hydrated Two', duration: 95000, user: { id: 2, username: 'B' } }]);
    }
    if (url.includes('/playlists/500') && method === 'PUT') return jsonResponse({ id: 500 });
    if (url.includes('/playlists?') && method === 'POST') return jsonResponse({ id: 777, title: 'Fresh List' });
    return jsonResponse({});
  };

  const sc = createSoundCloud({
    fetchImpl,
    session: () => ({ oauthToken: 'tok', clientId: 'cid12345678901234567890123456789' })
  });

  const lib = await sc.library();
  assert.equal(lib.user.username, 'Pavel');
  assert.equal(lib.sections.find((s) => s.key === 'songs').items.length, 1);
  assert.equal(lib.sections.find((s) => s.key === 'playlists').items.length, 1);
  assert.equal(lib.sections.find((s) => s.key === 'albums').items.length, 1);
  assert.equal(lib.sections.find((s) => s.key === 'artists').items.length, 1);

  const page = await sc.playlistPage('sc.playlists.500');
  assert.equal(page.editable, true);
  assert.equal(page.tracks.length, 2);
  assert.equal(page.tracks[1].title, 'Hydrated Two');

  assert.deepEqual(await sc.likeStatus({ id: 'sc.tracks.101' }), { liked: true, songId: '101' });
  await sc.setLike({ id: 'sc.tracks.202' }, true);
  assert.deepEqual(await sc.likeStatus({ id: 'sc.tracks.202' }), { liked: true, songId: '202' });

  await sc.addToPlaylist({ id: 'sc.tracks.303' }, 'sc.playlists.500');
  const putCall = sent.find((c) => c.method === 'PUT' && c.url.includes('/playlists/500'));
  assert.deepEqual(putCall.body.playlist.tracks, [101, 202, 303]);

  const created = await sc.createPlaylist('Fresh List', { id: 'sc.tracks.101' });
  assert.equal(created.playlistId, 'sc.playlists.777');
});

test('playback falls back to geo-unblock relay for BLOCK tracks', async () => {
  const fetchImpl = async (url) => {
    if (url.includes('/tracks/909?')) {
      return jsonResponse({
        id: 909,
        policy: 'BLOCK',
        media: { transcodings: [] }
      });
    }
    if (url.startsWith('https://relay.example.com/api/resolve?id=909')) {
      return jsonResponse({
        ok: true,
        id: '909',
        policy: 'ALLOW',
        snipped: false,
        protocol: 'hls',
        mimeType: 'audio/mp4; codecs="mp4a.40.2"',
        preset: 'aac_96k',
        fullDuration: 210000,
        url: 'https://playback.media-streaming.soundcloud.cloud/direct/playlist.m3u8'
      });
    }
    return jsonResponse({}, 404);
  };

  const sc = createSoundCloud({
    fetchImpl,
    session: () => ({
      oauthToken: 'tok',
      clientId: 'cid12345678901234567890123456789',
      relayUrl: 'https://relay.example.com'
    })
  });

  const stream = await sc.playback.stream({ id: 'sc.tracks.909' });
  assert.equal(stream.viaRelay, true);
  assert.equal(stream.url, 'https://playback.media-streaming.soundcloud.cloud/direct/playlist.m3u8');
  assert.equal(stream.duration, 210);
});
