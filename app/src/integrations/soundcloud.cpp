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

#include "soundcloud.h"

#include "auth/auth_session_channel.h"
#include "provider_host/provider_host.h"
#include "providers/runtime/provider_runtime.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QJsonDocument>
#include <QProcess>
#include <QSettings>
#include <qtkeychain/keychain.h>
#include <utility>

namespace {
constexpr auto kKeychainService = "dev.sfg.orchard";
constexpr auto kKeychainEntry = "soundcloud-session";
constexpr auto kRelayKey = "soundcloud/relayUrl";
constexpr auto kHideSnippetsKey = "soundcloud/hideSnippets";
constexpr auto kClientIdKey = "soundcloud/clientId";

QString helperPath() {
#ifdef Q_OS_WIN
  return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("orchard-auth-helper.exe"));
#else
  return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("orchard-auth-helper"));
#endif
}
} // namespace

QString SoundCloud::defaultRelayUrl() {
  return QStringLiteral("https://orchard-sc-relay.vercel.app");
}

SoundCloud::SoundCloud(QObject *parent, bool restore)
    : QObject(parent),
      m_runtime(new ProviderRuntime(orchard::provider::soundcloudBundle(), this)),
      m_streamRuntime(new ProviderRuntime(orchard::provider::soundcloudBundle(), this)) {
  connect(m_runtime, &ProviderRuntime::invocationSucceeded, this,
          [this](quint64 id, const QJsonValue &result) { finishCall(m_calls, id, result, {}); });
  connect(m_runtime, &ProviderRuntime::invocationFailed, this,
          [this](quint64 id, const QString &error) { finishCall(m_calls, id, {}, error); });
  connect(m_streamRuntime, &ProviderRuntime::invocationSucceeded, this,
          [this](quint64 id, const QJsonValue &result) { finishCall(m_streamCalls, id, result, {}); });
  connect(m_streamRuntime, &ProviderRuntime::invocationFailed, this,
          [this](quint64 id, const QString &error) { finishCall(m_streamCalls, id, {}, error); });

  QSettings settings;
  if (settings.contains(QString::fromLatin1(kRelayKey)))
    m_relayUrl = settings.value(QString::fromLatin1(kRelayKey)).toString().trimmed();
  else
    m_relayUrl = defaultRelayUrl();
  m_hideSnippets = settings.value(QString::fromLatin1(kHideSnippetsKey), false).toBool();
  m_clientId = settings.value(QString::fromLatin1(kClientIdKey)).toString().trimmed();

  if (restore)
    restoreSession();
}

SoundCloud::~SoundCloud() {
  if (m_helper) {
    m_helper->disconnect(this);
    m_helper->kill();
    m_helper->waitForFinished(1000);
  }
}

bool SoundCloud::loginAvailable() const {
#ifdef ORCHARD_NATIVE_COOKIE_AUTH
  return true;
#else
  return false;
#endif
}

void SoundCloud::setStatus(const QString &status) {
  if (m_status == status)
    return;
  m_status = status;
  emit changed();
}

void SoundCloud::setMessage(const QString &message, bool error) {
  if (m_message == message && m_messageIsError == error)
    return;
  m_message = message;
  m_messageIsError = error;
  emit changed();
}

void SoundCloud::setRelayUrl(const QString &url) {
  const QString trimmed = url.trimmed();
  if (m_relayUrl == trimmed)
    return;
  m_relayUrl = trimmed;
  m_configuredFor.clear();
  m_streamConfiguredFor.clear();
  QSettings().setValue(QString::fromLatin1(kRelayKey), m_relayUrl);
  emit changed();
}

void SoundCloud::resetRelayUrl() {
  setRelayUrl(defaultRelayUrl());
}

void SoundCloud::setHideSnippets(bool hide) {
  if (m_hideSnippets == hide)
    return;
  m_hideSnippets = hide;
  m_configuredFor.clear();
  m_streamConfiguredFor.clear();
  QSettings().setValue(QString::fromLatin1(kHideSnippetsKey), m_hideSnippets);
  emit changed();
}

void SoundCloud::restoreSession() {
  setStatus(QStringLiteral("restoring"));
  auto *job = new QKeychain::ReadPasswordJob(QString::fromLatin1(kKeychainService), this);
  job->setKey(QString::fromLatin1(kKeychainEntry));
  job->setInsecureFallback(false);
  connect(job, &QKeychain::Job::finished, this, [this](QKeychain::Job *base) {
    if (m_status != QStringLiteral("restoring"))
      return;
    auto *read = static_cast<QKeychain::ReadPasswordJob *>(base);
    const QJsonObject stored = QJsonDocument::fromJson(read->textData().toUtf8()).object();
    m_oauthToken = stored.value(QStringLiteral("oauthToken")).toString().trimmed();
    m_username = stored.value(QStringLiteral("username")).toString().trimmed();
    if (read->error() != QKeychain::NoError && read->error() != QKeychain::EntryNotFound)
      qWarning().noquote() << "Could not read the SoundCloud session from the OS keychain:"
                           << read->errorString();
    if (m_oauthToken.isEmpty()) {
      setStatus(QStringLiteral("disconnected"));
    } else {
      setStatus(QStringLiteral("connected"));
      verifyAccount();
      refreshPlaylists();
    }
  });
  job->start();
}

void SoundCloud::persistSession() {
  auto *job = new QKeychain::WritePasswordJob(QString::fromLatin1(kKeychainService), this);
  job->setKey(QString::fromLatin1(kKeychainEntry));
  job->setInsecureFallback(false);
  job->setTextData(QString::fromUtf8(QJsonDocument(QJsonObject{
      {QStringLiteral("oauthToken"), m_oauthToken},
      {QStringLiteral("username"), m_username},
  }).toJson(QJsonDocument::Compact)));
  connect(job, &QKeychain::Job::finished, this, [this](QKeychain::Job *done) {
    if (done->error() != QKeychain::NoError && connected())
      setMessage(tr("SoundCloud is connected until Orchard quits: %1").arg(done->errorString()), true);
  });
  job->start();
}

void SoundCloud::cacheClientId(const QString &clientId) {
  const QString clean = clientId.trimmed();
  if (clean.size() != 32 || clean == m_clientId)
    return;
  m_clientId = clean;
  QSettings().setValue(QString::fromLatin1(kClientIdKey), m_clientId);
}

void SoundCloud::verifyAccount() {
  if (m_oauthToken.isEmpty())
    return;
  call(QStringLiteral("account.me"), {}, [this](const QJsonValue &result, const QString &error) {
    if (!error.isEmpty()) {
      qWarning().noquote() << "SoundCloud account check failed:" << error;
      return;
    }
    const QJsonObject obj = result.toObject();
    cacheClientId(obj.value(QStringLiteral("clientId")).toString());
    const QString name = obj.value(QStringLiteral("username")).toString().trimmed();
    if (!name.isEmpty() && name != m_username) {
      m_username = name;
      persistSession();
      emit changed();
    }
  });
}

void SoundCloud::connectAccount() {
  if (!loginAvailable() || m_helper || m_status == QStringLiteral("restoring") ||
      m_status == QStringLiteral("connecting"))
    return;
  const quint64 generation = ++m_loginGeneration;
  setStatus(QStringLiteral("connecting"));
  setMessage(tr("Log in to SoundCloud in the window that opened."));
  runHelper(QStringLiteral("--soundcloud-login"), [this, generation](const QJsonObject &result) {
    if (generation != m_loginGeneration)
      return;
    const QString token = result.value(QStringLiteral("oauthToken")).toString().trimmed();
    if (token.isEmpty()) {
      setStatus(m_oauthToken.isEmpty() ? QStringLiteral("disconnected") : QStringLiteral("connected"));
      const QString error = result.value(QStringLiteral("error")).toString();
      setMessage(error.isEmpty() ? tr("SoundCloud sign-in closed before it finished.") : error,
                 !error.isEmpty());
      return;
    }
    saveToken(token);
  });
}

void SoundCloud::saveToken(const QString &oauthToken) {
  QString token = oauthToken.trimmed();
  if (token.startsWith(QStringLiteral("oauth_token="), Qt::CaseInsensitive))
    token = token.mid(12).trimmed();
  if (token.isEmpty()) {
    setMessage(tr("Paste a valid SoundCloud oauth_token cookie."), true);
    return;
  }
  ++m_loginGeneration;
  m_oauthToken = token;
  m_username.clear();
  m_configuredFor.clear();
  m_streamConfiguredFor.clear();
  m_libraryLoaded = false;
  setStatus(QStringLiteral("connected"));
  setMessage(tr("Connected to SoundCloud. Verifying account…"));
  call(QStringLiteral("account.me"), {}, [this, token](const QJsonValue &result, const QString &error) {
    if (m_oauthToken != token)
      return;
    if (!error.isEmpty()) {
      m_oauthToken.clear();
      m_configuredFor.clear();
      setStatus(QStringLiteral("disconnected"));
      setMessage(tr("SoundCloud rejected this token: %1").arg(error), true);
      return;
    }
    m_username = result.toObject().value(QStringLiteral("username")).toString().trimmed();
    persistSession();
    setMessage(m_username.isEmpty()
                   ? tr("Connected to SoundCloud.")
                   : tr("Connected to SoundCloud as %1.").arg(m_username));
    emit changed();
    refreshLibrary();
    refreshPlaylists();
  });
}

void SoundCloud::cancelConnection() {
  if (m_status != QStringLiteral("connecting"))
    return;
  ++m_loginGeneration;
  if (m_helper)
    m_helper->terminate();
  setStatus(m_oauthToken.isEmpty() ? QStringLiteral("disconnected") : QStringLiteral("connected"));
  setMessage(tr("SoundCloud sign-in cancelled."));
}

void SoundCloud::disconnectAccount() {
  ++m_loginGeneration;
  ++m_libraryGeneration;
  m_oauthToken.clear();
  m_username.clear();
  m_configuredFor.clear();
  m_streamConfiguredFor.clear();
  m_librarySections.clear();
  m_libraryError.clear();
  m_libraryLoading = false;
  m_libraryLoaded = false;
  m_playlists.clear();
  auto *job = new QKeychain::DeletePasswordJob(QString::fromLatin1(kKeychainService), this);
  job->setKey(QString::fromLatin1(kKeychainEntry));
  job->setInsecureFallback(false);
  job->start();
  setStatus(QStringLiteral("disconnected"));
  setMessage(tr("Disconnected from SoundCloud."));
  emit libraryChanged();
  emit playlistsChanged();
}

void SoundCloud::runHelper(const QString &mode, std::function<void(const QJsonObject &)> done) {
  if (m_helper) {
    done({});
    return;
  }
  m_helperResult = {};
  m_helperDone = std::move(done);
  m_helperServer = new AuthSessionServer(
      [this](const QJsonObject &result) {
        m_helperResult = result;
        return true;
      },
      this);
  if (!m_helperServer->start()) {
    m_helperServer->deleteLater();
    m_helperServer = nullptr;
    std::exchange(m_helperDone, {})({});
    return;
  }
  m_helper = new QProcess(this);
  m_helper->setStandardOutputFile(QProcess::nullDevice());
  const auto finish = [this] {
    if (!m_helper)
      return;
    m_helper->deleteLater();
    m_helper = nullptr;
    m_helperServer->close();
    m_helperServer->deleteLater();
    m_helperServer = nullptr;
    if (auto callback = std::exchange(m_helperDone, {}))
      callback(std::exchange(m_helperResult, {}));
  };
  connect(m_helper, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, finish);
  connect(m_helper, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart)
      finish();
  });
  m_helper->start(helperPath(), {QStringLiteral("--auth-socket"), m_helperServer->name(), mode});
  m_helper->closeWriteChannel();
}
