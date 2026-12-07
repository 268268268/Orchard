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

#include "playback_controller.h"
#include "playback_helpers.h"
#include "soundcloud_hls_proxy.h"
#include "integrations/soundcloud.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QUrl>

namespace {
int estimateSoundCloudBitrate(const QString &preset, const QString &mime) {
  if (preset.contains(QStringLiteral("160")))
    return 160000;
  if (preset.contains(QStringLiteral("256")))
    return 256000;
  if (preset.contains(QStringLiteral("96")))
    return 96000;
  if (preset.contains(QStringLiteral("mp3")) || mime.contains(QStringLiteral("mpeg")))
    return 128000;
  if (preset.contains(QStringLiteral("opus")) || mime.contains(QStringLiteral("opus")))
    return 64000;
  return 128000;
}

bool isHlsStream(const QJsonObject &result, const QUrl &url) {
  return result.value(QStringLiteral("protocol")).toString() == QStringLiteral("hls") ||
         url.path().endsWith(QStringLiteral(".m3u8"), Qt::CaseInsensitive);
}
} // namespace

void PlaybackController::setSoundCloud(SoundCloud *soundcloud) {
  m_soundcloud = soundcloud;
  if (m_soundcloud && !m_scHlsProxy)
    m_scHlsProxy = new SoundCloudHlsProxy(this);
}

void PlaybackController::startSoundCloudTrack() {
  if (!m_soundcloud) {
    fail(tr("SoundCloud is unavailable."));
    return;
  }
  if (!m_scHlsProxy)
    m_scHlsProxy = new SoundCloudHlsProxy(this);

  const quint64 generation = ++m_generation;
  const quint64 token = ++m_soundcloudRequestToken;
  const QString expectedId = m_track.value(QStringLiteral("id")).toString();
  m_request = 0;

  SoundCloudHlsProxy::logLine(
      QStringLiteral("[sc-play] START id=%1 title=%2 policy=%3 hasDirect=%4")
          .arg(expectedId, m_track.value(QStringLiteral("title")).toString().left(40),
               m_track.value(QStringLiteral("policy")).toString(),
               m_track.value(QStringLiteral("scTranscodingUrl")).toString().isEmpty() ? QStringLiteral("0") : QStringLiteral("1")));

  m_soundcloud->stream(QJsonObject::fromVariantMap(sanitizeTrack(m_track)),
                       [self = QPointer(this), generation, token, expectedId](
                           const QJsonObject &result, const QString &error) {
    if (!self || self->m_generation != generation || self->m_soundcloudRequestToken != token ||
        self->m_track.value(QStringLiteral("id")).toString() != expectedId) {
      SoundCloudHlsProxy::logLine(QStringLiteral("[sc-play] STALE stream reply id=%1").arg(expectedId));
      return;
    }
    if (!error.isEmpty()) {
      SoundCloudHlsProxy::logLine(QStringLiteral("[sc-play] STREAM ERROR id=%1 err=%2").arg(expectedId, error));
      self->fail(error);
      return;
    }
    const QUrl streamUrl(result.value(QStringLiteral("url")).toString());
    SoundCloudHlsProxy::logLine(
        QStringLiteral("[sc-play] RESOLVED id=%1 proto=%2 preset=%3 relay=%4 elapsed=%5ms")
            .arg(expectedId, result.value(QStringLiteral("protocol")).toString(),
                 result.value(QStringLiteral("preset")).toString(),
                 result.value(QStringLiteral("viaRelay")).toBool() ? QStringLiteral("1") : QStringLiteral("0"))
            .arg(self->m_startupTimer.elapsed()));
    if (!streamUrl.isValid() || streamUrl.scheme() != QStringLiteral("https")) {
      self->fail(tr("SoundCloud returned an invalid audio stream."));
      return;
    }

    const QString preset = result.value(QStringLiteral("preset")).toString();
    const QString mime = result.value(QStringLiteral("mimeType")).toString();
    const bool snipped = result.value(QStringLiteral("snipped")).toBool();

    const auto startUrl = [self, generation, token, expectedId, preset, mime, snipped](const QUrl &playUrl) {
      if (!self || self->m_generation != generation || self->m_soundcloudRequestToken != token ||
          self->m_track.value(QStringLiteral("id")).toString() != expectedId)
        return;
      self->m_proxy->clear();
      self->applyStreamQuality();
      self->m_track.insert(QStringLiteral("bitrate"), estimateSoundCloudBitrate(preset, mime));
      if (snipped)
        self->m_track.insert(QStringLiteral("snipped"), true);

      self->m_audioEngineOutput.setSurround(self->m_player, false);
      SoundCloudHlsProxy::logLine(
          QStringLiteral("[sc-play] setSource id=%1 url=%2 elapsed=%3ms")
              .arg(expectedId, playUrl.toString().left(90))
              .arg(self->m_startupTimer.elapsed()));
      self->m_player->setSource(playUrl);
      if (self->m_resumePaused) {
        self->m_player->pause();
        self->m_loading = false;
        self->m_resumePaused = false;
      } else {
        self->m_player->play();
      }
      self->applyPendingResume();
      self->m_restoringPlayback = false;
      self->savePlaybackState();
      if (self->m_persistenceEnabled && self->playing())
        self->m_persistTimer.start();
      emit self->stateChanged();
      self->updateSystemMedia();
    };

    if (isHlsStream(result, streamUrl) && self->m_scHlsProxy) {
      self->m_scHlsProxy->openPlaylist(
          streamUrl,
          [self, generation, token, expectedId, startUrl](const QUrl &localUrl, const QString &proxyError) {
        if (!self || self->m_generation != generation || self->m_soundcloudRequestToken != token ||
            self->m_track.value(QStringLiteral("id")).toString() != expectedId)
          return;
        if (!proxyError.isEmpty() || !localUrl.isValid()) {
          self->fail(proxyError.isEmpty() ? tr("Could not open SoundCloud stream.") : proxyError);
          return;
        }
        startUrl(localUrl);
      });
    } else {
      startUrl(streamUrl);
    }
  });
}

void PlaybackController::prepareSoundCloudTrack() {
  if (!m_soundcloud || m_preparedTrack.isEmpty())
    return;
  if (!m_scHlsProxy)
    m_scHlsProxy = new SoundCloudHlsProxy(this);

  const quint64 token = ++m_preparedResolveToken;
  const QVariantMap track = m_preparedTrack;
  const QString expectedId = track.value(QStringLiteral("id")).toString();

  m_soundcloud->stream(QJsonObject::fromVariantMap(sanitizeTrack(track)),
                       [self = QPointer(this), token, expectedId](
                           const QJsonObject &result, const QString &error) {
    if (!self || token != self->m_preparedResolveToken ||
        self->m_preparedTrack.value(QStringLiteral("id")).toString() != expectedId)
      return;
    if (!error.isEmpty())
      return;
    const QUrl streamUrl(result.value(QStringLiteral("url")).toString());
    if (!streamUrl.isValid() || streamUrl.scheme() != QStringLiteral("https"))
      return;
    const QString preset = result.value(QStringLiteral("preset")).toString();
    const QString mime = result.value(QStringLiteral("mimeType")).toString();

    const auto preloadUrl = [self, token, expectedId, preset, mime](const QUrl &playUrl) {
      if (!self || token != self->m_preparedResolveToken ||
          self->m_preparedTrack.value(QStringLiteral("id")).toString() != expectedId)
        return;
      self->m_preparedBitrate = estimateSoundCloudBitrate(preset, mime);
      self->m_nextProxy->clear();
      self->m_audioEngineOutput.setSurround(self->m_nextPlayer, false);
      self->m_nextPlayer->setSource(playUrl);
      self->m_nextPlayer->pause();
      self->maybeStartCrossfade();
    };

    if (isHlsStream(result, streamUrl) && self->m_scHlsProxy) {
      self->m_scHlsProxy->openPlaylist(
          streamUrl,
          [preloadUrl](const QUrl &localUrl, const QString &proxyError) {
        if (proxyError.isEmpty() && localUrl.isValid())
          preloadUrl(localUrl);
      });
    } else {
      preloadUrl(streamUrl);
    }
  });
}

bool PlaybackController::requestSoundCloudAutoplay(const QString &seed, bool mix) {
  if (!m_soundcloud || seed.isEmpty())
    return false;
  const quint64 requestId = (quint64{1} << 62) | ++m_soundcloudAutoplayToken;
  m_mixRequest = mix;
  m_autoplayRequest = requestId;
  m_soundcloud->upNext(seed, [self = QPointer(this), requestId](const QJsonObject &result, const QString &error) {
    if (!self || self->m_autoplayRequest != requestId)
      return;
    if (!error.isEmpty()) {
      self->m_autoplayRequest = 0;
      self->m_waitingForAutoplay = false;
      self->m_autoplayError = error;
      emit self->stateChanged();
      return;
    }
    self->applyAutoplay(result.value(QStringLiteral("items")).toArray());
  });
  return true;
}
