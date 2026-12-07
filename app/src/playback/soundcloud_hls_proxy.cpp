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

#include "soundcloud_hls_proxy.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

namespace {
constexpr int kMaxSessions = 2;
constexpr int kPrefetchWindow = 2;
constexpr int kMaxCachedSegments = 4; // ~0.8 MB max per active track.
constexpr int kRequestTimeoutMs = 12000;

QNetworkRequest makeCdnRequest(const QUrl &url) {
  QNetworkRequest req(url);
  req.setAttribute(QNetworkRequest::Http2AllowedAttribute, true);
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
  req.setTransferTimeout(kRequestTimeoutMs);
  req.setRawHeader("User-Agent",
                   "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
  return req;
}

QByteArray guessMimeType(const QString &key, const QByteArray &upstream) {
  if (!upstream.isEmpty())
    return upstream;
  if (key.endsWith(QStringLiteral(".m3u8")))
    return QByteArrayLiteral("application/vnd.apple.mpegurl");
  if (key.endsWith(QStringLiteral(".mp4")) || key.endsWith(QStringLiteral(".m4s")))
    return QByteArrayLiteral("audio/mp4");
  if (key.endsWith(QStringLiteral(".mp3")))
    return QByteArrayLiteral("audio/mpeg");
  if (key.endsWith(QStringLiteral(".ts")))
    return QByteArrayLiteral("video/mp2t");
  return QByteArrayLiteral("application/octet-stream");
}

QString extensionForUrl(const QUrl &url) {
  const QString path = url.path();
  const int dot = path.lastIndexOf(QLatin1Char('.'));
  if (dot >= 0 && path.size() - dot <= 5)
    return path.mid(dot);
  return QStringLiteral(".m4s");
}
} // namespace

void SoundCloudHlsProxy::logLine(const QString &line) {
  static const bool enabled = qEnvironmentVariableIsSet("ORCHARD_SC_DEBUG");
  if (!enabled)
    return;
  const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  if (base.isEmpty())
    return;
  QDir().mkpath(base);
  QFile file(base + QStringLiteral("/soundcloud-playback.log"));
  if (file.open(QIODevice::Append | QIODevice::Text)) {
    const QByteArray out = (QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs) +
                            QStringLiteral(" ") + line + QLatin1Char('\n')).toUtf8();
    file.write(out);
    file.flush();
  }
}

SoundCloudHlsProxy::SoundCloudHlsProxy(QObject *parent)
    : QObject(parent), m_server(this), m_network(this) {
  connect(&m_server, &QTcpServer::newConnection, this, &SoundCloudHlsProxy::onNewConnection);
}

SoundCloudHlsProxy::~SoundCloudHlsProxy() {
  clear();
}

bool SoundCloudHlsProxy::ensureListening() {
  if (m_server.isListening())
    return true;
  return m_server.listen(QHostAddress::LocalHost, 0);
}

void SoundCloudHlsProxy::clear() {
  m_sessions.clear();
  m_sessionOrder.clear();
}

void SoundCloudHlsProxy::trimOldSessions() {
  while (m_sessionOrder.size() > kMaxSessions) {
    const QString oldest = m_sessionOrder.takeFirst();
    m_sessions.remove(oldest);
  }
}

void SoundCloudHlsProxy::openPlaylist(const QUrl &remotePlaylistUrl, ReadyCallback done) {
  if (!ensureListening()) {
    done({}, tr("Could not start local SoundCloud audio proxy."));
    return;
  }

  auto session = std::make_shared<Session>();
  session->id = QString::number(++m_nextSession);
  session->clock.start();
  session->ready = std::move(done);
  m_sessions.insert(session->id, session);
  m_sessionOrder.append(session->id);
  trimOldSessions();

  logLine(QStringLiteral("[proxy s=%1] openPlaylist host=%2 path=%3")
              .arg(session->id, remotePlaylistUrl.host(), remotePlaylistUrl.path().left(80)));

  QNetworkReply *reply = m_network.get(makeCdnRequest(remotePlaylistUrl));
  connect(reply, &QNetworkReply::finished, this,
          [self = QPointer(this), reply, session, remotePlaylistUrl] {
    reply->deleteLater();
    if (!self || !self->m_sessions.contains(session->id))
      return;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError) {
      logLine(QStringLiteral("[proxy s=%1] playlist FAILED status=%2 err=%3 (%4ms)")
                  .arg(session->id).arg(status).arg(reply->errorString()).arg(session->clock.elapsed()));
      if (session->ready && !session->readyDelivered) {
        session->readyDelivered = true;
        auto cb = std::move(session->ready);
        cb({}, tr("Could not load SoundCloud playlist: %1").arg(reply->errorString()));
      }
      return;
    }

    const QString body = QString::fromUtf8(reply->readAll());
    logLine(QStringLiteral("[proxy s=%1] playlist OK status=%2 bytes=%3 (%4ms)")
                .arg(session->id).arg(status).arg(body.size()).arg(session->clock.elapsed()));

    // Handle master playlist (#EXT-X-STREAM-INF) by following the first variant.
    if (body.contains(QStringLiteral("#EXT-X-STREAM-INF"))) {
      const QStringList lines = body.split(QRegularExpression(QStringLiteral("\\r?\\n")));
      for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty() && !trimmed.startsWith(QLatin1Char('#'))) {
          const QUrl variantUrl = remotePlaylistUrl.resolved(QUrl(trimmed));
          logLine(QStringLiteral("[proxy s=%1] master playlist -> following variant").arg(session->id));
          auto cb = std::move(session->ready);
          session->readyDelivered = true;
          self->m_sessions.remove(session->id);
          self->m_sessionOrder.removeAll(session->id);
          self->openPlaylist(variantUrl, std::move(cb));
          return;
        }
      }
    }

    const QString baseLocal = QStringLiteral("http://127.0.0.1:%1/sc/%2/")
                                  .arg(self->m_server.serverPort())
                                  .arg(session->id);

    static const QRegularExpression mapRx(QStringLiteral("(#EXT-X-MAP:[^\\r\\n]*URI=\")([^\"]+)(\")"));
    QStringList outLines;
    int segIndex = 0;

    const QStringList lines = body.split(QRegularExpression(QStringLiteral("\\r?\\n")));
    for (const QString &line : lines) {
      const QString trimmed = line.trimmed();
      if (trimmed.isEmpty())
        continue;
      if (trimmed.startsWith(QStringLiteral("#EXT-X-MAP:"))) {
        const auto m = mapRx.match(trimmed);
        if (m.hasMatch()) {
          const QUrl initUrl = remotePlaylistUrl.resolved(QUrl(m.captured(2)));
          const QString key = QStringLiteral("init") + extensionForUrl(initUrl);
          session->remoteUrls.insert(key, initUrl);
          session->hasInit = true;
          QString rewritten = trimmed;
          rewritten.replace(m.capturedStart(2), m.capturedLength(2), baseLocal + key);
          outLines.append(rewritten);
          continue;
        }
      }
      if (trimmed.startsWith(QLatin1Char('#'))) {
        outLines.append(trimmed);
        continue;
      }
      const QUrl segUrl = remotePlaylistUrl.resolved(QUrl(trimmed));
      const QString key = QStringLiteral("seg%1%2").arg(segIndex++).arg(extensionForUrl(segUrl));
      session->remoteUrls.insert(key, segUrl);
      session->segmentOrder.append(key);
      outLines.append(baseLocal + key);
    }

    session->rewrittenPlaylist = (outLines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();

    if (session->segmentOrder.isEmpty()) {
      logLine(QStringLiteral("[proxy s=%1] no segments found, passing remote URL").arg(session->id));
      if (session->ready && !session->readyDelivered) {
        session->readyDelivered = true;
        auto cb = std::move(session->ready);
        cb(remotePlaylistUrl, {});
      }
      return;
    }

    if (session->hasInit) {
      for (auto it = session->remoteUrls.cbegin(); it != session->remoteUrls.cend(); ++it) {
        if (it.key().startsWith(QStringLiteral("init"))) {
          self->prefetchSegment(session, it.key());
          break;
        }
      }
    } else {
      session->initDone = true;
    }

    const int initialCount = qMin(kPrefetchWindow, static_cast<int>(session->segmentOrder.size()));
    for (int i = 0; i < initialCount; ++i)
      self->prefetchSegment(session, session->segmentOrder.at(i));
  });
}

void SoundCloudHlsProxy::prefetchSegment(const std::shared_ptr<Session> &session, const QString &key) {
  if (!session || session->cache.contains(key) || session->inflight.contains(key))
    return;
  const QUrl url = session->remoteUrls.value(key);
  if (!url.isValid())
    return;
  session->inflight.insert(key);
  session->failed.remove(key);

  QNetworkReply *reply = m_network.get(makeCdnRequest(url));
  connect(reply, &QNetworkReply::finished, this, [self = QPointer(this), reply, session, key] {
    reply->deleteLater();
    if (!self)
      return;
    session->inflight.remove(key);
    const bool ok = reply->error() == QNetworkReply::NoError;
    QByteArray data;
    QByteArray mime;
    if (ok) {
      data = reply->readAll();
      mime = reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
      session->cache.insert(key, data);
      session->contentTypes.insert(key, guessMimeType(key, mime));
      if (!key.startsWith(QStringLiteral("init"))) {
        session->cacheOrder.removeAll(key);
        session->cacheOrder.append(key);
        while (session->cacheOrder.size() > kMaxCachedSegments) {
          const QString victim = session->cacheOrder.takeFirst();
          session->cache.remove(victim);
          session->contentTypes.remove(victim);
        }
      }
    } else {
      session->failed.insert(key);
      if (session->firstError.isEmpty())
        session->firstError = reply->errorString();
      logLine(QStringLiteral("[proxy s=%1] seg %2 FAILED err=%3 (%4ms)")
                  .arg(session->id, key, reply->errorString()).arg(session->clock.elapsed()));
    }

    if (key.startsWith(QStringLiteral("init"))) {
      session->initDone = true;
      session->initFailed = !ok;
    }
    if (!session->segmentOrder.isEmpty() && key == session->segmentOrder.first()) {
      session->firstSegDone = true;
      session->firstSegFailed = !ok;
    }
    self->maybeDeliverReady(session);

    const auto waiters = session->waiters.take(key);
    for (const auto &w : waiters) {
      if (!w.socket || w.socket->state() != QAbstractSocket::ConnectedState)
        continue;
      if (ok)
        self->sendResponse(w.socket.data(), 200, session->contentTypes.value(key), data,
                           w.headOnly, w.rangeStart, w.rangeEnd);
      else
        self->sendResponse(w.socket.data(), 502, QByteArrayLiteral("text/plain"),
                           QByteArrayLiteral("Segment fetch failed"), w.headOnly);
    }
  });
}

void SoundCloudHlsProxy::maybeDeliverReady(const std::shared_ptr<Session> &session) {
  if (!session || session->readyDelivered || !session->ready)
    return;
  if (!session->initDone || !session->firstSegDone)
    return;
  session->readyDelivered = true;
  auto cb = std::move(session->ready);
  if (session->initFailed || session->firstSegFailed) {
    cb({}, tr("SoundCloud audio segment failed: %1").arg(session->firstError));
    return;
  }
  const QUrl localUrl(QStringLiteral("http://127.0.0.1:%1/sc/%2/playlist.m3u8")
                          .arg(m_server.serverPort())
                          .arg(session->id));
  logLine(QStringLiteral("[proxy s=%1] READY url=%2 (%3ms)")
              .arg(session->id, localUrl.toString()).arg(session->clock.elapsed()));
  cb(localUrl, {});
}

void SoundCloudHlsProxy::prefetchAhead(const std::shared_ptr<Session> &session, const QString &servedKey) {
  const int idx = session->segmentOrder.indexOf(servedKey);
  if (idx < 0)
    return;
  const int limit = qMin(static_cast<int>(session->segmentOrder.size()), idx + 1 + kPrefetchWindow);
  for (int i = idx + 1; i < limit; ++i)
    prefetchSegment(session, session->segmentOrder.at(i));
}

void SoundCloudHlsProxy::onNewConnection() {
  while (QTcpSocket *socket = m_server.nextPendingConnection()) {
    auto buffer = std::make_shared<QByteArray>();
    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
      buffer->append(socket->readAll());
      const int headerEnd = buffer->indexOf("\r\n\r\n");
      if (headerEnd < 0)
        return;
      const QByteArray request = buffer->left(headerEnd);
      buffer->clear();
      handleRequest(socket, request);
    });
  }
}

void SoundCloudHlsProxy::handleRequest(QTcpSocket *socket, const QByteArray &request) {
  const QList<QByteArray> lines = request.split('\n');
  if (lines.isEmpty()) {
    sendResponse(socket, 400, QByteArrayLiteral("text/plain"), QByteArrayLiteral("Bad Request"));
    return;
  }
  const QList<QByteArray> parts = lines.first().trimmed().split(' ');
  if (parts.size() < 2) {
    sendResponse(socket, 400, QByteArrayLiteral("text/plain"), QByteArrayLiteral("Bad Request"));
    return;
  }
  const bool headOnly = parts.at(0).toUpper() == "HEAD";
  qint64 rangeStart = -1;
  qint64 rangeEnd = -1;
  for (int i = 1; i < lines.size(); ++i) {
    const QByteArray h = lines.at(i).trimmed();
    if (h.toLower().startsWith("range:")) {
      const QByteArray val = h.mid(6).trimmed();
      if (val.startsWith("bytes=")) {
        const QList<QByteArray> bounds = val.mid(6).split('-');
        if (bounds.size() == 2) {
          bool ok1 = false, ok2 = false;
          const qint64 s = bounds.at(0).toLongLong(&ok1);
          const qint64 e = bounds.at(1).toLongLong(&ok2);
          if (ok1) rangeStart = s;
          if (ok2) rangeEnd = e;
        }
      }
    }
  }

  const QString path = QString::fromUtf8(parts.at(1));
  const QStringList segs = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
  if (segs.size() != 3 || segs.at(0) != QStringLiteral("sc")) {
    sendResponse(socket, 404, QByteArrayLiteral("text/plain"), QByteArrayLiteral("Not Found"), headOnly);
    return;
  }
  const auto session = m_sessions.value(segs.at(1));
  if (!session) {
    sendResponse(socket, 404, QByteArrayLiteral("text/plain"), QByteArrayLiteral("Expired"), headOnly);
    return;
  }
  const QString key = segs.at(2);
  if (key == QStringLiteral("playlist.m3u8")) {
    sendResponse(socket, 200, QByteArrayLiteral("application/vnd.apple.mpegurl"),
                 session->rewrittenPlaylist, headOnly, rangeStart, rangeEnd);
    return;
  }
  if (!session->remoteUrls.contains(key)) {
    sendResponse(socket, 404, QByteArrayLiteral("text/plain"), QByteArrayLiteral("Missing Segment"), headOnly);
    return;
  }

  prefetchAhead(session, key);

  if (session->cache.contains(key)) {
    sendResponse(socket, 200, session->contentTypes.value(key, guessMimeType(key, {})),
                 session->cache.value(key), headOnly, rangeStart, rangeEnd);
    return;
  }

  session->waiters[key].append({QPointer<QTcpSocket>(socket), headOnly, rangeStart, rangeEnd});
  prefetchSegment(session, key);
}

void SoundCloudHlsProxy::sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                                      const QByteArray &body, bool headOnly,
                                      qint64 rangeStart, qint64 rangeEnd) {
  if (!socket || socket->state() != QAbstractSocket::ConnectedState)
    return;

  QByteArray payload = body;
  int httpStatus = status;
  QByteArray extraHeaders;

  if (status == 200 && rangeStart >= 0 && !body.isEmpty()) {
    const qint64 total = body.size();
    const qint64 s = qBound<qint64>(0, rangeStart, total - 1);
    const qint64 e = rangeEnd >= s ? qMin<qint64>(rangeEnd, total - 1) : total - 1;
    payload = body.mid(static_cast<qsizetype>(s), static_cast<qsizetype>(e - s + 1));
    httpStatus = 206;
    extraHeaders.append("Content-Range: bytes ")
        .append(QByteArray::number(s)).append('-')
        .append(QByteArray::number(e)).append('/')
        .append(QByteArray::number(total)).append("\r\n");
  }

  const QByteArray reason = httpStatus == 200 ? "OK"
                            : httpStatus == 206 ? "Partial Content"
                            : httpStatus == 404 ? "Not Found" : "Error";
  QByteArray header;
  header.append("HTTP/1.1 ").append(QByteArray::number(httpStatus)).append(' ').append(reason).append("\r\n");
  header.append("Content-Type: ").append(contentType).append("\r\n");
  header.append("Accept-Ranges: bytes\r\n");
  header.append(extraHeaders);
  header.append("Content-Length: ").append(QByteArray::number(payload.size())).append("\r\n");
  header.append("Connection: close\r\n\r\n");
  socket->write(header);
  if (!headOnly && !payload.isEmpty())
    socket->write(payload);
  socket->flush();
  socket->disconnectFromHost();
}
