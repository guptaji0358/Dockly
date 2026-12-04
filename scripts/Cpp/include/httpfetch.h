#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

#include <functional>

// A plain HTTP(S) GET through Windows' own client (WinHTTP), with certificate checking on.
// Dockly does not use QNetworkAccessManager for HTTPS: the first handshake of a process in Qt's
// Schannel backend held every request for about 42 s while Windows probed for connectivity.
struct HttpResult {
    int status = 0;         // HTTP status; 0 = no answer (offline, refused, timed out)
    bool truncated = false; // body cut off at the size cap or the deadline
    QByteArray body;
    QUrl url;               // address after redirects
    unsigned long error = 0; // Windows error code when there was no answer

    bool ok() const { return status >= 200 && status < 300; }
};

// Runs the request on a worker thread and calls done on context's thread; done is dropped when
// context is destroyed first. An HTTP application proxy (QNetworkProxy) is honoured, otherwise
// Windows' proxy settings apply. Redirects never go from https to http.
void httpGet(const QUrl &url, const QString &userAgent, QObject *context,
             std::function<void(const HttpResult &)> done, const QByteArray &accept = {});
