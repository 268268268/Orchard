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

#include "soundcloud_helper.h"
#include "auth_session_channel.h"

#include <QCoreApplication>
#include <QJsonObject>

#ifdef ORCHARD_WEBKIT_AUTH
#include "webkit_profile.h"
#include "webkit_view.h"

#include <QNetworkCookie>
#include <utility>
#endif

int runSoundCloudLogin(const QString &socketName) {
#ifdef ORCHARD_WEBKIT_AUTH
  WebKitProfile *profile = WebKitProfile::named();
  WebKitView view;
  QObject::connect(&view, &WebKitView::closeRequested, qApp, &QCoreApplication::quit);

  bool sent = false;
  bool reading = false;
  bool stale = false;
  std::function<void()> check = [&] {
    if (sent)
      return;
    if (reading) {
      stale = true;
      return;
    }
    reading = true;
    profile->cookies(QUrl(QStringLiteral("https://soundcloud.com/")), [&](const QList<QNetworkCookie> &cookies) {
      reading = false;
      for (const auto &cookie : cookies) {
        if (sent || cookie.name() != "oauth_token" || cookie.value().isEmpty())
          continue;
        sent = true;
        view.hide();
        const QString token = QString::fromLatin1(cookie.value());
        profile->forget({QStringLiteral("soundcloud.com")}, [socketName, token] {
          auto *client = new AuthSessionClient(qApp);
          QObject::connect(client, &AuthSessionClient::finished, qApp,
                           [](bool accepted) { QCoreApplication::exit(accepted ? 0 : 1); });
          client->send(socketName, {{QStringLiteral("oauthToken"), token}});
        });
        return;
      }
      if (std::exchange(stale, false))
        check();
    });
  };
  QObject::connect(profile, &WebKitProfile::cookiesChanged, qApp, [&check] { check(); });
  view.setUrl(QUrl(QStringLiteral("https://soundcloud.com/signin")));
  view.show(QObject::tr("Log in to SoundCloud"), QSize(620, 780), false);
  check();
  return QCoreApplication::exec();
#else
  Q_UNUSED(socketName);
  return 2;
#endif
}
