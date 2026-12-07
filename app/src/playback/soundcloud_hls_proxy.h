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

#pragma once

#include <QByteArray>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QUrl>
#include <functional>
#include <memory>

class QTcpSocket;

// Local loopback HLS proxy for SoundCloud fMP4/MP3 playlists.
// Prefetches init + leading segments in parallel over warm QNAM connections
// so Qt Multimedia opens local HTTP with zero TLS stalls and instant seeking.
class SoundCloudHlsProxy final : public QObject {
  Q_OBJECT

public:
  using ReadyCallback = std::function<void(const QUrl &localPlaylistUrl, const QString &error)>;

  explicit SoundCloudHlsProxy(QObject *parent = nullptr);
  ~SoundCloudHlsProxy() override;

  // Fetches and rewrites [remotePlaylistUrl], prefetches init + first segment,
  // and delivers the local loopback URL.
  void openPlaylist(const QUrl &remotePlaylistUrl, ReadyCallback done);
  void clear();

private:
  struct PendingSocket {
    QTcpSocket *socket{nullptr};
    bool headOnly{false};
  };

  struct Session {
    QString id;
    QByteArray rewrittenPlaylist;
    QHash<QString, QUrl> remoteUrls;
    QStringList segmentOrder;
    QHash<QString, QByteArray> cache;
    QStringList cacheOrder;
    QHash<QString, QByteArray> contentTypes;
    QSet<QString> inflight;
    QHash<QString, QList<PendingSocket>> waiters;
    QSet<QString> failed;
    ReadyCallback ready;
    bool readyDelivered{false};
    bool hasInit{false};
    bool initDone{false};
    bool firstSegDone{false};
  };

  bool ensureListening();
  void onNewConnection();
  void handleRequest(QTcpSocket *socket, const QByteArray &request);
  void prefetchSegment(const std::shared_ptr<Session> &session, const QString &key);
  void prefetchAhead(const std::shared_ptr<Session> &session, const QString &servedKey);
  void maybeDeliverReady(const std::shared_ptr<Session> &session);
  void sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                    const QByteArray &body, bool headOnly = false);
  void trimOldSessions();

  QTcpServer m_server;
  QNetworkAccessManager m_network;
  QHash<QString, std::shared_ptr<Session>> m_sessions;
  QStringList m_sessionOrder;
  quint64 m_nextSession{0};
};
