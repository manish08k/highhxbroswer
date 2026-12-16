#pragma once

#include <QWebEngineUrlSchemeHandler>
#include <QNetworkAccessManager>
#include <QString>
#include <QUrl>
#include <QList>

namespace Nova {

class NovaSearch : public QWebEngineUrlSchemeHandler {
public:
    static void registerScheme();

    explicit NovaSearch(
        const QString& path,
        QObject* parent = nullptr);

    void requestStarted(
        QWebEngineUrlRequestJob* job) override;

private:
    struct Result {
        QString title;
        QUrl url;
        QString description;
        QString source;
    };

    QNetworkAccessManager network;

    QList<Result> parseResults(
        const QString& html,
        const QString& provider) const;

    QString render(
        const QString& query,
        const QList<Result>& results,
        const QString& status) const;

    void respond(
        QWebEngineUrlRequestJob* job,
        const QString& html);
};

}
