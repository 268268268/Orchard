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
#include <QElapsedTimer>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <functional>
#include <memory>

// Local loopback HLS proxy for SoundCloud fMP4/MP3 playlists.
// Prefetches init + leading segments in parallel over warm QNAM connections
// with a bounded sliding-window cache (~0.8 MB max per active track).
class SoundCloudHlsProxy final : public QObject {
  Q_OBJECT

public:
  using ReadyCallback = std::function<void(const QUrl &localPlaylistUrl, const QString &error)>;

  explicit SoundCloudHlsProxy(QObject *parent = nullptr);
  ~SoundCloudHlsProxy() override;

  void openPlaylist(const QUrl &remotePlaylistUrl, ReadyCallback done);
  void clear();

  static void logLine(const QString &line);

private:
  struct PendingSocket {
    QPointer<QTcpSocket> socket;
    bool headOnly{false};
    qint64 rangeStart{-1};
    qint64 rangeEnd{-1};
  };

  struct Session {
    QString id;
    QElapsedTimer clock;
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
    bool initFailed{false};
    bool firstSegDone{false};
    bool firstSegFailed{false};
    QString firstError;
  };

  bool ensureListening();
  void onNewConnection();
  void handleRequest(QTcpSocket *socket, const QByteArray &request);
  void prefetchSegment(const std::shared_ptr<Session> &session, const QString &key);
  void prefetchAhead(const std::shared_ptr<Session> &session, const QString &servedKey);
  void maybeDeliverReady(const std::shared_ptr<Session> &session);
  void sendResponse(QTcpSocket *socket, int status, const QByteArray &contentType,
                    const QByteArray &body, bool headOnly = false,
                    qint64 rangeStart = -1, qint64 rangeEnd = -1);
  void trimOldSessions();

  QTcpServer m_server;
  QNetworkAccessManager m_network;
  QHash<QString, std::shared_ptr<Session>> m_sessions;
  QStringList m_sessionOrder;
  quint64 m_nextSession{0};
};
