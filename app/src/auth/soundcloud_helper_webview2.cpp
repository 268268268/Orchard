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
#include "webview2_item.h"
#include "webview2_view.h"

#include <QCoreApplication>
#include <QJsonObject>
#include <QNetworkCookie>
#include <QQuickItem>
#include <QQuickView>
#include <QTimer>
#include <memory>

namespace {

const QList<QUrl> &soundcloudOrigins() {
  static const QList<QUrl> origins{
      QUrl(QStringLiteral("https://soundcloud.com/")),
      QUrl(QStringLiteral("https://secure.soundcloud.com/")),
      QUrl(QStringLiteral("https://api-v2.soundcloud.com/"))};
  return origins;
}

void forgetSoundCloud(WebView2View *view, std::function<void()> done) {
  auto remaining = std::make_shared<int>(soundcloudOrigins().size());
  for (const QUrl &origin : soundcloudOrigins())
    view->deleteCookies(origin, [remaining, done] {
      if (--*remaining == 0)
        done();
    });
}

} // namespace

int runSoundCloudLogin(const QString &socketName) {
  QQuickView view;
  view.setResizeMode(QQuickView::SizeRootObjectToView);
  view.resize(620, 780);
  view.setTitle(QObject::tr("Log in to SoundCloud"));
  view.setSource(QUrl(QStringLiteral("qrc:/auth/SoundCloudLoginView.qml")));
  if (view.status() == QQuickView::Error || !view.rootObject())
    return 1;
  QObject::connect(view.rootObject(), SIGNAL(closeRequested()), qApp, SLOT(quit()));
  auto *item = view.rootObject()->findChild<WebView2Item *>();
  if (!item)
    return 1;

  bool sent = false;
  bool reading = false;
  QTimer poll;
  poll.setInterval(500);
  QObject::connect(&poll, &QTimer::timeout, qApp, [item, &sent, &reading, &poll, &view, socketName] {
    WebView2View *web = item->webView();
    if (sent || reading || !web || !web->isReady())
      return;
    reading = true;
    web->cookies(QUrl(QStringLiteral("https://soundcloud.com/")),
                 [web, &sent, &reading, &poll, &view, socketName](const QList<QNetworkCookie> &cookies) {
      reading = false;
      for (const auto &cookie : cookies) {
        if (sent || cookie.name() != "oauth_token" || cookie.value().isEmpty())
          continue;
        sent = true;
        poll.stop();
        view.hide();
        const QString token = QString::fromLatin1(cookie.value());
        forgetSoundCloud(web, [socketName, token] {
          sendSessionAndQuit(socketName, {{QStringLiteral("oauthToken"), token}});
        });
      }
    });
  });
  poll.start();
  view.show();
  return QCoreApplication::exec();
}
