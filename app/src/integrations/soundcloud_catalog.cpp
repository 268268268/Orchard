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

#include "providers/runtime/provider_runtime.h"

#include <QCryptographicHash>
#include <QJsonArray>

namespace {
QString sessionKey(const QString &oauthToken, const QString &relayUrl,
                   const QString &clientId, bool hideSnippets) {
  const QString raw = oauthToken + QLatin1Char('|') + relayUrl + QLatin1Char('|') +
                      clientId + QLatin1Char('|') + (hideSnippets ? QLatin1Char('1') : QLatin1Char('0'));
  return QString::fromLatin1(QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Sha256).toHex());
}
} // namespace

void SoundCloud::finishCall(QHash<quint64, CallReply> &calls, quint64 requestId,
                            const QJsonValue &result, const QString &error) {
  if (auto callback = calls.take(requestId))
    callback(result, error);
}

void SoundCloud::configureRuntime(ProviderRuntime *runtime, QString &configuredKey,
                                  QHash<quint64, CallReply> &calls,
                                  std::function<void(const QString &error)> done) {
  const QString key = sessionKey(m_oauthToken, m_relayUrl, m_clientId, m_hideSnippets);
  if (key == configuredKey) {
    done({});
    return;
  }
  const quint64 id = runtime->invoke(QStringLiteral("session.set"), QJsonObject{
      {QStringLiteral("oauthToken"), m_oauthToken},
      {QStringLiteral("relayUrl"), m_relayUrl},
      {QStringLiteral("clientId"), m_clientId},
      {QStringLiteral("hideSnippets"), m_hideSnippets},
      {QStringLiteral("enabled"), true},
  });
  calls.insert(id, [&configuredKey, key, done](const QJsonValue &, const QString &error) {
    if (error.isEmpty())
      configuredKey = key;
    done(error);
  });
}

void SoundCloud::call(const QString &method, const QJsonObject &payload, CallReply done) {
  configureRuntime(m_runtime, m_configuredFor, m_calls,
                   [this, method, payload, done = std::move(done)](const QString &configureError) {
    if (!configureError.isEmpty()) {
      done({}, configureError);
      return;
    }
    const quint64 id = m_runtime->invoke(method, payload);
    m_calls.insert(id, [done](const QJsonValue &result, const QString &error) {
      const QJsonObject failure = result.toObject().value(QStringLiteral("error")).toObject();
      if (!error.isEmpty() || failure.isEmpty()) {
        done(error.isEmpty() ? result : QJsonValue(), error);
        return;
      }
      done({}, failure.value(QStringLiteral("message")).toString());
    });
  });
}

void SoundCloud::callStream(const QString &method, const QJsonObject &payload, CallReply done) {
  configureRuntime(m_streamRuntime, m_streamConfiguredFor, m_streamCalls,
                   [this, method, payload, done = std::move(done)](const QString &configureError) {
    if (!configureError.isEmpty()) {
      done({}, configureError);
      return;
    }
    const quint64 id = m_streamRuntime->invoke(method, payload);
    m_streamCalls.insert(id, [this, done](const QJsonValue &result, const QString &error) {
      const QJsonObject obj = result.toObject();
      const QJsonObject failure = obj.value(QStringLiteral("error")).toObject();
      if (!error.isEmpty() || failure.isEmpty()) {
        if (error.isEmpty())
          cacheClientId(obj.value(QStringLiteral("clientId")).toString());
        done(error.isEmpty() ? result : QJsonValue(), error);
        return;
      }
      done({}, failure.value(QStringLiteral("message")).toString());
    });
  });
}

void SoundCloud::search(const QString &query, const QString &filter, PageReply done) {
  if (!connected()) {
    done({}, tr("Connect SoundCloud in Settings to search it."));
    return;
  }
  call(QStringLiteral("catalog.search"),
       {{QStringLiteral("query"), query}, {QStringLiteral("filter"), filter}},
       [done](const QJsonValue &result, const QString &error) { done(result.toObject(), error); });
}

void SoundCloud::detail(const QString &browseId, PageReply done) {
  const QString type = browseId.section(QLatin1Char('.'), 1, 1);
  const QString method = type == QStringLiteral("artists")     ? QStringLiteral("catalog.artist")
                         : type == QStringLiteral("albums")    ? QStringLiteral("catalog.album")
                         : type == QStringLiteral("playlists") ? QStringLiteral("catalog.playlist")
                                                               : QString();
  if (method.isEmpty()) {
    done({}, tr("SoundCloud cannot open this."));
    return;
  }
  call(method, {{QStringLiteral("browseId"), browseId}},
       [done](const QJsonValue &page, const QString &error) { done(page.toObject(), error); });
}

void SoundCloud::stream(const QJsonObject &track, PageReply done) {
  callStream(QStringLiteral("playback.stream"), {{QStringLiteral("track"), track}},
             [done](const QJsonValue &result, const QString &error) { done(result.toObject(), error); });
}

void SoundCloud::upNext(const QString &seed, PageReply done) {
  call(QStringLiteral("catalog.upNext"), {{QStringLiteral("seed"), seed}},
       [done](const QJsonValue &result, const QString &error) { done(result.toObject(), error); });
}

void SoundCloud::libraryAction(const QString &method, const QJsonObject &payload, PageReply done) {
  if (!connected()) {
    done({}, tr("Connect SoundCloud in Settings first."));
    return;
  }
  call(method, payload,
       [done](const QJsonValue &result, const QString &error) { done(result.toObject(), error); });
}

void SoundCloud::loadLibrary() {
  if (!connected() || m_libraryLoading || m_libraryLoaded)
    return;
  refreshLibrary();
}

void SoundCloud::refreshLibrary() {
  if (!connected())
    return;
  const quint64 gen = ++m_libraryGeneration;
  m_libraryLoading = true;
  m_libraryError.clear();
  emit libraryChanged();
  call(QStringLiteral("library"), {}, [this, gen](const QJsonValue &result, const QString &error) {
    if (gen != m_libraryGeneration)
      return;
    m_libraryLoading = false;
    if (!error.isEmpty()) {
      m_libraryError = error;
      emit libraryChanged();
      return;
    }
    const QJsonObject obj = result.toObject();
    m_librarySections = obj.value(QStringLiteral("sections")).toArray().toVariantList();
    m_libraryLoaded = true;
    const QString name = obj.value(QStringLiteral("user")).toObject().value(QStringLiteral("username")).toString().trimmed();
    if (!name.isEmpty() && name != m_username) {
      m_username = name;
      persistSession();
      emit changed();
    }
    for (const QVariant &secVar : m_librarySections) {
      const QVariantMap sec = secVar.toMap();
      if (sec.value(QStringLiteral("key")).toString() == QStringLiteral("playlists")) {
        m_playlists = sec.value(QStringLiteral("items")).toList();
        emit playlistsChanged();
        break;
      }
    }
    emit libraryChanged();
  });
}

void SoundCloud::refreshPlaylists() {
  if (!connected())
    return;
  call(QStringLiteral("library.playlists"), {}, [this](const QJsonValue &result, const QString &error) {
    if (!error.isEmpty())
      return;
    m_playlists = result.toObject().value(QStringLiteral("items")).toArray().toVariantList();
    emit playlistsChanged();
  });
}
