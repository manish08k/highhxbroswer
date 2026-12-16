#include <functional>
#include <utility>
#include <QMap>
#include <QByteArray>
#include <QStringList>
#include <algorithm>
#include "NovaSearch.h"
#include "../storage/SettingsManager.h"

#include <QWebEngineUrlScheme>
#include <QWebEngineUrlRequestJob>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QUrlQuery>
#include <QRegularExpression>
#include <QTextDocumentFragment>
#include <QPointer>
#include <QBuffer>
#include <QSet>
#include <QTimer>
#include <memory>

namespace Nova {

static QString plainText(QString text) {
    return QTextDocumentFragment::fromHtml(text)
        .toPlainText().simplified();
}

void NovaSearch::registerScheme() {
    QWebEngineUrlScheme scheme("nova");

    scheme.setSyntax(
        QWebEngineUrlScheme::Syntax::Host);

    scheme.setFlags(
        QWebEngineUrlScheme::SecureScheme);

    QWebEngineUrlScheme::registerScheme(scheme);
}

NovaSearch::NovaSearch(
    const QString& path,
    QObject* parent)
    : QWebEngineUrlSchemeHandler(parent) {

    Q_UNUSED(path);
}

void NovaSearch::respond(
    QWebEngineUrlRequestJob* job,
    const QString& html) {

    auto* buffer = new QBuffer(job);
    buffer->setData(html.toUtf8());
    buffer->open(QIODevice::ReadOnly);
    job->reply("text/html", buffer);
}

QList<NovaSearch::Result> NovaSearch::parseResults(
    const QString& html,
    const QString& provider) const {

    QList<Result> results;
    QSet<QString> seen;

    const auto flags =
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption;


    QString pattern;

    if (provider == "DuckDuckGo") {
        pattern = R"RX(<a\b([^>]*\bclass\s*=\s*["'][^"']*\bresult__a\b[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else if (provider == "Bing") {
        pattern = R"RX(<h2\b[^>]*>\s*<a\b([^>]*)>(.*?)</a>)RX";
    } else if (provider == "Google") {
        pattern = R"RX(<a\b([^>]*)>\s*(?:<div\b[^>]*>)*\s*<h3\b[^>]*>(.*?)</h3>)RX";
    } else if (provider == "Brave Search") {
        pattern = R"RX(<a\b([^>]*class=["'][^"']*(?:result-header|heading-serpresult)[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else if (provider == "Yahoo") {
        pattern = R"RX(<h3\b[^>]*>\s*<a\b([^>]*)>(.*?)</a>)RX";
    } else if (provider == "Startpage") {
        pattern = R"RX(<a\b([^>]*class=["'][^"']*(?:result-title|w-gl__result-title)[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else if (provider == "Mojeek") {
        pattern = R"RX(<a\b([^>]*class=["'][^"']*ob[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else if (provider == "Qwant") {
        pattern = R"RX(<a\b([^>]*class=["'][^"']*(?:result-title|web-result)[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else if (provider == "Ecosia") {
        pattern = R"RX(<a\b([^>]*class=["'][^"']*(?:result-title|result__link)[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else if (provider == "Yandex") {
        pattern = R"RX(<a\b([^>]*class=["'][^"']*OrganicTitle-Link[^"']*["'][^>]*)>(.*?)</a>)RX";
    } else {
        return results;
    }

    QRegularExpression regex(pattern, flags);

    QRegularExpression hrefRegex(
        R"RX(\bhref\s*=\s*["']([^"']+)["'])RX",
        flags);

    auto matches = regex.globalMatch(html);

    while (matches.hasNext() && results.size() < 100) {
        const auto match = matches.next();

        const auto hrefMatch =
            hrefRegex.match(match.captured(1));

        if (!hrefMatch.hasMatch())
            continue;

        QString href = plainText(hrefMatch.captured(1));

        if (href.startsWith("//"))
            href.prepend("https:");

        QUrl url(href);

        if (url.isRelative() && provider == "Google")
            url = QUrl("https://www.google.com/").resolved(url);

        if (url.isRelative() && provider == "Bing")
            url = QUrl("https://www.bing.com/").resolved(url);


        if (url.isRelative() &&
            provider == "DuckDuckGo") {

            url = QUrl("https://duckduckgo.com/")
                .resolved(url);
        }

        if (provider == "DuckDuckGo" &&
            (url.host() == "duckduckgo.com" ||
             url.host() == "www.duckduckgo.com")) {

            const QString destination =
                QUrlQuery(url).queryItemValue(
                    "uddg", QUrl::FullyDecoded);

            if (!destination.isEmpty())
                url = QUrl(destination);
        }

        if (!url.isValid() ||
            url.host().isEmpty() ||
            !url.userInfo().isEmpty() ||
            (url.scheme() != "https" &&
             url.scheme() != "http"))
            continue;


        if (provider == "Google" &&
            (url.isRelative() ||
             url.host() == "www.google.com") &&
            url.path() == "/url") {

            QUrlQuery redirect(url);

            QString destination = redirect.queryItemValue(
                "q", QUrl::FullyDecoded);

            if (destination.isEmpty())
                destination = redirect.queryItemValue(
                    "url", QUrl::FullyDecoded);

            if (!destination.isEmpty())
                url = QUrl(destination);
        }

        if (provider == "Yahoo" &&
            url.host().endsWith("search.yahoo.com")) {

            QRegularExpression redirectPattern(
                R"RX(/RU=([^/]+))RX");

            auto redirectMatch =
                redirectPattern.match(href);

            if (redirectMatch.hasMatch())
                url = QUrl(QUrl::fromPercentEncoding(
                    redirectMatch.captured(1).toUtf8()));
        }

        // Skip unresolved provider tracking links.
        if (url.host() == "www.bing.com" &&
            url.path().startsWith("/ck/")) {

            QString encoded = QUrlQuery(url)
                .queryItemValue("u", QUrl::FullyDecoded);

            if (!encoded.startsWith("a1"))
                continue;

            QByteArray decoded = QByteArray::fromBase64(
                encoded.mid(2).toUtf8(),
                QByteArray::Base64UrlEncoding);

            url = QUrl(QString::fromUtf8(decoded));

            if (!url.isValid() ||
                url.host().isEmpty() ||
                !url.userInfo().isEmpty() ||
                (url.scheme() != "https" &&
                 url.scheme() != "http"))
                continue;
        }

        if (url.host() == "duckduckgo.com" ||
            url.host() == "www.duckduckgo.com")
            continue;


        static const QSet<QString> providerHosts = {
            "www.google.com",
            "www.bing.com",
            "search.brave.com",
            "search.yahoo.com",
            "r.search.yahoo.com",
            "www.startpage.com",
            "www.mojeek.com",
            "www.qwant.com",
            "www.ecosia.org",
            "yandex.com"
        };

        if (providerHosts.contains(url.host()) &&
            (url.path().contains("/search") ||
             url.path().contains("/url") ||
             url.path().contains("/ck/")))
            continue;

        if (!url.isValid() ||
            url.host().isEmpty() ||
            !url.userInfo().isEmpty() ||
            (url.scheme() != "https" &&
             url.scheme() != "http"))
            continue;

        url.setFragment(QString());

        const QString key = url.toString();

        if (seen.contains(key))
            continue;

        QString title =
            plainText(match.captured(2)).left(300);

        if (title.isEmpty())
            continue;

        QString description;

        int snippetLength = 3500;

        const auto nextResult = regex.match(
            html, match.capturedEnd());

        if (nextResult.hasMatch()) {
            snippetLength = qMin(
                snippetLength,
                int(nextResult.capturedStart()
                    - match.capturedEnd()));
        }

        const QString nearby = html.mid(
            match.capturedEnd(), snippetLength);

        QRegularExpression snippetRegex(
            provider == "DuckDuckGo"
            ? R"RX(<(?:a|div|span)\b[^>]*class=["'][^"']*result__snippet[^"']*["'][^>]*>(.*?)</(?:a|div|span)>)RX"
            : R"RX(<p\b[^>]*>(.*?)</p>)RX",
            flags);

        const auto snippet =
            snippetRegex.match(nearby);

        if (snippet.hasMatch() &&
            (provider == "DuckDuckGo" ||
             provider == "Bing"))
            description =
                plainText(snippet.captured(1)).left(500);

        seen.insert(key);

        results.append({
            title, url, description, provider
        });
    }

    return results;
}


QString NovaSearch::render(
    const QString& query,
    const QList<Result>& results,
    const QString& status) const {

    QString html = QString::fromUtf8(R"HTML(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy"
content="default-src 'none'; style-src 'unsafe-inline';
script-src 'unsafe-inline'; form-action nova:">
<title>Nova Search</title>
<style>
:root {
    color-scheme: light;
    --bg:#ffffff;
    --surface:#f6f7f9;
    --text:#20232a;
    --muted:#69717e;
    --border:#e4e7ec;
    --accent:#2856c5;
    --hover:#eef2ff;
}
html[data-theme="dark"] {
    color-scheme:dark;
    --bg:#101217;
    --surface:#1a1e26;
    --text:#eef1f7;
    --muted:#9ca5b5;
    --border:#303641;
    --accent:#a6baff;
    --hover:#222a3b;
}
*{box-sizing:border-box}
body{
    margin:0;
    background:var(--bg);
    color:var(--text);
    font:14px -apple-system,BlinkMacSystemFont,
         system-ui,sans-serif;
}
button,input,select{font:inherit}
button,a,select{cursor:pointer}
a{color:var(--accent);text-decoration:none}
a:hover{text-decoration:underline}
button{
    background:var(--surface);
    color:var(--text);
    border:1px solid var(--border);
    border-radius:9px;
    padding:9px 14px;
}
button:hover{background:var(--hover)}
header{
    position:sticky;
    top:0;
    z-index:10;
    background:var(--bg);
    border-bottom:1px solid var(--border);
}
.top{
    display:flex;
    align-items:center;
    gap:28px;
    padding:24px 5%;
}
.logo{
    color:var(--text);
    font-size:29px;
    font-weight:850;
    letter-spacing:5px;
}
.searchbox{
    display:flex;
    align-items:center;
    gap:8px;
    width:min(760px,100%);
    padding:6px;
    border:1px solid var(--border);
    border-radius:30px;
    background:var(--surface);
}
.searchbox:focus-within{
    border-color:var(--accent);
    box-shadow:0 0 0 3px #748cff20;
}
.searchbox input{
    flex:1;
    min-width:0;
    border:0;
    outline:0;
    background:transparent;
    color:var(--text);
    padding:10px 18px;
    font-size:16px;
}
.searchbox button[type="submit"]{
    background:var(--accent);
    color:var(--bg);
    border:0;
    border-radius:25px;
    font-weight:650;
    padding:12px 22px;
}
.clear{
    background:transparent;
    border:0;
    font-size:18px;
}
.nav{
    display:flex;
    align-items:center;
    gap:10px;
    padding:0 5% 12px;
    overflow-x:auto;
}
.nav button{
    white-space:nowrap;
    background:transparent;
    border-color:transparent;
    color:var(--muted);
}
.nav button.active{
    color:var(--accent);
    background:var(--hover);
    font-weight:650;
}
.layout{
    display:grid;
    grid-template-columns:minmax(0,760px) minmax(230px,320px);
    gap:55px;
    max-width:1320px;
    margin:0 auto;
    padding:25px 5% 60px;
}
.status{
    color:var(--muted);
    font-size:12px;
    margin-bottom:24px;
}
article{
    padding:0 0 25px;
    margin-bottom:20px;
    border-bottom:1px solid var(--border);
}
.site{
    display:flex;
    align-items:center;
    gap:10px;
}
.site-icon{
    width:34px;
    height:34px;
    display:grid;
    place-items:center;
    background:var(--surface);
    border:1px solid var(--border);
    border-radius:50%;
    font-size:15px;
    font-weight:700;
}
.site-name{font-size:13px;font-weight:550}
.url{
    color:var(--muted);
    font-size:11px;
    overflow-wrap:anywhere;
    margin-top:3px;
}
h2{
    margin:10px 0 6px;
    font-size:21px;
    font-weight:550;
    line-height:1.4;
}
.description{
    color:var(--text);
    opacity:.88;
    line-height:1.65;
    margin:0 0 9px;
}
.source{
    font-size:11px;
    color:var(--muted);
}
mark{
    background:transparent;
    color:inherit;
    font-weight:750;
}
.panel{
    border:1px solid var(--border);
    border-radius:18px;
    padding:20px;
    margin-bottom:18px;
}
.panel h3{margin:0 0 14px;font-size:17px}
.panel p{line-height:1.6;color:var(--muted)}
.domain-link{
    display:flex;
    justify-content:space-between;
    padding:12px 0;
    border-bottom:1px solid var(--border);
    gap:10px;
}
.domain-link:last-child{border:0}
.pagination{
    display:flex;
    justify-content:center;
    gap:7px;
    margin:30px 0;
    flex-wrap:wrap;
}
.pagination button.active{
    background:var(--accent);
    color:var(--bg);
}
.empty{
    padding:35px;
    border:1px solid var(--border);
    border-radius:15px;
    background:var(--surface);
}
details{
    color:var(--muted);
    font-size:12px;
    line-height:1.7;
}
summary{cursor:pointer}
footer{
    border-top:1px solid var(--border);
    padding:24px 5%;
    color:var(--muted);
    font-size:12px;
}
.hero{
    text-align:center;
    padding:12vh 20px;
}
.hero h1{
    font-size:80px;
    letter-spacing:15px;
    margin:0;
}
.hero p{color:var(--muted)}
[hidden]{display:none!important}
@media(max-width:850px){
    .layout{grid-template-columns:1fr;gap:20px}
    .top{gap:12px;padding:15px}
    .logo{font-size:22px;letter-spacing:2px}
    .searchbox button[type="submit"]{padding:10px}
    .hero h1{font-size:48px}
}
</style>
</head>
<body>
<header>
<div class="top">
<a class="logo" href="nova://search/">NOVA</a>
<form class="searchbox" action="nova://search/" method="get">
<input id="query" name="q" value="{{QUERY}}"
placeholder="Search the web" autocomplete="off"
aria-label="Search query" required>
<button class="clear" id="clear" type="button"
aria-label="Clear search">×</button>
<button type="submit">Search</button>
</form>
<button id="theme" type="button">Theme</button>
</div>
<nav class="nav" id="filters">
<button data-filter="all" class="active">All</button>
<button data-filter="video">Video websites</button>
<button data-filter="knowledge">Knowledge</button>
<button data-filter="code">Code</button>
<button data-filter="community">Community</button>
<button data-filter="documents">Documents</button>
</nav>
</header>
)HTML");

    html.replace("{{QUERY}}", query.toHtmlEscaped());

    if (query.isEmpty()) {
        html += R"HTML(
<section class="hero">
<h1>NOVA</h1>
<p>Your window to the world.</p>
</section>
)HTML";
    } else {
        html += "<div class='layout'><main>";
        html += "<div class='status' id='status'></div>";
        html += "<div id='results'>";

        QSet<QString> seen;
        QMap<QString, int> domains;
        QMap<QString, QString> domainUrls;

        for (const auto& result : results) {
            QString host = result.url.host().toLower();

            if (host.startsWith("www."))
                host.remove(0,4);

            if (host.isEmpty())
                continue;

            QString title = result.title.simplified();

            if (title.isEmpty())
                continue;

            QString key = result.url.toString(
                QUrl::FullyEncoded);

            if (seen.contains(key))
                continue;

            seen.insert(key);

            QString category = "web";

            if (host.contains("youtube.com") ||
                host.contains("vimeo.com") ||
                host.contains("dailymotion.com"))
                category = "video";
            else if (host.contains("wikipedia.org") ||
                     host.contains("britannica.com") ||
                     host.contains("wikimedia.org"))
                category = "knowledge";
            else if (host.contains("github.com") ||
                     host.contains("gitlab.com") ||
                     host.contains("stackoverflow.com"))
                category = "code";
            else if (host.contains("reddit.com") ||
                     host.contains("quora.com") ||
                     host.contains("facebook.com"))
                category = "community";
            else if (result.url.path().endsWith(
                         ".pdf", Qt::CaseInsensitive))
                category = "documents";

            domains[host]++;

            if (!domainUrls.contains(host))
                domainUrls[host] =
                    result.url.toString(QUrl::FullyEncoded);

            const QString safeUrl =
                result.url.toString(QUrl::FullyEncoded)
                    .toHtmlEscaped();

            html += "<article data-category='" +
                category + "' data-domain='" +
                host.toHtmlEscaped() + "'>";

            html += "<div class='site'>"
                "<div class='site-icon'>" +
                host.left(1).toUpper().toHtmlEscaped() +
                "</div><div><div class='site-name'>" +
                host.toHtmlEscaped() +
                "</div><div class='url'>" +
                result.url.toDisplayString().left(150)
                    .toHtmlEscaped() +
                "</div></div></div>";

            html += "<h2><a href=\"" + safeUrl + "\">" +
                title.toHtmlEscaped() + "</a></h2>";

            if (!result.description.isEmpty())
                html += "<p class='description'>" +
                    result.description.toHtmlEscaped() +
                    "</p>";

            html += "<span class='source'>Source: " +
                result.source.toHtmlEscaped() +
                "</span></article>";
        }

        html += "</div><div id='empty' class='empty' hidden>"
                "No retrieved results match this filter."
                "</div><div class='pagination' "
                "id='pagination'></div></main><aside>";

        html += "<section class='panel'>"
                "<h3>Explore websites</h3>";

        QList<QString> hosts = domains.keys();

        std::sort(hosts.begin(), hosts.end(),
            [&domains](const QString& a, const QString& b) {
                if (domains.value(a) != domains.value(b))
                    return domains.value(a) > domains.value(b);
                return a < b;
            });

        int shown = 0;

        for (const QString& host : hosts) {
            if (shown++ >= 8)
                break;

            html += "<a class='domain-link' href=\"" +
                domainUrls.value(host).toHtmlEscaped() +
                "\"><span>" + host.toHtmlEscaped() +
                "</span><span>" +
                QString::number(domains.value(host)) +
                "</span></a>";
        }

        if (hosts.isEmpty())
            html += "<p>No websites retrieved.</p>";

        html += "</section><section class='panel'>"
                "<h3>Search information</h3>"
                "<p>Results collected and displayed "
                "by Nova Search.</p>"
                "<details><summary>Provider diagnostics</summary><p>" +
                status.toHtmlEscaped() +
                "</p></details></section></aside></div>";
    }

    html += R"HTML(
<footer>Nova Browser · Nova Search</footer>
<script>
(function(){
    const query = document.getElementById('query');
    const articles = Array.from(
        document.querySelectorAll('article')
    );
    const status = document.getElementById('status');
    const pagination = document.getElementById('pagination');
    const empty = document.getElementById('empty');
    const filters = document.getElementById('filters');

    let filter = 'all';
    let page = 1;
    const pageSize = 10;

    document.getElementById('clear').onclick = function(){
        query.value = '';
        query.focus();
    };

    const dark = window.matchMedia(
        '(prefers-color-scheme: dark)'
    ).matches;

    document.documentElement.dataset.theme =
        dark ? 'dark' : 'light';

    document.getElementById('theme').onclick = function(){
        const root = document.documentElement;
        root.dataset.theme =
            root.dataset.theme === 'dark' ? 'light' : 'dark';
    };

    function highlight(node){
        const words = query.value.trim()
            .split(/\s+/).filter(w => w.length > 1);

        if(!words.length) return;

        const escaped = words.map(
            w => w.replace(/[.*+?^${}()|[\]\\]/g,'\\$&')
        );

        const re = new RegExp(
            '(' + escaped.join('|') + ')','gi'
        );

        const parts = node.textContent.split(re);

        node.textContent = '';

        parts.forEach((part,index)=>{
            if(index % 2){
                const mark = document.createElement('mark');
                mark.textContent = part;
                node.appendChild(mark);
            }else{
                node.appendChild(
                    document.createTextNode(part)
                );
            }
        });
    }

    document.querySelectorAll('.description')
        .forEach(highlight);

    function render(){
        if(!status || !pagination || !empty) return;

        const matching = articles.filter(a =>
            filter === 'all' ||
            a.dataset.category === filter
        );

        const pages = Math.max(
            1, Math.ceil(matching.length / pageSize)
        );

        page = Math.min(page,pages);

        articles.forEach(a => a.hidden = true);

        matching.slice(
            (page-1)*pageSize,page*pageSize
        ).forEach(a => a.hidden = false);

        status.textContent =
            matching.length + ' retrieved results' +
            (pages > 1 ? ' · Page '+page+' of '+pages : '');

        empty.hidden = matching.length !== 0;
        pagination.replaceChildren();

        if(pages > 1){
            for(let i=1;i<=pages;i++){
                const b = document.createElement('button');
                b.textContent = i;
                b.classList.toggle('active',i===page);
                b.onclick = function(){
                    page=i;
                    render();
                    window.scrollTo(0,0);
                };
                pagination.appendChild(b);
            }
        }
    }

    filters.querySelectorAll('button').forEach(button=>{
        button.onclick=function(){
            filters.querySelectorAll('button')
                .forEach(b=>b.classList.remove('active'));

            button.classList.add('active');
            filter=button.dataset.filter;
            page=1;
            render();
        };
    });

    if(!query.value.trim()) filters.hidden=true;

    render();
})();
</script>
</body></html>
)HTML";

    return html;
}


// Normalize equivalent URLs across providers.
static QString canonicalKey(QUrl url) {
    url.setFragment(QString());

    QString host = url.host().toLower();

    if (host.startsWith("www."))
        host.remove(0, 4);

    QUrlQuery params(url);

    for (const auto& item : params.queryItems()) {
        const QString name = item.first.toLower();

        if (name.startsWith("utm_") ||
            name == "fbclid" ||
            name == "gclid" ||
            name == "msclkid" ||
            name == "igshid")
            params.removeAllQueryItems(item.first);
    }

    QString path = url.adjusted(
        QUrl::NormalizePathSegments |
        QUrl::StripTrailingSlash
    ).path(QUrl::FullyEncoded);

    if (path == "/")
        path.clear();

    QString key = host;

    if (url.port() != -1 &&
        url.port() != 80 &&
        url.port() != 443)
        key += ":" + QString::number(url.port());

    key += path;

    if (!params.isEmpty())
        key += "?" + params.toString(QUrl::FullyEncoded);

    return key;
}

// Edit distance, including adjacent transpositions.
static int editDistance(QString a, QString b) {
    a = a.toLower().left(128);
    b = b.toLower().left(128);

    QList<QList<int>> dp(
        a.size() + 1,
        QList<int>(b.size() + 1, 0)
    );

    for (int i = 0; i <= a.size(); ++i)
        dp[i][0] = i;

    for (int j = 0; j <= b.size(); ++j)
        dp[0][j] = j;

    for (int i = 1; i <= a.size(); ++i) {
        for (int j = 1; j <= b.size(); ++j) {
            const int cost = a[i-1] == b[j-1] ? 0 : 1;

            dp[i][j] = qMin(
                qMin(dp[i-1][j] + 1,
                     dp[i][j-1] + 1),
                dp[i-1][j-1] + cost
            );

            if (i > 1 && j > 1 &&
                a[i-1] == b[j-2] &&
                a[i-2] == b[j-1])
                dp[i][j] = qMin(
                    dp[i][j],
                    dp[i-2][j-2] + 1
                );
        }
    }

    return dp[a.size()][b.size()];
}

static QStringList searchWords(const QString& text) {
    return text.toLower().split(
        QRegularExpression(
            QStringLiteral("[^\\p{L}\\p{N}]+")
        ),
        Qt::SkipEmptyParts
    );
}

// Relevance score using title, host, description,
// token coverage and typo-tolerant matching.
static double relevance(
    const QString& query,
    const QString& title,
    const QUrl& url,
    const QString& description
) {
    const QString q = query.toLower().simplified();
    const QString t = title.toLower();
    const QString d = description.toLower();

    QString host = url.host().toLower();

    if (host.startsWith("www."))
        host.remove(0, 4);

    const QStringList terms = searchWords(q);
    const QStringList titleWords = searchWords(t);
    const QStringList hostWords = searchWords(host);

    double score = 0;
    int matched = 0;

    if (t == q)
        score += 100;

    if (t.contains(q))
        score += 55;

    if (host.contains(q))
        score += 65;

    for (const QString& term : terms) {
        bool found = false;

        if (titleWords.contains(term)) {
            score += 30;
            found = true;
        }

        if (hostWords.contains(term)) {
            score += 35;
            found = true;
        }

        if (d.contains(term)) {
            score += 8;
            found = true;
        }

        if (!found && term.size() >= 4) {
            QStringList candidates = titleWords;
            candidates.append(hostWords);

            int best = 999;

            for (const QString& candidate : candidates) {
                if (qAbs(candidate.size() -
                         term.size()) > 2)
                    continue;

                best = qMin(
                    best,
                    editDistance(term, candidate)
                );
            }

            if (best <= 1 ||
                (term.size() >= 6 && best <= 2)) {
                score += best == 1 ? 22 : 12;
                found = true;
            }
        }

        if (found)
            ++matched;
    }

    if (!terms.isEmpty())
        score += 50.0 * matched / terms.size();

    if (matched == 0)
        score -= 80;

    if (terms.size() == 1 &&
        !hostWords.isEmpty() &&
        terms.first().size() >= 4) {

        const int distance = editDistance(
            terms.first(),
            hostWords.first()
        );

        if (distance <= 1)
            score += 75;
    }

    if (url.path().isEmpty() ||
        url.path() == "/")
        score += 12;

    if (!description.isEmpty())
        score += 3;

    return score;
}

// Extract DuckDuckGo's actual next-page form.
static QByteArray nextDuckDuckGoPage(
    const QString& html
) {
    const auto flags =
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption;

    QRegularExpression formRegex(
        R"RX(<form\b[^>]*>(.*?)</form>)RX",
        flags
    );

    QRegularExpression inputRegex(
        R"RX(<input\b[^>]*>)RX",
        flags
    );

    auto attribute = [&flags](
        const QString& tag,
        const QString& name
    ) {
        QRegularExpression rx(
            QStringLiteral("\\b") + name +
            R"RX(\s*=\s*["']([^"']*)["'])RX",
            flags
        );

        return rx.match(tag).captured(1);
    };

    auto forms = formRegex.globalMatch(html);

    while (forms.hasNext()) {
        const QString form =
            forms.next().captured(1);

        bool next = false;
        QUrlQuery params;

        auto inputs = inputRegex.globalMatch(form);

        while (inputs.hasNext()) {
            const QString tag =
                inputs.next().captured(0);

            const QString name =
                attribute(tag, "name");

            const QString type =
                attribute(tag, "type").toLower();

            const QString value =
                plainText(attribute(tag, "value"));

            if (type == "submit" &&
                value.contains(
                    "next", Qt::CaseInsensitive))
                next = true;

            if (type == "hidden" &&
                !name.isEmpty())
                params.addQueryItem(name, value);
        }

        if (next && params.hasQueryItem("s")) {
            return params.toString(
                QUrl::FullyEncoded
            ).toUtf8().replace("+", "%2B");
        }
    }

    return {};
}

void NovaSearch::requestStarted(
    QWebEngineUrlRequestJob* job
) {
    if (job->requestUrl().host() != "search") {
        job->fail(
            QWebEngineUrlRequestJob::UrlNotFound
        );
        return;
    }

    const QUrlQuery incoming(job->requestUrl());

    const QString query =
        incoming.queryItemValue(
            "q", QUrl::FullyDecoded
        ).trimmed().left(1000);

    if (query.isEmpty()) {
        respond(job, render({}, {}, {}));
        return;
    }

    // Start with three remote pages.
    // Users can explicitly request deeper retrieval.
    bool validDepth = false;

    int depth = incoming.queryItemValue("depth")
        .toInt(&validDepth);

    depth = validDepth ? qBound(1, depth, 10) : 3;

    struct Provider {
        QString name;
        QString endpoint;
        QString parameter;
        QString offsetParameter;
        int step;
    };

    const QList<Provider> providers = {
        {"DuckDuckGo",
         "https://html.duckduckgo.com/html/",
         "q", "", 0},

        {"Bing",
         "https://www.bing.com/search",
         "q", "first", 10},

        {"Google",
         "https://www.google.com/search",
         "q", "", 0},

        {"Brave Search",
         "https://search.brave.com/search",
         "q", "", 0},

        {"Yahoo",
         "https://search.yahoo.com/search",
         "p", "", 0},

        {"Startpage",
         "https://www.startpage.com/sp/search",
         "query", "", 0},

        {"Mojeek",
         "https://www.mojeek.com/search",
         "q", "", 0},

        {"Qwant",
         "https://www.qwant.com/",
         "q", "", 0},

        {"Ecosia",
         "https://www.ecosia.org/search",
         "q", "", 0},

        {"Yandex",
         "https://yandex.com/search/",
         "text", "", 0}
    };

    struct SearchState {
        QList<Result> results;
        QMap<QString, int> counts;
        QStringList diagnostics;
        int pending = 0;
        int requests = 0;
        bool hasMore = false;
    };

    auto state = std::make_shared<SearchState>();

    state->pending = providers.size();

    QPointer<QWebEngineUrlRequestJob> safeJob(job);

    auto finish = [
        this, safeJob, state, query, depth
    ]() {
        if (--state->pending != 0 || !safeJob)
            return;

        QMap<QString, Result> unique;
        QMap<QString, QSet<QString>> votes;

        for (const Result& result : state->results) {
            const QString key =
                canonicalKey(result.url);

            votes[key].insert(result.source);

            if (!unique.contains(key) ||
                relevance(
                    query, result.title,
                    result.url, result.description
                ) >
                relevance(
                    query, unique[key].title,
                    unique[key].url,
                    unique[key].description
                )) {
                unique[key] = result;
            }
        }

        struct Ranked {
            Result result;
            double score;
            QString key;
        };

        QList<Ranked> ranked;

        for (auto it = unique.cbegin();
             it != unique.cend(); ++it) {

            const Result& result = it.value();

            double score = relevance(
                query,
                result.title,
                result.url,
                result.description
            );

            score += 8.0 *
                (votes.value(it.key()).size() - 1);

            ranked.append({
                result, score, it.key()
            });
        }

        std::sort(
            ranked.begin(), ranked.end(),
            [](const Ranked& a, const Ranked& b) {
                if (a.score != b.score)
                    return a.score > b.score;

                return a.key < b.key;
            }
        );

        QList<Result> merged;

        for (const Ranked& item : ranked)
            merged.append(item.result);

        const QString status =
            QString(
                "%1 unique results; "
                "%2 network requests; "
                "%3 providers returned results. %4"
            )
            .arg(merged.size())
            .arg(state->requests)
            .arg(state->counts.size())
            .arg(state->diagnostics.join("; "));

        QString html = render(
            query, merged, status
        );

        if (depth < 10 && state->hasMore) {
            QUrl next("nova://search/");
            QUrlQuery params;

            params.addQueryItem("q", query);

            params.addQueryItem(
                "depth",
                QString::number(qMin(depth + 2, 10))
            );

            next.setQuery(params);

            const QString button =
                "<div style='text-align:center;"
                "padding:28px'>"
                "<a style='display:inline-block;"
                "padding:14px 24px;"
                "border:1px solid var(--border);"
                "border-radius:24px;"
                "font-weight:650' href=\"" +
                next.toString(QUrl::FullyEncoded)
                    .toHtmlEscaped() +
                "\">Retrieve more web results</a>"
                "<p style='color:var(--muted)'>"
                "Request additional provider pages"
                "</p></div>";

            html.replace(
                "<footer>",
                button + "<footer>"
            );
        }

        respond(safeJob.data(), html);
    };

    using Fetch = std::function<void(
        Provider, int, QByteArray
    )>;

    auto fetch = std::make_shared<Fetch>();
    std::weak_ptr<Fetch> weakFetch = fetch;

    *fetch = [
        this, safeJob, state, query,
        depth, finish, weakFetch
    ](
        Provider provider,
        int page,
        QByteArray continuation
    ) {
        if (!safeJob)
            return;

        auto keepAlive = weakFetch.lock();

        if (!keepAlive)
            return;

        QUrl target(provider.endpoint);

        QUrlQuery params;
        params.addQueryItem(
            provider.parameter, query
        );

        if (!provider.offsetParameter.isEmpty()) {
            params.addQueryItem(
                provider.offsetParameter,
                QString::number(
                    page * provider.step + 1
                )
            );
        }

        target.setQuery(params);

        QNetworkRequest request(target);

        request.setRawHeader(
            "User-Agent", "NovaBrowser/1.0"
        );

        request.setRawHeader(
            "Accept", "text/html"
        );

        request.setTransferTimeout(8000);

        request.setAttribute(
            QNetworkRequest::RedirectPolicyAttribute,
            QNetworkRequest::SameOriginRedirectPolicy
        );

        request.setAttribute(
            QNetworkRequest::CookieLoadControlAttribute,
            QNetworkRequest::Manual
        );

        request.setAttribute(
            QNetworkRequest::CookieSaveControlAttribute,
            QNetworkRequest::Manual
        );

        QNetworkReply* reply = nullptr;

        if (provider.name == "DuckDuckGo" &&
            !continuation.isEmpty()) {

            request.setHeader(
                QNetworkRequest::ContentTypeHeader,
                "application/x-www-form-urlencoded"
            );

            reply = network.post(
                request, continuation
            );
        } else {
            reply = network.get(request);
        }

        ++state->requests;

        auto data = std::make_shared<QByteArray>();

        connect(
            reply, &QNetworkReply::readyRead,
            reply, [reply, data]() {
                data->append(reply->readAll());

                if (data->size() > 4 * 1024 * 1024)
                    reply->abort();
            }
        );

        connect(
            safeJob.data(), &QObject::destroyed,
            reply, [reply]() {
                if (reply->isRunning())
                    reply->abort();
            }
        );

        QTimer::singleShot(
            8000, reply, [reply]() {
                if (reply->isRunning())
                    reply->abort();
            }
        );

        connect(
            reply, &QNetworkReply::finished,
            this, [
                this, reply, data, state,
                safeJob, provider, page,
                depth, finish, keepAlive
            ]() {
                data->append(reply->readAll());

                const int code = reply->attribute(
                    QNetworkRequest::
                    HttpStatusCodeAttribute
                ).toInt();

                const bool ok =
                    reply->error() ==
                        QNetworkReply::NoError &&
                    code == 200 &&
                    data->size() <= 4 * 1024 * 1024;

                reply->deleteLater();

                if (!safeJob)
                    return;

                if (!ok) {
                    state->diagnostics.append(
                        provider.name +
                        QString(" HTTP %1").arg(code)
                    );

                    finish();
                    return;
                }

                const QString body =
                    QString::fromUtf8(*data);

                auto results = parseResults(
                    body, provider.name
                );

                if (results.isEmpty()) {
                    state->diagnostics.append(
                        provider.name +
                        ": no parseable results"
                    );

                    finish();
                    return;
                }

                QSet<QString> previous;

                for (const Result& r : state->results) {
                    if (r.source == provider.name)
                        previous.insert(
                            canonicalKey(r.url)
                        );
                }

                int added = 0;

                for (const Result& r : results) {
                    const QString key =
                        canonicalKey(r.url);

                    if (previous.contains(key))
                        continue;

                    previous.insert(key);
                    state->results.append(r);
                    ++added;
                }

                state->counts[provider.name] += added;

                QByteArray next;

                if (provider.name == "DuckDuckGo")
                    next = nextDuckDuckGoPage(body);

                const bool canContinue =
                    added > 0 &&
                    (!next.isEmpty() ||
                     !provider.offsetParameter.isEmpty());

                if (canContinue && page + 1 < depth) {
                    QTimer::singleShot(
                        750, this, [
                            keepAlive,
                            provider, page, next
                        ]() {
                            (*keepAlive)(
                                provider, page + 1, next
                            );
                        }
                    );

                    return;
                }

                if (canContinue && page + 1 >= depth)
                    state->hasMore = true;

                finish();
            }
        );
    };

    for (const Provider& provider : providers)
        (*fetch)(provider, 0, {});
}

} // namespace Nova
