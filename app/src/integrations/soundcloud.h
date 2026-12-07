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

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <functional>

class AuthSessionServer;
class ProviderRuntime;
class QProcess;

class SoundCloud final : public QObject {
  Q_OBJECT
  Q_PROPERTY(QString status READ status NOTIFY changed)
  Q_PROPERTY(bool connected READ connected NOTIFY changed)
  Q_PROPERTY(bool loginAvailable READ loginAvailable CONSTANT)
  Q_PROPERTY(QString username READ username NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
  Q_PROPERTY(bool messageIsError READ messageIsError NOTIFY changed)
  Q_PROPERTY(QString relayUrl READ relayUrl WRITE setRelayUrl NOTIFY changed)
  Q_PROPERTY(bool hideSnippets READ hideSnippets WRITE setHideSnippets NOTIFY changed)
  Q_PROPERTY(QVariantList librarySections READ librarySections NOTIFY libraryChanged)
  Q_PROPERTY(bool libraryLoading READ libraryLoading NOTIFY libraryChanged)
  Q_PROPERTY(QString libraryError READ libraryError NOTIFY libraryChanged)
  Q_PROPERTY(QVariantList playlists READ playlists NOTIFY playlistsChanged)

public:
  using PageReply = std::function<void(const QJsonObject &page, const QString &error)>;

  explicit SoundCloud(QObject *parent = nullptr, bool restore = true);
  ~SoundCloud() override;

  static QString defaultRelayUrl();
  static bool isSoundCloudId(const QString &browseId) {
    return browseId.startsWith(QStringLiteral("sc."));
  }

  [[nodiscard]] QString status() const { return m_status; }
  [[nodiscard]] bool connected() const { return m_status == QStringLiteral("connected"); }
  [[nodiscard]] bool loginAvailable() const;
  [[nodiscard]] QString username() const { return m_username; }
  [[nodiscard]] QString message() const { return m_message; }
  [[nodiscard]] bool messageIsError() const { return m_messageIsError; }
  [[nodiscard]] QString relayUrl() const { return m_relayUrl; }
  void setRelayUrl(const QString &url);
  [[nodiscard]] bool hideSnippets() const { return m_hideSnippets; }
  void setHideSnippets(bool hide);

  [[nodiscard]] QVariantList librarySections() const { return m_librarySections; }
  [[nodiscard]] bool libraryLoading() const { return m_libraryLoading; }
  [[nodiscard]] QString libraryError() const { return m_libraryError; }
  [[nodiscard]] QVariantList playlists() const { return m_playlists; }

  Q_INVOKABLE void connectAccount();
  Q_INVOKABLE void saveToken(const QString &oauthToken);
  Q_INVOKABLE void cancelConnection();
  Q_INVOKABLE void disconnectAccount();
  Q_INVOKABLE void resetRelayUrl();
  Q_INVOKABLE void loadLibrary();
  Q_INVOKABLE void refreshLibrary();
  Q_INVOKABLE void refreshPlaylists();

  // soundcloud_catalog.cpp
  void search(const QString &query, const QString &filter, PageReply done);
  void detail(const QString &browseId, PageReply done);
  void stream(const QJsonObject &track, PageReply done);
  void upNext(const QString &seed, PageReply done);
  void libraryAction(const QString &method, const QJsonObject &payload, PageReply done);

signals:
  void changed();
  void libraryChanged();
  void playlistsChanged();

private:
  using CallReply = std::function<void(const QJsonValue &result, const QString &error)>;

  void setStatus(const QString &status);
  void setMessage(const QString &message, bool error = false);
  void restoreSession();
  void persistSession();
  void verifyAccount();
  void runHelper(const QString &mode, std::function<void(const QJsonObject &)> done);
  void call(const QString &method, const QJsonObject &payload, CallReply done);
  void callStream(const QString &method, const QJsonObject &payload, CallReply done);
  void configureRuntime(ProviderRuntime *runtime, QString &configuredKey,
                        QHash<quint64, CallReply> &calls,
                        std::function<void(const QString &error)> done);
  void finishCall(QHash<quint64, CallReply> &calls, quint64 requestId,
                  const QJsonValue &result, const QString &error);
  void cacheClientId(const QString &clientId);

  ProviderRuntime *m_runtime;
  ProviderRuntime *m_streamRuntime;
  QProcess *m_helper{nullptr};
  AuthSessionServer *m_helperServer{nullptr};
  QJsonObject m_helperResult;
  std::function<void(const QJsonObject &)> m_helperDone;
  QString m_oauthToken;
  QString m_username;
  QString m_clientId;
  QString m_relayUrl;
  bool m_hideSnippets{false};
  QString m_configuredFor;
  QString m_streamConfiguredFor;
  QHash<quint64, CallReply> m_calls;
  QHash<quint64, CallReply> m_streamCalls;
  QString m_status{QStringLiteral("disconnected")};
  QString m_message;
  bool m_messageIsError{false};
  quint64 m_loginGeneration{0};

  QVariantList m_librarySections;
  QString m_libraryError;
  bool m_libraryLoading{false};
  bool m_libraryLoaded{false};
  QVariantList m_playlists;
  quint64 m_libraryGeneration{0};
};
