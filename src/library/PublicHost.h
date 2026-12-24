#pragma once

#include <QHostAddress>
#include <QHostInfo>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

#include <algorithm>
#include <functional>

// Requests nobody clicked on (IPTV stream checks, channel logos) go only to public hosts: iptv-org's list is
// community data, and a bad entry must not make every viewer's app call their router, printer or localhost.
// shortcut: the name is resolved here and again by Qt when it connects, so a host that answers differently the second
// time (DNS rebinding) still gets through; pin the address if that ever matters
namespace PublicHost {

inline bool address(const QHostAddress &a)
{
    return !a.isNull() && a.isGlobal() && !a.isPrivateUse() && !a.isBroadcast() && !a.isMulticast()
        && !a.isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10) // carrier-grade NAT: someone's local network too
        && !a.isInSubnet(QHostAddress(QStringLiteral("0.0.0.0")), 8);
}

// By the name alone: no local names, and an address written out must be public.
inline bool name(const QString &host)
{
    const QString h = host.toLower();
    if (const QHostAddress literal(h); !literal.isNull())
        return address(literal);
    return h.contains(QLatin1Char('.')) && !h.endsWith(QLatin1String(".local")) && !h.endsWith(QLatin1String(".localhost"))
        && !h.endsWith(QLatin1String(".internal")) && !h.endsWith(QLatin1String(".lan")) && !h.endsWith(QLatin1String(".home.arpa"));
}

// done(true) once the URL's host is known to be public, done(false) otherwise; context ends the wait if it goes.
inline void check(const QUrl &url, QObject *context, std::function<void(bool)> done)
{
    const QString host = url.host();
    if (!name(host))
        return done(false);
    if (!QHostAddress(host).isNull())
        return done(true); // a public address written out: nothing to look up
    QHostInfo::lookupHost(host, context, [done](const QHostInfo &info) {
        const QList<QHostAddress> all = info.addresses();
        done(!all.isEmpty() && std::all_of(all.cbegin(), all.cend(), address));
    });
}

// For such a request: a redirect is followed only to another public name (checked by name: see the shortcut above).
inline void guardRedirects(QNetworkRequest &request)
{
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
}
inline void guardRedirects(QNetworkReply *reply)
{
    QObject::connect(reply, &QNetworkReply::redirected, reply, [reply](const QUrl &to) {
        if ((to.scheme() == QLatin1String("https") || to.scheme() == QLatin1String("http")) && name(to.host()))
            emit reply->redirectAllowed();
        else
            reply->abort();
    });
}

} // namespace PublicHost
