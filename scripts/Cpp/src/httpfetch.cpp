#include "httpfetch.h"

#include <QElapsedTimer>
#include <QNetworkProxy>
#include <QThreadPool>
#include <QtConcurrent>

#include <windows.h>
#include <winhttp.h>

namespace {
constexpr int kStepTimeoutMs = 15000;       // resolve, connect, send, receive
constexpr qint64 kDeadlineMs = 30000;       // whole download
constexpr qsizetype kMaxBytes = 4 * 1024 * 1024; // far larger than any page head or icon
constexpr int kWorkers = 6;

struct Handle {
    HINTERNET h = nullptr;
    ~Handle()
    {
        if (h)
            WinHttpCloseHandle(h);
    }
    operator HINTERNET() const { return h; }
};

const wchar_t *wide(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }

HttpResult fetch(const QUrl &url, const QString &userAgent, const QString &proxy, const QByteArray &accept)
{
    HttpResult out;
    out.url = url;
    const bool secure = url.scheme() == QLatin1String("https");
    if (!url.isValid() || (!secure && url.scheme() != QLatin1String("http")))
        return out;
    QElapsedTimer clock;
    clock.start();

    const Handle session{WinHttpOpen(wide(userAgent),
                                     proxy.isEmpty() ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
                                                     : WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                                     proxy.isEmpty() ? WINHTTP_NO_PROXY_NAME : wide(proxy),
                                     WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session.h)
        return out;
    WinHttpSetTimeouts(session, kStepTimeoutMs, kStepTimeoutMs, kStepTimeoutMs, kStepTimeoutMs);
    const QString host = url.host(QUrl::FullyEncoded);
    const Handle connection{WinHttpConnect(session, wide(host), INTERNET_PORT(url.port(secure ? 443 : 80)), 0)};
    if (!connection.h)
        return out;
    QString path = url.path(QUrl::FullyEncoded);
    if (path.isEmpty())
        path = QStringLiteral("/");
    if (url.hasQuery())
        path += QLatin1Char('?') + url.query(QUrl::FullyEncoded);
    const Handle request{WinHttpOpenRequest(connection, L"GET", wide(path), nullptr, WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0)};
    if (!request.h)
        return out;
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress));
    if (!accept.isEmpty()) {
        const QString header = QStringLiteral("Accept: ") + QString::fromLatin1(accept);
        WinHttpAddRequestHeaders(request, wide(header), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
    }
    if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
        || !WinHttpReceiveResponse(request, nullptr)) {
        out.error = GetLastError();
        return out;
    }

    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return out;
    out.status = int(status);

    wchar_t address[4096];
    DWORD bytes = sizeof(address);
    if (WinHttpQueryOption(request, WINHTTP_OPTION_URL, address, &bytes))
        out.url = QUrl(QString::fromWCharArray(address));

    char chunk[16 * 1024];
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request, chunk, sizeof(chunk), &got)) {
            out.truncated = true;
            break;
        }
        if (got == 0)
            break;
        out.body.append(chunk, qsizetype(got));
        if (out.body.size() >= kMaxBytes || clock.elapsed() > kDeadlineMs) {
            out.truncated = true;
            break;
        }
    }
    return out;
}

// Never destroyed: quitting Dockly must not wait for a slow website.
QThreadPool *workers()
{
    static QThreadPool *pool = [] {
        auto *p = new QThreadPool;
        p->setMaxThreadCount(kWorkers);
        return p;
    }();
    return pool;
}
} // namespace

void httpGet(const QUrl &url, const QString &userAgent, QObject *context,
             std::function<void(const HttpResult &)> done, const QByteArray &accept)
{
    const QNetworkProxy set = QNetworkProxy::applicationProxy();
    const QString proxy = set.type() == QNetworkProxy::HttpProxy
        ? QStringLiteral("%1:%2").arg(set.hostName()).arg(set.port()) : QString();
    QtConcurrent::run(workers(), fetch, url, userAgent, proxy, accept)
        .then(context, [done = std::move(done)](const HttpResult &r) { done(r); });
}
