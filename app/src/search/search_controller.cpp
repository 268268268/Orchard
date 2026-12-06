/*
 * Copyright (C) 2026 SFG545
 *
 * This file is part of Orchard.
 *
 * Orchard is free software: you can redistribute it and/or modify it under the
 * terms of the GNU Affero General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option) any
 * later version.
 *
 * Orchard is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR
 * A PARTICULAR PURPOSE. See the GNU Affero General Public License for more
 * details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with Orchard. If not, see <https://www.gnu.org/licenses/>.
 */

#include "search_controller.h"

#include "auth/auth_manager.h"
#include "integrations/apple_music.h"
#include "integrations/catalog_source.h"
#include "integrations/soundcloud.h"
#include "offline/offline_library.h"
#include "providers/youtube/catalog/youtube_catalog.h"

#include <QJsonArray>
#include <QPointer>
#include <QStringList>

SearchController::SearchController(YouTubeCatalog *catalog, AuthManager *auth,
                                   QObject *parent)
    : QObject(parent), m_catalog(catalog), m_auth(auth) {
  Q_ASSERT(m_catalog);
  Q_ASSERT(m_auth);

  connect(m_catalog, &YouTubeCatalog::searchReady, this,
          &SearchController::receiveSearch);
  connect(m_catalog, &YouTubeCatalog::requestFailed, this,
          &SearchController::receiveFailure);
  connect(m_auth, &AuthManager::sessionChanged, this, &SearchController::clear);
}

QString SearchController::normalizedFilter(const QString &filter) {
  const QString candidate = filter.trimmed().toLower();
  return QStringList{QStringLiteral("all"), QStringLiteral("songs"),
                     QStringLiteral("videos"), QStringLiteral("albums"),
                     QStringLiteral("artists"), QStringLiteral("playlists")}
      .contains(candidate)
      ? candidate
      : QStringLiteral("all");
}

bool SearchController::soundcloudActive() const {
  return m_soundcloud && m_soundcloud->connected() && !(m_offline && m_offline->offline());
}

void SearchController::search(const QString &query, const QString &filter) {
  m_requestId = 0;
  ++m_soundcloudRequestId;
  m_query = query.simplified();
  m_filter = normalizedFilter(filter);
  m_sections.clear();
  m_soundcloudSections.clear();
  m_errorMessage.clear();
  m_soundcloudError.clear();
  m_loading = false;
  m_soundcloudLoading = false;

  if (m_query.isEmpty()) {
    emit stateChanged();
    return;
  }
  if (m_offline && m_offline->offline()) {
    m_sections = m_offline->search(m_query, m_filter);
    emit stateChanged();
    return;
  }

  // Launch SoundCloud search in parallel whenever connected (except videos-only filter).
  if (soundcloudActive() && m_filter != QStringLiteral("videos")) {
    const quint64 scId = m_soundcloudRequestId;
    m_soundcloudLoading = true;
    m_soundcloud->search(m_query, m_filter,
                         [self = QPointer(this), scId](const QJsonObject &result, const QString &error) {
      if (!self || self->m_soundcloudRequestId != scId)
        return;
      self->m_soundcloudLoading = false;
      if (!error.isEmpty()) {
        self->m_soundcloudError = error;
      } else {
        self->m_soundcloudError.clear();
        self->m_soundcloudSections = result.value(QStringLiteral("sections")).toArray().toVariantList();
      }
      emit self->stateChanged();
    });
  }

  if (m_source && m_source->apple()) {
    // The high bit keeps these ids apart from YouTubeCatalog's request counter.
    const quint64 id = (quint64{1} << 63) | ++m_appleRequests;
    m_requestId = id;
    m_loading = true;
    m_appleMusic->search(m_query, m_filter, [this, id](const QJsonObject &result, const QString &error) {
      if (!error.isEmpty())
        receiveFailure(id, error);
      else
        receiveSearch(id, result);
    });
    emit stateChanged();
    return;
  }
  if (!m_auth->isSignedIn()) {
    if (!m_soundcloudLoading)
      m_errorMessage = tr("Sign in to search YouTube Music.");
    emit stateChanged();
    return;
  }

  // Search has left the pantry; invalidate every older result before it can
  // wander back into the UI.
  m_loading = true;
  m_requestId = m_catalog->fetchSearch(m_query, m_filter,
                                       m_auth->sessionObject());
  emit stateChanged();
}

void SearchController::setAppleMusic(AppleMusic *appleMusic, CatalogSource *source) {
  m_appleMusic = appleMusic;
  m_source = source;
  connect(source, &CatalogSource::changed, this, &SearchController::retry);
}

void SearchController::setSoundCloud(SoundCloud *soundcloud) {
  m_soundcloud = soundcloud;
  if (m_soundcloud) {
    connect(m_soundcloud, &SoundCloud::changed, this, [this] {
      if (!m_query.isEmpty())
        retry();
      else
        emit stateChanged();
    });
  }
}

void SearchController::retry() {
  if (!m_query.isEmpty())
    search(m_query, m_filter);
}

void SearchController::clear() {
  m_requestId = 0;
  ++m_soundcloudRequestId;
  m_sections.clear();
  m_soundcloudSections.clear();
  m_errorMessage.clear();
  m_soundcloudError.clear();
  m_query.clear();
  m_filter = QStringLiteral("all");
  m_loading = false;
  m_soundcloudLoading = false;
  emit stateChanged();
}

void SearchController::receiveSearch(quint64 requestId,
                                     const QJsonObject &search) {
  if (requestId != m_requestId)
    return;

  m_requestId = 0;
  m_loading = false;
  m_errorMessage.clear();
  m_sections = search.value(QStringLiteral("sections")).toArray().toVariantList();
  emit stateChanged();
}

void SearchController::receiveFailure(quint64 requestId,
                                      const QString &message) {
  if (requestId != m_requestId)
    return;

  m_requestId = 0;
  m_loading = false;
  m_errorMessage = message;
  emit stateChanged();
}
